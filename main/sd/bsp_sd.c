#include "bsp_sd.h"
#include "driver/sdmmc_host.h"
#include "esp_log.h"

static const char *TAG="BSP_SD";

#define SD_CLK_PIN 31
#define SD_CMD_PIN 32
#define SD_D0_PIN 30
#define SD_D1_PIN 29
#define SD_D2_PIN 34
#define SD_D3_PIN 33

esp_err_t bsp_sd_init(void){
    ESP_LOGI(TAG,"初始化SDMMC");
    
    sdmmc_host_t host=SDMMC_HOST_DEFAULT();
    sdmmc_slot_config_t slot_config=SDMMC_SLOT_CONFIG_DEFAULT();
    
    slot_config.width=4; 
    slot_config.clk=SD_CLK_PIN;
    slot_config.cmd=SD_CMD_PIN;
    slot_config.d0=SD_D0_PIN;
    slot_config.d1=SD_D1_PIN;
    slot_config.d2=SD_D2_PIN;
    slot_config.d3=SD_D3_PIN;

    esp_err_t ret=sdmmc_host_init();
    if(ret!=ESP_OK){
        ESP_LOGE(TAG,"主机控制器初始化失败: %s",esp_err_to_name(ret));
        return ret;
    }

    ret=sdmmc_host_init_slot(host.slot,&slot_config);
    if(ret!=ESP_OK){
        ESP_LOGE(TAG,"槽位引脚初始化失败: %s",esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG,"SD初始化成功");
    return ESP_OK;
}