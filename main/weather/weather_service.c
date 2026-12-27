#include "weather_service.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "miniz.h"
#include "net/net_time.h"
#include "net/net_wifi.h"
#include "cJSON.h"
#include "sd/bsp_sd.h"
#include "weather/weather_config.h"
#include "weather/weather_jwt.h"

static const char *TAG="WEATHER_SERVICE";

#define WEATHER_REFRESH_SEC (30*60)
#define WEATHER_REFRESH_MS (WEATHER_REFRESH_SEC*1000)
#define WEATHER_RETRY_MS (60*1000)
#define WEATHER_HTTP_TIMEOUT_MS 10000
#define WEATHER_RESP_MAX 8192
#define WEATHER_TASK_STACK 24576
#define WEATHER_TASK_PRIO 3
#define WEATHER_CACHE_VERSION 1
#define WEATHER_CACHE_BUF_MAX 1024

typedef struct{
    char *buf;
    size_t cap;
    size_t len;
    bool overflow;
} http_resp_t;

static SemaphoreHandle_t g_lock;
static TaskHandle_t g_task;
static weather_data_t g_data;
static volatile bool g_refresh_requested;
static int64_t g_next_attempt_ms;
static bool g_inited;
static volatile bool g_cache_loaded;
static volatile bool g_cache_dirty;
static volatile bool g_cache_remove_requested;
static volatile bool g_cache_fresh_checked;

static void weather_copy_text(char *dst,size_t cap,const char *src){
    if(dst==NULL || cap==0){
        return;
    }
    if(src==NULL){
        dst[0]='\0';
        return;
    }
    snprintf(dst,cap,"%s",src);
}

static const char *json_string(cJSON *obj,const char *key){
    if(obj==NULL){
        return NULL;
    }
    cJSON *item=cJSON_GetObjectItemCaseSensitive(obj,key);
    if(!cJSON_IsString(item) || item->valuestring==NULL){
        return NULL;
    }
    return item->valuestring;
}

static bool json_number(cJSON *obj,const char *key,double *out){
    if(obj==NULL || out==NULL){
        return false;
    }
    cJSON *item=cJSON_GetObjectItemCaseSensitive(obj,key);
    if(!cJSON_IsNumber(item)){
        return false;
    }
    *out=item->valuedouble;
    return true;
}

static bool weather_cache_ensure_dir(const char *path){
    if(path==NULL){
        return false;
    }
    struct stat st;
    if(stat(path,&st)==0){
        return true;
    }
    if(mkdir(path,0777)==0){
        return true;
    }
    return errno==EEXIST;
}

static bool weather_cache_ensure_dirs(void){
    return weather_cache_ensure_dir(BSP_SD_CLOCKUI_DIR) &&
           weather_cache_ensure_dir(BSP_SD_WEATHER_DIR);
}

