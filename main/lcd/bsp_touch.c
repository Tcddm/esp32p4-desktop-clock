#include "bsp_touch.h"
#include "esp_lcd_touch_gt911.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "bsp_lcd.h"

static const char *TAG="BSP_TOUCH";

esp_lcd_touch_handle_t tp_handle=NULL;

#define TOUCH_I2C_PORT I2C_NUM_1
#define TOUCH_I2C_SCL 21
#define TOUCH_I2C_SDA 22
#define TOUCH_RST_GPIO 1
#define TOUCH_INT_GPIO 2

#define TOUCH_RAW_X_MAX 320
#define TOUCH_RAW_Y_MAX 480
#define TOUCH_SWAP_XY 1
#define TOUCH_MIRROR_X 1
#define TOUCH_MIRROR_Y 0

//不知为什么无法通过驱动正确初始化GT911，由程序接管
esp_err_t bsp_touch_init(void){
    ESP_LOGI(TAG,"初始化触摸i2c1");
    
    i2c_master_bus_handle_t i2c_bus_handle=NULL;
    i2c_master_bus_config_t bus_cfg={
        .clk_source=I2C_CLK_SRC_DEFAULT,
        .i2c_port=TOUCH_I2C_PORT,
        .sda_io_num=TOUCH_I2C_SDA,
        .scl_io_num=TOUCH_I2C_SCL,
        .flags.enable_internal_pullup=true
    };
    
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg,&i2c_bus_handle));

    ESP_LOGI(TAG,"复位GT911");
    
    gpio_config_t rst_int_conf={
        .mode=GPIO_MODE_OUTPUT,
        .pin_bit_mask=(1ULL << TOUCH_RST_GPIO) | (1ULL << TOUCH_INT_GPIO)
    };
    gpio_config(&rst_int_conf);

    gpio_set_level(TOUCH_RST_GPIO,0);
    gpio_set_level(TOUCH_INT_GPIO,0);
    vTaskDelay(pdMS_TO_TICKS(20));
    
    gpio_set_level(TOUCH_RST_GPIO,1);
    vTaskDelay(pdMS_TO_TICKS(100));
    
    gpio_config_t int_conf={
        .mode=GPIO_MODE_INPUT,
        .pin_bit_mask=(1ULL << TOUCH_INT_GPIO)
    };
    gpio_config(&int_conf);
    
    ESP_LOGI(TAG,"复位完成");

    bool touch_found=false;
    for (uint8_t addr=1;addr<127;addr++){
        if(i2c_master_probe(i2c_bus_handle,addr,50)==ESP_OK){
            if(addr==0x5D){
                touch_found=true;
            }
        }
    }

    if(!touch_found){
        ESP_LOGE(TAG,"未发现GT911");
        return ESP_ERR_NOT_FOUND; 
    }
    ESP_LOGI(TAG,"发现GT911，继续初始化");

    ESP_LOGI(TAG,"初始化GT911驱动");
    esp_lcd_panel_io_handle_t tp_io_handle=NULL;
    esp_lcd_panel_io_i2c_config_t tp_io_config=ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
    tp_io_config.scl_speed_hz=100000; 
    
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_i2c(i2c_bus_handle, &tp_io_config, &tp_io_handle));

    esp_lcd_touch_config_t tp_cfg={
        .x_max=TOUCH_RAW_X_MAX,
        .y_max=TOUCH_RAW_Y_MAX,
        .rst_gpio_num=-1,
        .int_gpio_num=TOUCH_INT_GPIO,
        .levels={
            .reset=0,
            .interrupt=0,
        },
        .flags={
            .swap_xy=TOUCH_SWAP_XY,
            .mirror_x=TOUCH_MIRROR_X,
            .mirror_y=TOUCH_MIRROR_Y,
        },
    };
    
    ESP_ERROR_CHECK(esp_lcd_touch_new_i2c_gt911(tp_io_handle, &tp_cfg, &tp_handle));
    
    ESP_LOGI(TAG,"触摸初始化完成");
    return ESP_OK;
}