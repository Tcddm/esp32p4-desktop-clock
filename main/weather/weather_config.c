#include "weather_config.h"

#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "esp_log.h"
#include "nvs.h"

static const char *TAG="WEATHER_CONFIG";

#define WEATHER_NVS_NAMESPACE "weather"

static weather_config_t g_cfg;
static SemaphoreHandle_t g_lock;
static bool g_inited;

static void cfg_copy(char *dst,size_t cap,const char *src){
    if(dst==NULL || cap==0){
        return;
    }
    if(src==NULL){
        dst[0]='\0';
        return;
    }
    snprintf(dst,cap,"%s",src);
}

static bool cfg_str_ok(const char *value,size_t cap){
    if(value==NULL){
        return false;
    }
    size_t len=strlen(value);
    return (len>0 && len<cap);
}

static bool cfg_seed_ok(const uint8_t seed[WEATHER_SEED_LEN]){
    if(seed==NULL){
        return false;
    }
    uint8_t acc=0;
    for(size_t i=0;i<WEATHER_SEED_LEN;i++){
        acc|=seed[i];
    }
    return acc!=0;
}

static bool cfg_ready(const weather_config_t *cfg){
    if(cfg==NULL){
        return false;
    }
    return cfg->host[0]!='\0' &&
           cfg->kid[0]!='\0' &&
           cfg->iss[0]!='\0' &&
           cfg->sub[0]!='\0' &&
           cfg->city[0]!='\0' &&
           cfg->has_seed &&
           cfg_seed_ok(cfg->seed);
}

static void cfg_load_str(nvs_handle_t handle,const char *key,
                         char *dst,size_t cap){
    size_t len=cap;
    esp_err_t err=nvs_get_str(handle,key,dst,&len);
    if(err!=ESP_OK){
        dst[0]='\0';
    }
}

static void cfg_load_locked(void){
    memset(&g_cfg,0,sizeof(g_cfg));
    cfg_copy(g_cfg.city,sizeof(g_cfg.city),WEATHER_CITY_ID_DEFAULT);

    nvs_handle_t handle;
    esp_err_t err=nvs_open(WEATHER_NVS_NAMESPACE,NVS_READONLY,&handle);
    if(err!=ESP_OK){
        if(err!=ESP_ERR_NVS_NOT_FOUND){
            ESP_LOGW(TAG,"nvs open failed: %s",esp_err_to_name(err));
        }
        return;
    }

    cfg_load_str(handle,"host",g_cfg.host,sizeof(g_cfg.host));
    cfg_load_str(handle,"kid",g_cfg.kid,sizeof(g_cfg.kid));
    cfg_load_str(handle,"iss",g_cfg.iss,sizeof(g_cfg.iss));
    cfg_load_str(handle,"sub",g_cfg.sub,sizeof(g_cfg.sub));

    char city[WEATHER_CITY_MAX]={0};
    cfg_load_str(handle,"city",city,sizeof(city));
    if(city[0]!='\0'){
        cfg_copy(g_cfg.city,sizeof(g_cfg.city),city);
    }

    cfg_load_str(handle,"cname",g_cfg.city_name,sizeof(g_cfg.city_name));
    cfg_load_str(handle,"lat",g_cfg.lat,sizeof(g_cfg.lat));
    cfg_load_str(handle,"lon",g_cfg.lon,sizeof(g_cfg.lon));

    size_t seed_len=sizeof(g_cfg.seed);
    err=nvs_get_blob(handle,"seed",g_cfg.seed,&seed_len);
    if(err==ESP_OK && seed_len==sizeof(g_cfg.seed) && cfg_seed_ok(g_cfg.seed)){
        g_cfg.has_seed=true;
    }else{
        memset(g_cfg.seed,0,sizeof(g_cfg.seed));
        g_cfg.has_seed=false;
    }

    nvs_close(handle);
}

static esp_err_t cfg_save_str_locked(const char *key,const char *value){
    nvs_handle_t handle;
    esp_err_t err=nvs_open(WEATHER_NVS_NAMESPACE,NVS_READWRITE,&handle);
    if(err!=ESP_OK){
        return err;
    }
    err=nvs_set_str(handle,key,value);
    if(err==ESP_OK){
        err=nvs_commit(handle);
    }
    nvs_close(handle);
    return err;
}

