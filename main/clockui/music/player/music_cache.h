#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct{
    uint8_t *data;
    size_t size;
} music_cache_t;

typedef void (*music_cache_progress_cb_t)(size_t done,size_t total,void *user);

esp_err_t music_cache_load(const char *path,music_cache_t *cache,
                           music_cache_progress_cb_t cb,void *user);
void music_cache_free(music_cache_t *cache);

#ifdef __cplusplus
}
#endif
