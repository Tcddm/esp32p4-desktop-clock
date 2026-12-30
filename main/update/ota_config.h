#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

#define OTA_URL_MAX 256
#define OTA_DEFAULT_URL "https://github.com/Tcddm/esp32p4-desktop-clock/releases/latest/download/manifest.json"

esp_err_t ota_config_init(void);
void ota_config_get_url(char *out,size_t cap);
bool ota_config_has_url(void);
esp_err_t ota_config_set_url(const char *url);
esp_err_t ota_config_clear_url(void);
