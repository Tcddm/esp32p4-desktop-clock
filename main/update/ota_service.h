#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "update/ota_source.h"

typedef enum{
    OTA_STATE_IDLE=0,
    OTA_STATE_CHECKING,
    OTA_STATE_WRITING,
    OTA_STATE_DONE,
    OTA_STATE_ERROR
} ota_state_t;

typedef struct{
    bool valid;
    bool allowed;
    bool force_required;
    int version_cmp;
    char current_firmware[32];
    char current_clockui[32];
    char firmware_version[32];
    char clockui_version[32];
    char message[128];
    esp_err_t last_err;
} ota_check_t;

typedef struct{
    ota_state_t state;
    int progress;
    char message[128];
    esp_err_t last_err;
} ota_status_t;

esp_err_t ota_service_init(void);
esp_err_t ota_service_get_versions(char *firmware,size_t firmware_cap,
                                   char *clockui,size_t clockui_cap);
esp_err_t ota_service_check_source(const ota_source_t *source,
                                   ota_check_t *out);
esp_err_t ota_service_start_source(const ota_source_t *source,bool force);
esp_err_t ota_service_check_sd(ota_check_t *out);
esp_err_t ota_service_start_sd(bool force);
esp_err_t ota_service_check_http(ota_check_t *out);
esp_err_t ota_service_start_http(bool force);
void ota_service_status(ota_status_t *out);
void ota_service_cancel(void);
bool ota_service_is_busy(void);
void ota_service_restart(void);
void ota_service_mark_boot_valid(void);