static esp_err_t cfg_save_text_locked(const char *key,char *field,
                                      size_t cap,const char *value){
    if(!cfg_str_ok(value,cap)){
        return ESP_ERR_INVALID_ARG;
    }

    char old[WEATHER_HOST_MAX];
    if(cap>sizeof(old)){
        return ESP_ERR_INVALID_SIZE;
    }
    memcpy(old,field,cap);
    cfg_copy(field,cap,value);

    esp_err_t err=cfg_save_str_locked(key,field);
    if(err!=ESP_OK){
        memcpy(field,old,cap);
    }
    memset(old,0,sizeof(old));
    return err;
}

esp_err_t weather_config_init(void){
    if(g_inited){
        return ESP_OK;
    }

    g_lock=xSemaphoreCreateMutex();
    if(g_lock==NULL){
        return ESP_ERR_NO_MEM;
    }

    cfg_load_locked();
    g_inited=true;

    ESP_LOGI(TAG,"config init: ready=%d city=%s coords=%d",
             (int)cfg_ready(&g_cfg),g_cfg.city,
             (int)weather_config_has_coords(&g_cfg));
    return ESP_OK;
}

void weather_config_get(weather_config_t *out){
    if(out==NULL){
        return;
    }
    memset(out,0,sizeof(*out));
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return;
    }
    *out=g_cfg;
    xSemaphoreGive(g_lock);
}

bool weather_config_ready(void){
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return false;
    }
    bool ready=cfg_ready(&g_cfg);
    xSemaphoreGive(g_lock);
    return ready;
}

bool weather_config_has_coords(const weather_config_t *cfg){
    if(cfg==NULL){
        return false;
    }
    return cfg->lat[0]!='\0' && cfg->lon[0]!='\0';
}

esp_err_t weather_config_set_host(const char *host){
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err=cfg_save_text_locked("host",g_cfg.host,sizeof(g_cfg.host),host);
    xSemaphoreGive(g_lock);
    return err;
}

esp_err_t weather_config_set_kid(const char *kid){
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err=cfg_save_text_locked("kid",g_cfg.kid,sizeof(g_cfg.kid),kid);
    xSemaphoreGive(g_lock);
    return err;
}

esp_err_t weather_config_set_iss(const char *iss){
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err=cfg_save_text_locked("iss",g_cfg.iss,sizeof(g_cfg.iss),iss);
    xSemaphoreGive(g_lock);
    return err;
}

esp_err_t weather_config_set_sub(const char *sub){
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err=cfg_save_text_locked("sub",g_cfg.sub,sizeof(g_cfg.sub),sub);
    xSemaphoreGive(g_lock);
    return err;
}

esp_err_t weather_config_set_seed(const uint8_t seed[WEATHER_SEED_LEN]){
    if(seed==NULL || !cfg_seed_ok(seed)){
        return ESP_ERR_INVALID_ARG;
    }
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return ESP_ERR_INVALID_STATE;
    }

    uint8_t old_seed[WEATHER_SEED_LEN];
    bool old_has=g_cfg.has_seed;
    memcpy(old_seed,g_cfg.seed,sizeof(old_seed));

    memcpy(g_cfg.seed,seed,sizeof(g_cfg.seed));
    g_cfg.has_seed=true;

    nvs_handle_t handle;
    esp_err_t err=nvs_open(WEATHER_NVS_NAMESPACE,NVS_READWRITE,&handle);
    if(err==ESP_OK){
        err=nvs_set_blob(handle,"seed",g_cfg.seed,sizeof(g_cfg.seed));
        if(err==ESP_OK){
            err=nvs_commit(handle);
        }
        nvs_close(handle);
    }

    if(err!=ESP_OK){
        memcpy(g_cfg.seed,old_seed,sizeof(old_seed));
        g_cfg.has_seed=old_has;
    }

    memset(old_seed,0,sizeof(old_seed));
    xSemaphoreGive(g_lock);
    return err;
}

