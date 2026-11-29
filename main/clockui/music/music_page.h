#pragma once

#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void lyrics_demo_start(const void *ttf_data, size_t ttf_size, lv_obj_t *back_screen);
void lyrics_demo_start_mp3(const char *mp3_path, const void *ttf_data, size_t ttf_size,
                           lv_obj_t *back_screen);
void lyrics_demo_set_position(uint32_t position_ms);

#ifdef __cplusplus
}
#endif
