#pragma once

#include <stdbool.h>

#include "app_version.h"
#include "esp_err.h"

#define UPDATE_MANIFEST_VERSION_MAX 32
#define UPDATE_MANIFEST_FILE_MAX 64
#define UPDATE_MANIFEST_SHA256_MAX 65
#define UPDATE_MANIFEST_URL_MAX 256

typedef struct{
    char firmware_version[UPDATE_MANIFEST_VERSION_MAX];
    app_semver_t firmware_ver;
    char clockui_version[UPDATE_MANIFEST_VERSION_MAX];
    app_semver_t clockui_ver;
    char file[UPDATE_MANIFEST_FILE_MAX];
    char sha256[UPDATE_MANIFEST_SHA256_MAX];
    char url[UPDATE_MANIFEST_URL_MAX];
} update_manifest_t;

esp_err_t update_manifest_parse(const char *json,update_manifest_t *out);
