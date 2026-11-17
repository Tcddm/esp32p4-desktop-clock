#pragma once
#include "esp_lcd_touch.h"
#include "esp_err.h"

esp_err_t bsp_touch_init(void);

extern esp_lcd_touch_handle_t tp_handle;