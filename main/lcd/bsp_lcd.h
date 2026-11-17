#pragma once
#include "esp_lcd_types.h"
#include "esp_err.h"

#define BSP_LCD_H_RES 480
#define BSP_LCD_V_RES 320

esp_err_t bsp_lcd_init(void);

extern esp_lcd_panel_handle_t panel_handle;
extern esp_lcd_panel_io_handle_t io_handle;