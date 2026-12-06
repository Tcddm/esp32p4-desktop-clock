#pragma once

#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"

typedef struct ui_font ui_font_t;

ui_font_t *ui_font_create(const uint8_t *ttf_data,size_t ttf_size,
                          lv_coord_t size,size_t cache_bytes);
void ui_font_destroy(ui_font_t *font);

const lv_font_t *ui_font_lv_font(const ui_font_t *font);
void ui_font_prewarm(ui_font_t *font,const char *text);