static esp_err_t weather_cache_save(const weather_data_t *data){
    if(data==NULL || !data->valid){
        return ESP_ERR_INVALID_ARG;
    }

    cJSON *root=cJSON_CreateObject();
    if(root==NULL){
        return ESP_ERR_NO_MEM;
    }
    cJSON_AddNumberToObject(root,"version",WEATHER_CACHE_VERSION);
    cJSON_AddNumberToObject(root,"saved_at",(double)data->fetched_at);
    cJSON_AddStringToObject(root,"condition",data->condition);
    cJSON_AddNumberToObject(root,"condition_code",data->condition_code);
    cJSON_AddStringToObject(root,"city",data->city);
    cJSON_AddNumberToObject(root,"temperature_c",(double)data->temperature_c);
    cJSON_AddNumberToObject(root,"temp_max_c",(double)data->temp_max_c);
    cJSON_AddNumberToObject(root,"temp_min_c",(double)data->temp_min_c);
    cJSON_AddNumberToObject(root,"wind_scale",data->wind_scale);
    cJSON_AddStringToObject(root,"updated",data->updated);
    char *body=cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if(body==NULL){
        return ESP_ERR_NO_MEM;
    }

    if(!bsp_sd_lock(1000)){
        cJSON_free(body);
        return ESP_ERR_TIMEOUT;
    }
    if(bsp_sd_get_card()==NULL){
        bsp_sd_unlock();
        cJSON_free(body);
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err=ESP_OK;
    if(!weather_cache_ensure_dirs()){
        err=ESP_FAIL;
        goto done;
    }

    FILE *fp=fopen(BSP_SD_WEATHER_CACHE_TMP_PATH,"wb");
    if(fp==NULL){
        err=ESP_FAIL;
        goto done;
    }

    size_t len=strlen(body);
    bool write_ok=(fwrite(body,1,len,fp)==len);
    if(fclose(fp)!=0){
        write_ok=false;
    }
    if(!write_ok){
        remove(BSP_SD_WEATHER_CACHE_TMP_PATH);
        err=ESP_FAIL;
        goto done;
    }

    if(rename(BSP_SD_WEATHER_CACHE_TMP_PATH,BSP_SD_WEATHER_CACHE_PATH)!=0){
        remove(BSP_SD_WEATHER_CACHE_PATH);
        if(rename(BSP_SD_WEATHER_CACHE_TMP_PATH,BSP_SD_WEATHER_CACHE_PATH)!=0){
            remove(BSP_SD_WEATHER_CACHE_TMP_PATH);
            err=ESP_FAIL;
        }
    }

done:
    bsp_sd_unlock();
    cJSON_free(body);
    return err;
}

static esp_err_t weather_cache_load(weather_data_t *out){
    if(out==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    memset(out,0,sizeof(*out));

    if(!bsp_sd_lock(1000)){
        return ESP_ERR_TIMEOUT;
    }
    if(bsp_sd_get_card()==NULL){
        bsp_sd_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    FILE *fp=fopen(BSP_SD_WEATHER_CACHE_PATH,"rb");
    if(fp==NULL){
        bsp_sd_unlock();
        return ESP_ERR_NOT_FOUND;
    }

    char buf[WEATHER_CACHE_BUF_MAX];
    size_t rd=fread(buf,1,sizeof(buf)-1,fp);
    int extra=fgetc(fp);
    bool read_err=(ferror(fp)!=0);
    fclose(fp);
    bsp_sd_unlock();

    if(read_err || rd==0 || extra!=EOF){
        return ESP_ERR_INVALID_SIZE;
    }
    buf[rd]='\0';

    cJSON *root=cJSON_Parse(buf);
    if(root==NULL){
        return ESP_ERR_INVALID_RESPONSE;
    }

    double version=0.0;
    double condition_code=0.0;
    double temperature=0.0;
    double temp_max=0.0;
    double temp_min=0.0;
    double wind_scale=0.0;
    double saved_at=0.0;
    const char *condition=json_string(root,"condition");
    const char *city=json_string(root,"city");
    const char *updated=json_string(root,"updated");
    bool ok=json_number(root,"version",&version) &&
            (int)version==WEATHER_CACHE_VERSION &&
            condition!=NULL && condition[0]!='\0' &&
            json_number(root,"condition_code",&condition_code) &&
            json_number(root,"temperature_c",&temperature) &&
            json_number(root,"temp_max_c",&temp_max) &&
            json_number(root,"temp_min_c",&temp_min) &&
            json_number(root,"wind_scale",&wind_scale) &&
            isfinite(temperature) && isfinite(temp_max) && isfinite(temp_min);

    if(ok){
        weather_copy_text(out->condition,sizeof(out->condition),condition);
        out->condition_code=(int)(condition_code+0.5);
        weather_copy_text(out->city,sizeof(out->city),city);
        out->temperature_c=(float)temperature;
        out->temp_max_c=(float)temp_max;
        out->temp_min_c=(float)temp_min;
        out->wind_scale=(int)(wind_scale+0.5);
        weather_copy_text(out->updated,sizeof(out->updated),updated);
        if(json_number(root,"saved_at",&saved_at) && saved_at>0.0){
            out->fetched_at=(int64_t)saved_at;
        }
        out->valid=true;
        out->last_err=ESP_OK;
    }

    cJSON_Delete(root);
    return ok ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

static esp_err_t weather_cache_remove(void){
    if(!bsp_sd_lock(1000)){
        return ESP_ERR_TIMEOUT;
    }
    if(bsp_sd_get_card()==NULL){
        bsp_sd_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    remove(BSP_SD_WEATHER_CACHE_PATH);
    remove(BSP_SD_WEATHER_CACHE_TMP_PATH);
    bsp_sd_unlock();
    return ESP_OK;
}

static esp_err_t http_event_cb(esp_http_client_event_t *evt){
    http_resp_t *resp=(http_resp_t *)evt->user_data;
    if(resp==NULL){
        return ESP_OK;
    }

    if(evt->event_id==HTTP_EVENT_ON_DATA && evt->data!=NULL && evt->data_len>0){
        if(resp->len+(size_t)evt->data_len>=resp->cap){
            resp->overflow=true;
            return ESP_OK;
        }
        memcpy(resp->buf+resp->len,evt->data,(size_t)evt->data_len);
        resp->len+=(size_t)evt->data_len;
        resp->buf[resp->len]='\0';
    }
    return ESP_OK;
}

static bool gzip_payload_offset(const uint8_t *data,size_t len,size_t *offset){
    if(data==NULL || offset==NULL || len<18){
        return false;
    }
    if(data[0]!=0x1F || data[1]!=0x8B || data[2]!=8){
        return false;
    }

    uint8_t flags=data[3];
    size_t pos=10;

    if(flags & 0x04){
        if(pos+2>len){
            return false;
        }
        size_t xlen=(size_t)data[pos]|((size_t)data[pos+1]<<8);
        pos+=2;
        if(pos+xlen>len){
            return false;
        }
        pos+=xlen;
    }
    if(flags & 0x08){
        while(pos<len && data[pos]!=0){
            pos++;
        }
        if(pos>=len){
            return false;
        }
        pos++;
    }
    if(flags & 0x10){
        while(pos<len && data[pos]!=0){
            pos++;
        }
        if(pos>=len){
            return false;
        }
        pos++;
    }
    if(flags & 0x02){
        if(pos+2>len){
            return false;
        }
        pos+=2;
    }

    if(pos+8>len){
        return false;
    }
    *offset=pos;
    return true;
}

static esp_err_t weather_http_get(const char *url,const char *token,
                                  char *resp_buf,size_t resp_cap,int *status){
    if(url==NULL || token==NULL || resp_buf==NULL || resp_cap==0 || status==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    if(resp_cap<2){
        return ESP_ERR_INVALID_SIZE;
    }
    resp_buf[0]='\0';
    *status=0;

    char *raw_buf=(char *)malloc(resp_cap);
    if(raw_buf==NULL){
        return ESP_ERR_NO_MEM;
    }
    raw_buf[0]='\0';

    http_resp_t resp={
        .buf=raw_buf,
        .cap=resp_cap,
        .len=0,
        .overflow=false,
    };

    esp_http_client_config_t config={
        .url=url,
        .method=HTTP_METHOD_GET,
        .timeout_ms=WEATHER_HTTP_TIMEOUT_MS,
        .event_handler=http_event_cb,
        .user_data=&resp,
        .buffer_size=1024,
        .buffer_size_tx=1536,
        .crt_bundle_attach=esp_crt_bundle_attach,
        .disable_auto_redirect=true,
    };

    esp_http_client_handle_t client=esp_http_client_init(&config);
    if(client==NULL){
        free(raw_buf);
        return ESP_ERR_NO_MEM;
    }

    char auth[WEATHER_JWT_TOKEN_MAX+16];
    int n=snprintf(auth,sizeof(auth),"Bearer %s",token);
    if(n<=0 || (size_t)n>=sizeof(auth)){
        esp_http_client_cleanup(client);
        memset(auth,0,sizeof(auth));
        free(raw_buf);
        return ESP_ERR_INVALID_SIZE;
    }

    esp_http_client_set_header(client,"Authorization",auth);

    esp_err_t err=esp_http_client_perform(client);
    if(err==ESP_OK){
        *status=esp_http_client_get_status_code(client);
    }
    if(err==ESP_OK && resp.overflow){
        err=ESP_ERR_INVALID_SIZE;
    }

    esp_http_client_cleanup(client);
    memset(auth,0,sizeof(auth));

    if(err==ESP_OK){
        size_t raw_len=resp.len;
        size_t offset=0;
        if(gzip_payload_offset((const uint8_t *)raw_buf,raw_len,&offset)){
            size_t in_len=raw_len-offset-8;
            size_t out_len=tinfl_decompress_mem_to_mem(resp_buf,resp_cap-1,
                                                       raw_buf+offset,in_len,0);
            if(out_len==TINFL_DECOMPRESS_MEM_TO_MEM_FAILED){
                if(*status>=200 && *status<300){
                    ESP_LOGW(TAG,"gzip decompress failed");
                    err=ESP_ERR_INVALID_RESPONSE;
                }else{
                    resp_buf[0]='\0';
                }
            }else if(out_len>=resp_cap){
                if(*status>=200 && *status<300){
                    err=ESP_ERR_INVALID_SIZE;
                }else{
                    resp_buf[0]='\0';
                }
            }else{
                resp_buf[out_len]='\0';
            }
        }else{
            if(raw_len>=resp_cap){
                raw_len=resp_cap-1;
            }
            memcpy(resp_buf,raw_buf,raw_len);
            resp_buf[raw_len]='\0';
        }
    }

    free(raw_buf);
    return err;
}

static esp_err_t weather_get_json(const char *url,char *resp_buf,size_t resp_cap){
    char token[WEATHER_JWT_TOKEN_MAX];
    int status=0;

    for(int attempt=0;attempt<2;attempt++){
        esp_err_t err=weather_jwt_get(token,sizeof(token));
        if(err!=ESP_OK){
            return err;
        }

        err=weather_http_get(url,token,resp_buf,resp_cap,&status);
        memset(token,0,sizeof(token));
        if(err!=ESP_OK){
            return err;
        }

        if(status==401 || status==403){
            if(attempt==0){
                weather_jwt_reset();
                continue;
            }
            ESP_LOGW(TAG,"http auth failed: %d",status);
            return ESP_ERR_INVALID_STATE;
        }

        if(status<200 || status>=300){
            ESP_LOGW(TAG,"http status: %d %s",status,resp_buf);
            return ESP_FAIL;
        }
        return ESP_OK;
    }

    return ESP_FAIL;
}

static esp_err_t weather_parse_geo(const char *json,char *lat,size_t lat_cap,
                                   char *lon,size_t lon_cap,
                                   char *name,size_t name_cap){
    cJSON *root=cJSON_Parse(json);
    if(root==NULL){
        return ESP_ERR_INVALID_RESPONSE;
    }

    esp_err_t err=ESP_ERR_INVALID_RESPONSE;
    const char *code=json_string(root,"code");
    if(code!=NULL && strcmp(code,"200")!=0){
        ESP_LOGW(TAG,"geo code: %s",code);
        cJSON_Delete(root);
        return ESP_ERR_INVALID_RESPONSE;
    }

    cJSON *location=cJSON_GetObjectItemCaseSensitive(root,"location");
    if(cJSON_IsArray(location)){
        cJSON *item=cJSON_GetArrayItem(location,0);
        const char *lat_s=json_string(item,"lat");
        const char *lon_s=json_string(item,"lon");
        if(lat_s!=NULL && lon_s!=NULL){
            weather_copy_text(lat,lat_cap,lat_s);
            weather_copy_text(lon,lon_cap,lon_s);
            weather_copy_text(name,name_cap,json_string(item,"name"));
            err=ESP_OK;
        }
    }

    cJSON_Delete(root);
    return err;
}

static bool weather_format_coord(const char *src,char *dst,size_t cap,
                                 double min_v,double max_v){
    if(src==NULL || src[0]=='\0'){
        return false;
    }
    char *end=NULL;
    double value=strtod(src,&end);
    if(end==src || !isfinite(value) || value<min_v || value>max_v){
        return false;
    }
    int n=snprintf(dst,cap,"%.2f",value);
    return (n>0 && (size_t)n<cap);
}

static esp_err_t weather_parse_current(const char *json,weather_data_t *out){
    cJSON *root=cJSON_Parse(json);
    if(root==NULL){
        return ESP_ERR_INVALID_RESPONSE;
    }

    esp_err_t err=ESP_ERR_INVALID_RESPONSE;
    cJSON *condition=cJSON_GetObjectItemCaseSensitive(root,"condition");
    const char *text=json_string(condition,"text");
    cJSON *temperature=cJSON_GetObjectItemCaseSensitive(root,"temperature");
    double temp=0.0;
    bool has_temp=json_number(temperature,"value",&temp);

    if(text!=NULL && has_temp){
        weather_copy_text(out->condition,sizeof(out->condition),text);
        const char *code=json_string(condition,"code");
        if(code!=NULL){
            out->condition_code=atoi(code);
        }
        out->temperature_c=(float)temp;
        err=ESP_OK;
    }

    cJSON *wind=cJSON_GetObjectItemCaseSensitive(root,"wind");
    double scale=0.0;
    if(json_number(wind,"scale",&scale)){
        out->wind_scale=(int)(scale+0.5);
    }

    cJSON_Delete(root);
    return err;
}

static esp_err_t weather_parse_daily(const char *json,weather_data_t *out){
    cJSON *root=cJSON_Parse(json);
    if(root==NULL){
        return ESP_ERR_INVALID_RESPONSE;
    }

    esp_err_t err=ESP_ERR_INVALID_RESPONSE;
    cJSON *days=cJSON_GetObjectItemCaseSensitive(root,"days");
    if(cJSON_IsArray(days)){
        cJSON *day=cJSON_GetArrayItem(days,0);
        if(day!=NULL){
            cJSON *tmax=cJSON_GetObjectItemCaseSensitive(day,"temperatureMax");
            cJSON *tmin=cJSON_GetObjectItemCaseSensitive(day,"temperatureMin");
            double max_v=0.0;
            double min_v=0.0;
            if(json_number(tmax,"value",&max_v) &&
               json_number(tmin,"value",&min_v)){
                out->temp_max_c=(float)max_v;
                out->temp_min_c=(float)min_v;
                err=ESP_OK;
            }

            cJSON *daytime=cJSON_GetObjectItemCaseSensitive(day,"daytime");
            cJSON *condition=cJSON_GetObjectItemCaseSensitive(daytime,"condition");
            if(out->condition[0]=='\0'){
                const char *text=json_string(condition,"text");
                if(text!=NULL){
                    weather_copy_text(out->condition,sizeof(out->condition),text);
                }
            }
            if(out->condition_code==0){
                const char *code=json_string(condition,"code");
                if(code!=NULL){
                    out->condition_code=atoi(code);
                }
            }
        }
    }

    cJSON_Delete(root);
    return err;
}

static esp_err_t weather_geo_lookup(char *resp_buf,size_t resp_cap){
    weather_config_t cfg;
    weather_config_get(&cfg);
    if(cfg.host[0]=='\0' || cfg.city[0]=='\0'){
        return ESP_ERR_INVALID_STATE;
    }

    char url[256];
    int n=snprintf(url,sizeof(url),
                   "https://%s/geo/v2/city/lookup?location=%s&lang=zh",
                   cfg.host,cfg.city);
    if(n<=0 || (size_t)n>=sizeof(url)){
        return ESP_ERR_INVALID_SIZE;
    }

    esp_err_t err=weather_get_json(url,resp_buf,resp_cap);
    if(err!=ESP_OK){
        return err;
    }

    char lat[WEATHER_COORD_MAX];
    char lon[WEATHER_COORD_MAX];
    char name[WEATHER_CITY_NAME_MAX];
    err=weather_parse_geo(resp_buf,lat,sizeof(lat),lon,sizeof(lon),
                          name,sizeof(name));
    if(err!=ESP_OK){
        ESP_LOGW(TAG,"geo parse failed");
        return err;
    }

    err=weather_config_set_coords(lat,lon,name);
    if(err!=ESP_OK){
        ESP_LOGW(TAG,"geo save failed: %s",esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG,"geo resolved: %s %s,%s",name[0]!='\0'?name:cfg.city,lat,lon);
    return ESP_OK;
}

static void weather_set_snapshot(const weather_data_t *data){
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return;
    }
    g_data=*data;
    xSemaphoreGive(g_lock);
}

static bool weather_restore_snapshot(const weather_data_t *cached){
    if(cached==NULL || !cached->valid){
        return false;
    }
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return false;
    }
    bool applied=false;
    if(!g_data.valid){
        g_data=*cached;
        g_data.valid=true;
        g_data.last_err=ESP_OK;
        applied=true;
    }
    xSemaphoreGive(g_lock);
    return applied;
}

static void weather_mark_error(esp_err_t err){
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return;
    }
    g_data.last_err=err;
    if(!g_data.valid){
        memset(&g_data,0,sizeof(g_data));
        g_data.valid=false;
        g_data.last_err=err;
    }
    xSemaphoreGive(g_lock);
}

static esp_err_t weather_update(void){
    weather_config_t cfg;
    weather_config_get(&cfg);
    if(!weather_config_ready()){
        return ESP_ERR_INVALID_STATE;
    }

    char *resp_buf=(char *)malloc(WEATHER_RESP_MAX);
    if(resp_buf==NULL){
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err=ESP_OK;
    if(!weather_config_has_coords(&cfg)){
        err=weather_geo_lookup(resp_buf,WEATHER_RESP_MAX);
        if(err!=ESP_OK){
            goto done;
        }
        weather_config_get(&cfg);
        if(!weather_config_has_coords(&cfg)){
            err=ESP_ERR_INVALID_RESPONSE;
            goto done;
        }
    }

    char lat[WEATHER_COORD_MAX];
    char lon[WEATHER_COORD_MAX];
    if(!weather_format_coord(cfg.lat,lat,sizeof(lat),-90.0,90.0) ||
       !weather_format_coord(cfg.lon,lon,sizeof(lon),-180.0,180.0)){
        err=ESP_ERR_INVALID_ARG;
        goto done;
    }

    weather_data_t next={0};
    char url[256];
    int n=snprintf(url,sizeof(url),
                   "https://%s/weather/v1/current/%s/%s?lang=zh",
                   cfg.host,lat,lon);
    if(n<=0 || (size_t)n>=sizeof(url)){
        err=ESP_ERR_INVALID_SIZE;
        goto done;
    }

    err=weather_get_json(url,resp_buf,WEATHER_RESP_MAX);
    if(err!=ESP_OK){
        goto done;
    }
    err=weather_parse_current(resp_buf,&next);
    if(err!=ESP_OK){
        ESP_LOGW(TAG,"current parse failed");
        goto done;
    }

    n=snprintf(url,sizeof(url),
               "https://%s/weather/v1/daily/%s/%s?days=1&lang=zh",
               cfg.host,lat,lon);
    if(n<=0 || (size_t)n>=sizeof(url)){
        err=ESP_ERR_INVALID_SIZE;
        goto done;
    }

    err=weather_get_json(url,resp_buf,WEATHER_RESP_MAX);
    if(err!=ESP_OK){
        goto done;
    }
    err=weather_parse_daily(resp_buf,&next);
    if(err!=ESP_OK){
        ESP_LOGW(TAG,"daily parse failed");
        goto done;
    }

    weather_copy_text(next.city,sizeof(next.city),
                      cfg.city_name[0]!='\0'?cfg.city_name:cfg.city);

    time_t now=time(NULL);
    next.fetched_at=(int64_t)now;
    struct tm tm_now;
    localtime_r(&now,&tm_now);
    strftime(next.updated,sizeof(next.updated),"%H:%M",&tm_now);

    next.valid=true;
    next.last_err=ESP_OK;
    weather_set_snapshot(&next);
    ESP_LOGI(TAG,"weather updated: %s %.0f/%.0f wind=%d",
             next.condition,(double)next.temp_max_c,(double)next.temp_min_c,
             next.wind_scale);

done:
    free(resp_buf);
    return err;
}

static void weather_task(void *arg){
    (void)arg;

    for(;;){
        if(g_cache_remove_requested && bsp_sd_is_mounted()){
            esp_err_t err=weather_cache_remove();
            if(err==ESP_OK){
                g_cache_remove_requested=false;
                g_cache_loaded=true;
                g_cache_fresh_checked=true;
            }
        }

        if(!g_cache_loaded && !g_cache_remove_requested && bsp_sd_is_mounted()){
            weather_data_t cached;
            esp_err_t err=weather_cache_load(&cached);
            if(err==ESP_OK){
                if(weather_restore_snapshot(&cached)){
                    g_cache_fresh_checked=false;
                    ESP_LOGI(TAG,"weather cache loaded: %s %.0f/%.0f",
                             cached.condition,(double)cached.temp_max_c,
                             (double)cached.temp_min_c);
                }
                g_cache_loaded=true;
            }else if(err!=ESP_ERR_TIMEOUT && err!=ESP_ERR_INVALID_STATE){
                g_cache_loaded=true;
                g_cache_fresh_checked=true;
            }
        }

        if(g_cache_loaded && !g_cache_fresh_checked && net_time_synced()){
            weather_data_t snapshot;
            if(weather_service_get(&snapshot) && snapshot.fetched_at>0){
                int64_t now_s=(int64_t)time(NULL);
                if(now_s>=snapshot.fetched_at){
                    int64_t age_s=now_s-snapshot.fetched_at;
                    if(age_s<WEATHER_REFRESH_SEC && !g_refresh_requested){
                        int64_t remain_ms=(WEATHER_REFRESH_SEC-age_s)*1000;
                        int64_t now_ms=esp_timer_get_time()/1000;
                        g_next_attempt_ms=now_ms+remain_ms;
                        ESP_LOGI(TAG,"weather cache fresh: age=%llds next=%llds",
                                 (long long)age_s,(long long)(remain_ms/1000));
                    }
                }
            }
            g_cache_fresh_checked=true;
        }

        int64_t now_ms=esp_timer_get_time()/1000;
        bool can_run=weather_config_ready() &&
                     net_wifi_conn_state()==NET_CONN_CONNECTED &&
                     net_time_synced();
        bool force=g_refresh_requested;

        if(can_run && (force || now_ms>=g_next_attempt_ms)){
            g_refresh_requested=false;
            esp_err_t err=weather_update();
            now_ms=esp_timer_get_time()/1000;
            if(err==ESP_OK){
                g_cache_fresh_checked=true;
                if(!g_cache_remove_requested){
                    g_cache_dirty=true;
                }
                g_next_attempt_ms=now_ms+WEATHER_REFRESH_MS;
            }else{
                weather_mark_error(err);
                g_next_attempt_ms=now_ms+WEATHER_RETRY_MS;
                ESP_LOGW(TAG,"weather update failed: %s",esp_err_to_name(err));
            }
        }

        if(g_cache_dirty && !g_cache_remove_requested && bsp_sd_is_mounted()){
            weather_data_t snapshot;
            if(weather_service_get(&snapshot)){
                esp_err_t err=weather_cache_save(&snapshot);
                if(err==ESP_OK){
                    g_cache_dirty=false;
                    ESP_LOGI(TAG,"weather cache saved");
                }else if(err!=ESP_ERR_TIMEOUT && err!=ESP_ERR_INVALID_STATE){
                    g_cache_dirty=false;
                    ESP_LOGW(TAG,"weather cache save failed: %s",esp_err_to_name(err));
                }
            }else{
                g_cache_dirty=false;
            }
        }

        ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(1000));
    }
}

esp_err_t weather_service_init(void){
    if(g_inited){
        return ESP_OK;
    }

    esp_err_t err=weather_jwt_init();
    if(err!=ESP_OK){
        return err;
    }

    g_lock=xSemaphoreCreateMutex();
    if(g_lock==NULL){
        return ESP_ERR_NO_MEM;
    }

    memset(&g_data,0,sizeof(g_data));
    g_refresh_requested=false;
    g_next_attempt_ms=0;
    g_cache_loaded=false;
    g_cache_dirty=false;
    g_cache_remove_requested=false;
    g_cache_fresh_checked=false;

    BaseType_t ret=xTaskCreate(weather_task,"weather",WEATHER_TASK_STACK,NULL,
                               WEATHER_TASK_PRIO,&g_task);
    if(ret!=pdPASS){
        vSemaphoreDelete(g_lock);
        g_lock=NULL;
        g_task=NULL;
        return ESP_ERR_NO_MEM;
    }

    g_inited=true;
    ESP_LOGI(TAG,"service started");
    return ESP_OK;
}

bool weather_service_get(weather_data_t *out){
    if(out==NULL){
        return false;
    }
    memset(out,0,sizeof(*out));
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        out->last_err=ESP_ERR_INVALID_STATE;
        return false;
    }
    *out=g_data;
    bool valid=out->valid;
    xSemaphoreGive(g_lock);
    return valid;
}

void weather_service_request_refresh(void){
    g_refresh_requested=true;
    if(g_task!=NULL){
        xTaskNotifyGive(g_task);
    }
}

void weather_service_clear(void){
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return;
    }
    memset(&g_data,0,sizeof(g_data));
    g_cache_dirty=false;
    g_cache_loaded=true;
    g_cache_remove_requested=true;
    g_cache_fresh_checked=true;
    g_next_attempt_ms=0;
    xSemaphoreGive(g_lock);
    if(g_task!=NULL){
        xTaskNotifyGive(g_task);
    }
}
