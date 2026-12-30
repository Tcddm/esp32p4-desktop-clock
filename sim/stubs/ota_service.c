#include "update/ota_service.h"

#include <stdio.h>
#include <string.h>

static ota_status_t g_status={OTA_STATE_IDLE,0,"就绪",ESP_OK};

esp_err_t ota_service_init(void){
    return ESP_OK;
}

esp_err_t ota_service_get_versions(char *firmware,size_t firmware_cap,
                                   char *clockui,size_t clockui_cap){
    if(firmware==NULL || clockui==NULL || firmware_cap==0 || clockui_cap==0){
        return ESP_ERR_INVALID_ARG;
    }
    snprintf(firmware,firmware_cap,"0.1.0");
    snprintf(clockui,clockui_cap,"0.1.0");
    return ESP_OK;
}

esp_err_t ota_service_check_sd(ota_check_t *out){
    if(out==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    memset(out,0,sizeof(*out));
    out->valid=true;
    out->allowed=true;
    out->version_cmp=1;
    snprintf(out->current_firmware,sizeof(out->current_firmware),"0.1.0");
    snprintf(out->current_clockui,sizeof(out->current_clockui),"0.1.0");
    snprintf(out->firmware_version,sizeof(out->firmware_version),"0.2.0");
    snprintf(out->clockui_version,sizeof(out->clockui_version),"0.2.0");
    snprintf(out->message,sizeof(out->message),"发现新固件 0.2.0");
    out->last_err=ESP_OK;
    return ESP_OK;
}

esp_err_t ota_service_start_sd(bool force){
    (void)force;
    g_status.state=OTA_STATE_DONE;
    g_status.progress=100;
    snprintf(g_status.message,sizeof(g_status.message),"升级完成，请重启设备");
    g_status.last_err=ESP_OK;
    return ESP_OK;
}

esp_err_t ota_service_check_http(ota_check_t *out){
    return ota_service_check_sd(out);
}

esp_err_t ota_service_start_http(bool force){
    return ota_service_start_sd(force);
}

void ota_service_status(ota_status_t *out){
    if(out==NULL){
        return;
    }
    *out=g_status;
}

void ota_service_cancel(void){
}

bool ota_service_is_busy(void){
    return false;
}

void ota_service_restart(void){
}

void ota_service_mark_boot_valid(void){
}
