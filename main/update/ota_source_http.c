#include "ota_source_http.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "clockui/ui_heap.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "net/net_time.h"
#include "net/net_wifi.h"
#include "ota_config.h"

#define HTTP_TIMEOUT_MS 10000
#define HTTP_MANIFEST_MAX 2048
#define HTTP_MAX_REDIRECTS 5

static esp_http_client_handle_t g_http_client=NULL;
static size_t g_http_size=0;
static bool g_http_connected=false;

static esp_err_t http_network_check(const char *url){
    if(net_wifi_conn_state()!=NET_CONN_CONNECTED){
        return ESP_ERR_INVALID_STATE;
    }
    if(url!=NULL && strncmp(url,"https://",8)==0 && !net_time_synced()){
        return ESP_ERR_INVALID_STATE;
    }
    return ESP_OK;
}

static esp_err_t http_open_checked(esp_http_client_handle_t client,
                                   int *out_status,int64_t *out_len){
    if(client==NULL || out_status==NULL || out_len==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    for(int i=0;i<HTTP_MAX_REDIRECTS;i++){
        esp_err_t err=esp_http_client_open(client,0);
        if(err!=ESP_OK){
            return err;
        }

        int64_t len=esp_http_client_fetch_headers(client);
        if(len<0){
            esp_http_client_close(client);
            return ESP_ERR_INVALID_RESPONSE;
        }

        int status=esp_http_client_get_status_code(client);
        if(status==301 || status==302 || status==303 ||
           status==307 || status==308){
            err=esp_http_client_set_redirection(client);
            esp_http_client_close(client);
            if(err!=ESP_OK){
                return err;
            }
            continue;
        }

        *out_status=status;
        *out_len=len;
        return ESP_OK;
    }

    esp_http_client_close(client);
    return ESP_ERR_INVALID_RESPONSE;
}

static esp_err_t http_resolve_url(const char *manifest_url,
                                  update_manifest_t *manifest){
    if(manifest->url[0]!='\0' &&
       (strncmp(manifest->url,"http://",7)==0 ||
        strncmp(manifest->url,"https://",8)==0)){
        return ESP_OK;
    }

    const char *rel=(manifest->url[0]!='\0') ? manifest->url : manifest->file;
    if(rel==NULL || rel[0]=='\0'){
        return ESP_ERR_INVALID_ARG;
    }
    if(strncmp(rel,"http://",7)==0 || strncmp(rel,"https://",8)==0){
        if(strlen(rel)>=sizeof(manifest->url)){
            return ESP_ERR_INVALID_SIZE;
        }
        snprintf(manifest->url,sizeof(manifest->url),"%s",rel);
        return ESP_OK;
    }

    const char *scheme=strstr(manifest_url,"://");
    if(scheme==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    const char *host=scheme+3;
    const char *last_slash=strrchr(manifest_url,'/');
    size_t base_len=0;

    if(rel[0]=='/'){
        const char *path=strchr(host,'/');
        base_len=(path!=NULL) ? (size_t)(path-manifest_url)
                              : (size_t)(host-manifest_url);
    }else{
        if(last_slash==NULL){
            return ESP_ERR_INVALID_ARG;
        }
        base_len=(size_t)(last_slash-manifest_url+1);
    }

    size_t rel_len=strlen(rel);
    if(base_len+rel_len>=sizeof(manifest->url)){
        return ESP_ERR_INVALID_SIZE;
    }

    char resolved[UPDATE_MANIFEST_URL_MAX];
    memcpy(resolved,manifest_url,base_len);
    memcpy(resolved+base_len,rel,rel_len+1);
    snprintf(manifest->url,sizeof(manifest->url),"%s",resolved);
    return ESP_OK;
}

static esp_err_t http_load_manifest(update_manifest_t *out){
    if(out==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    memset(out,0,sizeof(*out));
    if(!ota_config_has_url()){
        return ESP_ERR_NOT_FOUND;
    }

    char manifest_url[OTA_URL_MAX];
    ota_config_get_url(manifest_url,sizeof(manifest_url));
    if(manifest_url[0]=='\0'){
        return ESP_ERR_NOT_FOUND;
    }

    esp_err_t err=http_network_check(manifest_url);
    if(err!=ESP_OK){
        return err;
    }

    esp_http_client_config_t config={
        .url=manifest_url,
        .method=HTTP_METHOD_GET,
        .timeout_ms=HTTP_TIMEOUT_MS,
        .buffer_size=2048,
        .buffer_size_tx=1024,
        .crt_bundle_attach=esp_crt_bundle_attach,
        .disable_auto_redirect=false,
        .max_redirection_count=HTTP_MAX_REDIRECTS
    };

    esp_http_client_handle_t client=esp_http_client_init(&config);
    if(client==NULL){
        return ESP_ERR_NO_MEM;
    }

    int status=0;
    int64_t content_len=0;
    err=http_open_checked(client,&status,&content_len);
    if(err!=ESP_OK){
        esp_http_client_cleanup(client);
        return err;
    }
    if(status!=200 || content_len>HTTP_MANIFEST_MAX){
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return status!=200 ? ESP_ERR_INVALID_RESPONSE : ESP_ERR_INVALID_SIZE;
    }

    char *buf=(char *)ui_malloc(HTTP_MANIFEST_MAX+1);
    if(buf==NULL){
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return ESP_ERR_NO_MEM;
    }

    size_t got=0;
    size_t want=(content_len>0) ? (size_t)content_len : HTTP_MANIFEST_MAX;
    while(got<want){
        int r=esp_http_client_read(client,buf+got,(int)(want-got));
        if(r<0){
            err=ESP_FAIL;
            break;
        }
        if(r==0){
            if(content_len>0 && got<want){
                err=ESP_ERR_INVALID_SIZE;
            }
            break;
        }
        got+=(size_t)r;
    }
    if(err==ESP_OK && content_len>0 && got!=(size_t)content_len){
        err=ESP_ERR_INVALID_SIZE;
    }
    if(err==ESP_OK && content_len<=0 && got>=HTTP_MANIFEST_MAX){
        err=ESP_ERR_INVALID_SIZE;
    }
    if(err==ESP_OK){
        buf[got]='\0';
    }

    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    if(err==ESP_OK){
        err=update_manifest_parse(buf,out);
    }
    if(err==ESP_OK){
        err=http_resolve_url(manifest_url,out);
    }

    ui_free(buf);
    return err;
}

static esp_err_t http_open(const update_manifest_t *manifest,
                           size_t *out_size,bool *out_size_known){
    if(manifest==NULL || out_size==NULL || out_size_known==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    *out_size=0;
    *out_size_known=false;

    if(g_http_client!=NULL || g_http_connected){
        return ESP_ERR_INVALID_STATE;
    }
    if(manifest->url[0]=='\0'){
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err=http_network_check(manifest->url);
    if(err!=ESP_OK){
        return err;
    }

    esp_http_client_config_t config={
        .url=manifest->url,
        .method=HTTP_METHOD_GET,
        .timeout_ms=HTTP_TIMEOUT_MS,
        .buffer_size=2048,
        .buffer_size_tx=1024,
        .crt_bundle_attach=esp_crt_bundle_attach,
        .disable_auto_redirect=false,
        .max_redirection_count=HTTP_MAX_REDIRECTS
    };

    esp_http_client_handle_t client=esp_http_client_init(&config);
    if(client==NULL){
        return ESP_ERR_NO_MEM;
    }

    int status=0;
    int64_t len=0;
    err=http_open_checked(client,&status,&len);
    if(err!=ESP_OK){
        esp_http_client_cleanup(client);
        return err;
    }
    if(status!=200){
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return ESP_ERR_INVALID_RESPONSE;
    }
    if(len>0 && (uint64_t)len>(uint64_t)SIZE_MAX){
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return ESP_ERR_INVALID_SIZE;
    }

    g_http_client=client;
    g_http_size=(len>0) ? (size_t)len : 0;
    g_http_connected=true;

    *out_size=g_http_size;
    *out_size_known=(len>0);
    return ESP_OK;
}

static esp_err_t http_read(uint8_t *buf,size_t cap,size_t *out_read){
    if(buf==NULL || out_read==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    *out_read=0;
    if(!g_http_connected || g_http_client==NULL){
        return ESP_ERR_INVALID_STATE;
    }
    if(cap==0){
        return ESP_OK;
    }

    int r=esp_http_client_read(g_http_client,(char *)buf,cap);
    if(r<0){
        return ESP_FAIL;
    }
    *out_read=(size_t)r;
    return ESP_OK;
}

static void http_close(void){
    if(g_http_client!=NULL){
        esp_http_client_close(g_http_client);
        esp_http_client_cleanup(g_http_client);
    }
    g_http_client=NULL;
    g_http_size=0;
    g_http_connected=false;
}

static const char *http_error_text(esp_err_t err){
    switch(err){
        case ESP_ERR_INVALID_STATE:
            return "网络未连接或时间未同步";
        case ESP_ERR_NOT_FOUND:
            return "未配置升级地址";
        case ESP_ERR_INVALID_SIZE:
            return "升级包大小异常";
        case ESP_ERR_INVALID_RESPONSE:
            return "服务器响应异常";
        case ESP_ERR_NO_MEM:
            return "内存不足";
        default:
            return "HTTP获取升级包失败";
    }
}

static const ota_source_t g_http_source={
    .name="http",
    .load_manifest=http_load_manifest,
    .open=http_open,
    .read=http_read,
    .close=http_close,
    .error_text=http_error_text
};

const ota_source_t *ota_source_http_source(void){
    return &g_http_source;
}
