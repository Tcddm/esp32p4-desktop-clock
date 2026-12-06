#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ui_font.h"

typedef enum{
    UI_FONT_SMALL=0,
    UI_FONT_DATE,
    UI_FONT_TIME,
    UI_FONT_COUNT
} ui_font_id_t;

bool ui_fonts_init(const uint8_t *ttf_data,size_t ttf_size);

const lv_font_t *ui_fonts_lv_font(ui_font_id_t id);
ui_font_t *ui_fonts_font(ui_font_id_t id);
void ui_fonts_prewarm(ui_font_id_t id,const char *text);
