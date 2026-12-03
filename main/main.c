#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "audio/bsp_audio.h"
#include "lcd/bsp_lcd.h"
#include "lcd/bsp_touch.h"
#include "sd/bsp_sd.h"
#include "lvgl/bsp_lvgl.h"
#include "clockui/ui_main.h"
#include "clockui/music/music_app.h"
#include "clockui/music/player/music_player.h"

static const char *TAG="MAIN";

static esp_err_t start_ui(void){
    if(!bsp_lvgl_lock()){
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err=music_app_init();
    if(err!=ESP_OK){
        ESP_LOGW(TAG,"music app init: %s",esp_err_to_name(err));
    }
    ui_start();
    bsp_lvgl_unlock();
    return ESP_OK;
}

void app_main(void){
    
    bsp_audio_ldo_init();
    ESP_ERROR_CHECK(bsp_audio_init());

    ESP_ERROR_CHECK(bsp_lcd_init());
    bsp_lcd_set_backlight(100);

    ESP_ERROR_CHECK(bsp_sd_init());
    
    bsp_touch_init();

    ESP_LOGI(TAG,"BSP完成");

    ESP_ERROR_CHECK(bsp_lvgl_init());
    ESP_ERROR_CHECK(music_player_init());
    ESP_ERROR_CHECK(start_ui());
    
    while(1){
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
