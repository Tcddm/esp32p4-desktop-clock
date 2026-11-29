#pragma once

#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"

void ui_start(void);

const uint8_t *ui_get_ttf_data(size_t *out_size);
lv_obj_t *ui_get_main_screen(void);
