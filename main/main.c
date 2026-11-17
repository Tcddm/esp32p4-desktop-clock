#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "dht30.h"
#include "esp_log.h"
#include "lcd/bsp_lcd.h"
#include "lcd/bsp_touch.h"
#include "sd/bsp_sd.h"
#include "audio/bsp_audio.h"

static const char *DHT30_TAG="DHT30_TASK";

static const char *MAIN_TAG="MAIN";

static i2c_master_dev_handle_t g_dht30_dev;

static i2c_master_bus_handle_t g_i2c0_bus; 

void i2c_init(void){
    ESP_LOGI(MAIN_TAG,"开始初始化i2c0");
    i2c_master_bus_config_t bus_cfg={
        .clk_source=I2C_CLK_SRC_DEFAULT,
        .i2c_port=I2C_NUM_0,
        .scl_io_num=GPIO_NUM_6,
        .sda_io_num=GPIO_NUM_7,
        .glitch_ignore_cnt=7,
        .flags.enable_internal_pullup=false
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg,&g_i2c0_bus));
}

static void dht30_task(void *arg){
    (void)arg;
    while(1){
        dht30_data_t data;
        esp_err_t ret=dht30_read(g_dht30_dev,&data);

        if(ret==ESP_OK){
            ESP_LOGI(DHT30_TAG,"温度:%.2f°C,湿度:%.2f %%RH,状态:0x%02X",
                     data.temperature_c,data.humidity_rh,data.status);
        }else if(ret==ESP_ERR_INVALID_CRC){
            ESP_LOGW(DHT30_TAG,"CRC校验失败，丢弃本次数据");
        }else{
            ESP_LOGE(DHT30_TAG,"读取失败: %s",esp_err_to_name(ret));
        }

        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

void task_example(void *pvParameters){
    (void)pvParameters;
    while(1){
        vTaskDelay(pdMS_TO_TICKS(1000));
        ESP_LOGI(MAIN_TAG,"hello,p4");
    }
}

/*void app_main(void){

    vTaskDelay(pdMS_TO_TICKS(5));

    i2c_init();

    ESP_LOGI(MAIN_TAG,"开始初始化DHT30");
    ESP_ERROR_CHECK(dht30_init(g_i2c0_bus,&g_dht30_dev));

    if(xTaskCreate(task_example,"Task1",4096,NULL,3,NULL)!=pdPASS) {
        ESP_LOGE(MAIN_TAG,"Task1创建失败");
    }

    if(xTaskCreate(dht30_task,"dht30_task",4096,NULL,5,NULL)!=pdPASS){
        ESP_LOGE(MAIN_TAG,"dht30_task创建失败");
    }
}*/
#include "esp_lcd_panel_ops.h"
void app_main(void)
{
    // 1. 初始化 BSP
    ESP_ERROR_CHECK(bsp_lcd_init());
    bsp_sd_init();
    bsp_audio_init();
    
    vTaskDelay(pdMS_TO_TICKS(500));
    
    bsp_audio_unmute();
    bsp_audio_test_sound();

    // 2. 安全刷屏测试（分块刷红）
    // 2. 安全刷屏测试（分块刷红）
    ESP_LOGI(MAIN_TAG, "Testing LCD: Fill RED");
    
    // 👈 改成 20 行，一次发 19200 字节，绝对安全
    int lines_to_draw = 20; 
    size_t buffer_size = BSP_LCD_H_RES * lines_to_draw * sizeof(uint16_t);
    uint16_t *buffer = heap_caps_malloc(buffer_size, MALLOC_CAP_DMA);
    
    if (buffer == NULL) {
        ESP_LOGE(MAIN_TAG, "Failed to allocate screen buffer!");
        return; 
    }

    for (int i = 0; i < BSP_LCD_H_RES * lines_to_draw; i++) {
        buffer[i] = 0xF800; // 红色
    }

    // 分 16 次把 320 行刷满
    for (int y = 0; y < BSP_LCD_V_RES; y += lines_to_draw) {
        // 计算最后一次可能不足 20 行的情况
        int draw_lines = (y + lines_to_draw > BSP_LCD_V_RES) ? (BSP_LCD_V_RES - y) : lines_to_draw;
        esp_lcd_panel_draw_bitmap(panel_handle, 0, y, BSP_LCD_H_RES, y + draw_lines, buffer);
    }
    
    vTaskDelay(pdMS_TO_TICKS(200)); // 👈 加上延时，等数据吐完
    free(buffer);
    ESP_LOGI(MAIN_TAG, "Screen test done, entering touch loop...");
}
