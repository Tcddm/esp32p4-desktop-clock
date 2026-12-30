#include "ota_config.h"

#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "esp_log.h"
#include "nvs.h"

static const char *TAG="OTA_CONFIG";

#define OTA_NVS_NAMESPACE "ota"

static char g_url[OTA_URL_MAX]=OTA_DEFAULT_URL;
static SemaphoreHandle_t g_lock;
static bool g_inited;

static bool cfg_url_ok(const char *url){
    if(url==NULL){
        return false;
    }
    size_t len=strlen(url);
    if(len==0 || len>=OTA_URL_MAX){
        return false;
    }
    return strncmp(url,"http://",7)==0 || strncmp(url,"https://",8)==0;
}

static void cfg_load_locked(void){
    snprintf(g_url,sizeof(g_url),"%s",OTA_DEFAULT_URL);

    nvs_handle_t handle;
    esp_err_t err=nvs_open(OTA_NVS_NAMESPACE,NVS_READONLY,&handle);
    if(err!=ESP_OK){
        if(err!=ESP_ERR_NVS_NOT_FOUND){
            ESP_LOGW(TAG,"nvs open failed: %s",esp_err_to_name(err));
        }
        return;
    }

    char saved[OTA_URL_MAX];
    size_t len=sizeof(saved);
    err=nvs_get_str(handle,"url",saved,&len);
    if(err==ESP_OK && cfg_url_ok(saved)){
        snprintf(g_url,sizeof(g_url),"%s",saved);
    }
    nvs_close(handle);
}

esp_err_t ota_config_init(void){
    if(g_inited){
        return ESP_OK;
    }

    g_lock=xSemaphoreCreateMutex();
    if(g_lock==NULL){
        return ESP_ERR_NO_MEM;
    }

    cfg_load_locked();
    g_inited=true;
    ESP_LOGI(TAG,"config init: url=%s",g_url);
    return ESP_OK;
}

void ota_config_get_url(char *out,size_t cap){
    if(out==NULL || cap==0){
        return;
    }
    out[0]='\0';
    if(!g_inited || g_lock==NULL ||
       xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        snprintf(out,cap,"%s",OTA_DEFAULT_URL);
        return;
    }
    snprintf(out,cap,"%s",g_url);
    xSemaphoreGive(g_lock);
}

bool ota_config_has_url(void){
    if(!g_inited || g_lock==NULL ||
       xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return true;
    }
    bool has=(g_url[0]!='\0');
    xSemaphoreGive(g_lock);
    return has;
}

esp_err_t ota_config_set_url(const char *url){
    if(!cfg_url_ok(url)){
        return ESP_ERR_INVALID_ARG;
    }
    if(!g_inited || g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return ESP_ERR_INVALID_STATE;
    }

    char old[OTA_URL_MAX];
    snprintf(old,sizeof(old),"%s",g_url);
    snprintf(g_url,sizeof(g_url),"%s",url);

    nvs_handle_t handle;
    esp_err_t err=nvs_open(OTA_NVS_NAMESPACE,NVS_READWRITE,&handle);
    if(err==ESP_OK){
        err=nvs_set_str(handle,"url",g_url);
        if(err==ESP_OK){
            err=nvs_commit(handle);
        }
        nvs_close(handle);
    }

    if(err!=ESP_OK){
        snprintf(g_url,sizeof(g_url),"%s",old);
    }
    xSemaphoreGive(g_lock);
    return err;
}

esp_err_t ota_config_clear_url(void){
    if(!g_inited || g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return ESP_ERR_INVALID_STATE;
    }

    char old[OTA_URL_MAX];
    snprintf(old,sizeof(old),"%s",g_url);
    snprintf(g_url,sizeof(g_url),"%s",OTA_DEFAULT_URL);

    nvs_handle_t handle;
    esp_err_t err=nvs_open(OTA_NVS_NAMESPACE,NVS_READWRITE,&handle);
    if(err==ESP_OK){
        err=nvs_erase_key(handle,"url");
        if(err==ESP_ERR_NVS_NOT_FOUND){
            err=ESP_OK;
        }
        if(err==ESP_OK){
            err=nvs_commit(handle);
        }
        nvs_close(handle);
    }else if(err==ESP_ERR_NVS_NOT_FOUND){
        err=ESP_OK;
    }

    if(err!=ESP_OK){
        snprintf(g_url,sizeof(g_url),"%s",old);
    }
    xSemaphoreGive(g_lock);
    return err;
}
