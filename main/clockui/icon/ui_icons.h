#pragma once

#include "lvgl.h"

typedef enum{
    UI_ICON_LEFT=0,
    UI_ICON_CLOSE,
    UI_ICON_SETTINGS,
    UI_ICON_PREV,
    UI_ICON_NEXT,
    UI_ICON_PLAY,
    UI_ICON_PAUSE,
    UI_ICON_COUNT
} ui_icon_id_t;

const lv_img_dsc_t *ui_icon_get(ui_icon_id_t id);
