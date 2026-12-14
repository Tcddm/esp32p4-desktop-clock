#include "settings_wifi.h"

#include <string.h>

#include "clockui/settings/settings.h"
#include "esp_log.h"

static const char *TAG="SETTINGS_WIFI";

esp_err_t settings_wifi_boot(void){
    if(!settings_get_wifi_auto()){
        return ESP_OK;
    }

    char ssid[33];
    char pwd[65];
    esp_err_t err=net_wifi_cred_load(ssid,sizeof(ssid),pwd,sizeof(pwd),NULL);
    if(err!=ESP_OK){
        ESP_LOGI(TAG,"无已保存WiFi: %s",esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG,"自动连接: %s pwd_len=%u",ssid,(unsigned)strlen(pwd));
    return net_wifi_connect(ssid,pwd);
}

esp_err_t settings_wifi_scan_start(void){
    return net_wifi_scan_start();
}

net_scan_state_t settings_wifi_scan_state(void){
    return net_wifi_scan_state();
}

bool settings_wifi_scan_take(settings_wifi_ap_t *out,size_t max,size_t *count){
    return net_wifi_scan_take(out,max,count);
}

esp_err_t settings_wifi_connect(const char *ssid,const char *pwd){
    return net_wifi_connect(ssid,pwd);
}

void settings_wifi_disconnect(void){
    net_wifi_disconnect();
}

esp_err_t settings_wifi_forget(void){
    net_wifi_disconnect();
    return net_wifi_cred_clear();
}

net_conn_state_t settings_wifi_conn_state(void){
    return net_wifi_conn_state();
}

bool settings_wifi_conn_take(settings_wifi_conn_t *out){
    return net_wifi_conn_dirty_take(out);
}

bool settings_wifi_ip(char *buf,size_t cap){
    return net_wifi_get_ip(buf,cap);
}

bool settings_wifi_current_ssid(char *buf,size_t cap){
    return net_wifi_current_ssid(buf,cap);
}
