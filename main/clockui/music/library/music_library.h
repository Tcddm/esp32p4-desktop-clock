#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct{
    char *name;
    char *dir;
} music_group_t;

typedef struct{
    char **paths;
    size_t count;
} music_list_t;

esp_err_t music_library_init(void);
void music_library_deinit(void);

size_t music_library_group_count(void);
const music_group_t *music_library_group(size_t index);

esp_err_t music_library_scan(size_t group,music_list_t *out);
void music_library_free(music_list_t *list);

#ifdef __cplusplus
}
#endif