esp_err_t weather_config_set_city(const char *city){
    if(!cfg_str_ok(city,sizeof(g_cfg.city))){
        return ESP_ERR_INVALID_ARG;
    }
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return ESP_ERR_INVALID_STATE;
    }

    char old_city[WEATHER_CITY_MAX];
    char old_name[WEATHER_CITY_NAME_MAX];
    char old_lat[WEATHER_COORD_MAX];
    char old_lon[WEATHER_COORD_MAX];
    memcpy(old_city,g_cfg.city,sizeof(old_city));
    memcpy(old_name,g_cfg.city_name,sizeof(old_name));
    memcpy(old_lat,g_cfg.lat,sizeof(old_lat));
    memcpy(old_lon,g_cfg.lon,sizeof(old_lon));

    cfg_copy(g_cfg.city,sizeof(g_cfg.city),city);
    g_cfg.city_name[0]='\0';
    g_cfg.lat[0]='\0';
    g_cfg.lon[0]='\0';

    nvs_handle_t handle;
    esp_err_t err=nvs_open(WEATHER_NVS_NAMESPACE,NVS_READWRITE,&handle);
    if(err==ESP_OK){
        err=nvs_set_str(handle,"city",g_cfg.city);
        if(err==ESP_OK){
            err=nvs_set_str(handle,"cname","");
        }
        if(err==ESP_OK){
            err=nvs_set_str(handle,"lat","");
        }
        if(err==ESP_OK){
            err=nvs_set_str(handle,"lon","");
        }
        if(err==ESP_OK){
            err=nvs_commit(handle);
        }
        nvs_close(handle);
    }

    if(err!=ESP_OK){
        memcpy(g_cfg.city,old_city,sizeof(old_city));
        memcpy(g_cfg.city_name,old_name,sizeof(old_name));
        memcpy(g_cfg.lat,old_lat,sizeof(old_lat));
        memcpy(g_cfg.lon,old_lon,sizeof(old_lon));
    }

    xSemaphoreGive(g_lock);
    return err;
}

esp_err_t weather_config_set_coords(const char *lat,const char *lon,
                                    const char *city_name){
    if(!cfg_str_ok(lat,sizeof(g_cfg.lat)) ||
       !cfg_str_ok(lon,sizeof(g_cfg.lon))){
        return ESP_ERR_INVALID_ARG;
    }
    if(city_name!=NULL && strlen(city_name)>=WEATHER_CITY_NAME_MAX){
        return ESP_ERR_INVALID_ARG;
    }
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return ESP_ERR_INVALID_STATE;
    }

    cfg_copy(g_cfg.lat,sizeof(g_cfg.lat),lat);
    cfg_copy(g_cfg.lon,sizeof(g_cfg.lon),lon);
    cfg_copy(g_cfg.city_name,sizeof(g_cfg.city_name),city_name);

    nvs_handle_t handle;
    esp_err_t err=nvs_open(WEATHER_NVS_NAMESPACE,NVS_READWRITE,&handle);
    if(err==ESP_OK){
        err=nvs_set_str(handle,"lat",g_cfg.lat);
        if(err==ESP_OK){
            err=nvs_set_str(handle,"lon",g_cfg.lon);
        }
        if(err==ESP_OK){
            err=nvs_set_str(handle,"cname",g_cfg.city_name);
        }
        if(err==ESP_OK){
            err=nvs_commit(handle);
        }
        nvs_close(handle);
    }

    xSemaphoreGive(g_lock);
    return err;
}

esp_err_t weather_config_clear(void){
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return ESP_ERR_INVALID_STATE;
    }

    memset(&g_cfg,0,sizeof(g_cfg));
    cfg_copy(g_cfg.city,sizeof(g_cfg.city),WEATHER_CITY_ID_DEFAULT);

    nvs_handle_t handle;
    esp_err_t err=nvs_open(WEATHER_NVS_NAMESPACE,NVS_READWRITE,&handle);
    if(err==ESP_OK){
        err=nvs_erase_all(handle);
        if(err==ESP_OK){
            err=nvs_commit(handle);
        }
        nvs_close(handle);
    }

    xSemaphoreGive(g_lock);
    return err;
}
