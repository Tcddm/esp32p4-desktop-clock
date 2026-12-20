#include <stdlib.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "audio/bsp_audio.h"
#include "lcd/bsp_lcd.h"
#include "lcd/bsp_touch.h"
#include "sd/bsp_sd.h"
#include "i2c/bsp_i2c.h"
#include "sensors/ambient_sensor.h"
#include "lvgl/bsp_lvgl.h"
#include "clockui/ui_main.h"
#include "clockui/music/music_app.h"
#include "clockui/music/player/music_player.h"
#include "clockui/settings/settings.h"
#include "clockui/settings/wifi/settings_wifi.h"
#include "esp_event.h"
#include "net/net_wifi.h"
#include "net/net_time.h"
#include "notify/notify.h"
#include "weather/weather_config.h"
#include "weather/weather_console.h"
#include "weather/weather_service.h"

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
    esp_err_t ret=nvs_flash_init();
    if(ret==ESP_ERR_NVS_NO_FREE_PAGES || ret==ESP_ERR_NVS_NEW_VERSION_FOUND){
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret=nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    esp_err_t weather_cfg_ret=weather_config_init();
    if(weather_cfg_ret!=ESP_OK){
        ESP_LOGW(TAG,"weather config init: %s",esp_err_to_name(weather_cfg_ret));
    }

    setenv("TZ","CST-8",1);
    tzset();

    notify_init();

    bsp_audio_ldo_init();
    ESP_ERROR_CHECK(bsp_audio_init());

    ESP_ERROR_CHECK(bsp_lcd_init());

    ESP_ERROR_CHECK(bsp_sd_init());

    ESP_ERROR_CHECK(bsp_i2c_init());
    esp_err_t sensor_ret=ambient_sensor_init();
    if(sensor_ret!=ESP_OK){
        ESP_LOGW(TAG,"ambient sensor init: %s",esp_err_to_name(sensor_ret));
    }
    
    bsp_touch_init();

    esp_err_t settings_ret=settings_init();
    if(settings_ret!=ESP_OK){
        ESP_LOGW(TAG,"settings init: %s",esp_err_to_name(settings_ret));
    }
    settings_apply_all();

    esp_err_t net_ret=net_wifi_init();
    if(net_ret!=ESP_OK){
        ESP_LOGW(TAG,"net wifi init: %s",esp_err_to_name(net_ret));
    }else{
        net_time_init();
        esp_err_t boot_ret=settings_wifi_boot();
        if(boot_ret!=ESP_OK){
            ESP_LOGI(TAG,"wifi auto connect: %s",esp_err_to_name(boot_ret));
        }
    }

    esp_err_t weather_ret=weather_service_init();
    if(weather_ret!=ESP_OK){
        ESP_LOGW(TAG,"weather service init: %s",esp_err_to_name(weather_ret));
    }

    ESP_LOGI(TAG,"BSP完成");

    ESP_ERROR_CHECK(bsp_lvgl_init());
    ESP_ERROR_CHECK(music_player_init());
    ESP_ERROR_CHECK(start_ui());

    esp_err_t console_ret=weather_console_init();
    if(console_ret!=ESP_OK){
        ESP_LOGW(TAG,"weather console init: %s",esp_err_to_name(console_ret));
    }

    while(1){
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
