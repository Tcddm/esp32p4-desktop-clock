#include "update/ota_config.h"

#include <stdio.h>
#include <string.h>

static char g_url[OTA_URL_MAX]="http://192.168.1.100:8000/manifest.json";

esp_err_t ota_config_init(void){
    return ESP_OK;
}

void ota_config_get_url(char *out,size_t cap){
    if(out==NULL || cap==0){
        return;
    }
    snprintf(out,cap,"%s",g_url);
}

bool ota_config_has_url(void){
    return g_url[0]!='\0';
}

esp_err_t ota_config_set_url(const char *url){
    if(url==NULL || strlen(url)>=sizeof(g_url)){
        return ESP_ERR_INVALID_ARG;
    }
    snprintf(g_url,sizeof(g_url),"%s",url);
    return ESP_OK;
}

esp_err_t ota_config_clear_url(void){
    g_url[0]='\0';
    return ESP_OK;
}
