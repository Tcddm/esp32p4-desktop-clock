#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

typedef enum{
    UI_COLOR_BG=0,
    UI_COLOR_SURFACE,
    UI_COLOR_SURFACE_ALT,
    UI_COLOR_SURFACE_HIGH,
    UI_COLOR_TEXT,
    UI_COLOR_TEXT_DIM,
    UI_COLOR_TEXT_MUTED,
    UI_COLOR_DIVIDER,
    UI_COLOR_TRACK,
    UI_COLOR_SCRIM,
    UI_COLOR_ACCENT,
    UI_COLOR_ACCENT_TEXT,
    UI_COLOR_ACCENT_SOFT,
    UI_COLOR_SUCCESS,
    UI_COLOR_WARNING,
    UI_COLOR_ERROR,
    UI_COLOR_COUNT
} ui_color_t;

typedef void (*ui_theme_listener_t)(void *user_data);

void ui_theme_set_music_accent(bool active,uint32_t accent_rgb);
uint32_t ui_theme_rgb(ui_color_t color);
lv_color_t ui_theme_color(ui_color_t color);

void ui_theme_add_listener(ui_theme_listener_t cb,void *user_data);
void ui_theme_remove_listener(ui_theme_listener_t cb,void *user_data);
