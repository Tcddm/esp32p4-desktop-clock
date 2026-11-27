#pragma once
#include "esp_lcd_types.h"
#include "esp_err.h"

#define BSP_LCD_H_RES 480
#define BSP_LCD_V_RES 320

#define BSP_LCD_TEST 0

esp_err_t bsp_lcd_init(void);
void bsp_lcd_set_backlight(uint8_t percent);
uint8_t bsp_lcd_get_backlight(void);
esp_err_t bsp_lcd_draw_bitmap_async(int x_start,int y_start,
                                    int x_end,int y_end,
                                    const void *data);
esp_err_t bsp_lcd_wait_trans_done(uint32_t timeout_ms);
esp_err_t bsp_lcd_draw_bitmap_wait(int x_start,int y_start,
                                   int x_end,int y_end,
                                   const void *data,uint32_t timeout_ms);

#if BSP_LCD_TEST
void bsp_lcd_test_screen(void);
#else
static inline void bsp_lcd_test_screen(void){}
#endif

extern esp_lcd_panel_handle_t panel_handle;
extern esp_lcd_panel_io_handle_t io_handle;