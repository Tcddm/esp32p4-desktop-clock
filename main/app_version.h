#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct{
    uint16_t major;
    uint16_t minor;
    uint16_t patch;
} app_semver_t;

typedef struct{
    char firmware[32];
    app_semver_t firmware_ver;
    char clockui[32];
    app_semver_t clockui_ver;
} app_version_info_t;

bool app_semver_parse(const char *text,app_semver_t *out);
int app_semver_compare(const app_semver_t *a,const app_semver_t *b);
esp_err_t app_version_get(app_version_info_t *out);
void app_version_log(void);
