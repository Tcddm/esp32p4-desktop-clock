#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "update/update_manifest.h"

typedef struct{
    const char *name;
    esp_err_t (*load_manifest)(update_manifest_t *out);
    esp_err_t (*open)(const update_manifest_t *manifest,
                      size_t *out_size,bool *out_size_known);
    esp_err_t (*read)(uint8_t *buf,size_t cap,size_t *out_read);
    void (*close)(void);
    const char *(*error_text)(esp_err_t err);
} ota_source_t;
