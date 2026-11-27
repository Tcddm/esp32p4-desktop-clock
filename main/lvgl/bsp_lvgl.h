#pragma once
#include "esp_err.h"
#include <stdbool.h>

esp_err_t bsp_lvgl_init(void);
esp_err_t bsp_lvgl_start_music_demo(void);
bool bsp_lvgl_lock(void);
void bsp_lvgl_unlock(void);