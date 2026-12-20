#include "bsp_i2c.h"

#include "driver/gpio.h"
#include "esp_log.h"

static const char *TAG="BSP_I2C";

static i2c_master_bus_handle_t g_i2c0_bus;

esp_err_t bsp_i2c_init(void){
    if(g_i2c0_bus!=NULL){
        return ESP_OK;
    }

    i2c_master_bus_config_t bus_cfg={
        .clk_source=I2C_CLK_SRC_DEFAULT,
        .i2c_port=I2C_NUM_0,
        .scl_io_num=GPIO_NUM_6,
        .sda_io_num=GPIO_NUM_7,
        .glitch_ignore_cnt=7,
        .flags.enable_internal_pullup=false
    };

    esp_err_t err=i2c_new_master_bus(&bus_cfg,&g_i2c0_bus);
    if(err!=ESP_OK){
        ESP_LOGE(TAG,"I2C0初始化失败: %s",esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG,"I2C0初始化完成 SCL=%d SDA=%d",GPIO_NUM_6,GPIO_NUM_7);
    return ESP_OK;
}

i2c_master_bus_handle_t bsp_i2c_bus(void){
    return g_i2c0_bus;
}
