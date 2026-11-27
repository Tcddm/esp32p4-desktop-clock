#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "audio/bsp_audio.h"
#include "lcd/bsp_lcd.h"
#include "lcd/bsp_touch.h"
#include "sd/bsp_sd.h"
#include "lvgl/bsp_lvgl.h"

static const char *TAG="MAIN";

void app_main(void){
    
    bsp_audio_ldo_init();

    ESP_ERROR_CHECK(bsp_lcd_init());
    bsp_lcd_set_backlight(100);

    ESP_ERROR_CHECK(bsp_sd_init());
    
    bsp_touch_init();

    ESP_ERROR_CHECK(bsp_lvgl_init());
    ESP_ERROR_CHECK(bsp_lvgl_start_music_demo());

    ESP_LOGI(TAG,"BSP完成");
    while(1){
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
