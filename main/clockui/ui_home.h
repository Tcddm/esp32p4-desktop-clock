#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"

bool ui_home_prepare(const uint8_t *ttf_data,size_t ttf_size);
void ui_home_show(void);
lv_obj_t *ui_home_screen(void);
