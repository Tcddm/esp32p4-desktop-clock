#include "bsp_audio.h"
#include "driver/i2s_std.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/portmacro.h"
#include "esp_heap_caps.h"

static const char *TAG="BSP_AUDIO";
static i2s_chan_handle_t tx_chan=NULL;

#define I2S_BCLK_PIN 40
#define I2S_LRCK_PIN 42
#define I2S_DOUT_PIN 41
#define PA_MUTE_PIN 4 //PAM8406 MUTE
#define PA_SHDN_PIN 5 //PAM8406 SHDN
#define DAC_XSMT_PIN 3

esp_err_t bsp_audio_init(void){
    ESP_LOGI(TAG,"初始化DAC和功放控制脚");
    
    gpio_config_t ctrl_conf={
        .mode=GPIO_MODE_OUTPUT,
        .pin_bit_mask=(1ULL << DAC_XSMT_PIN) | 
                    (1ULL << PA_MUTE_PIN) | 
                    (1ULL << PA_SHDN_PIN)
    };
    gpio_config(&ctrl_conf);
    
    gpio_set_level(DAC_XSMT_PIN,0); 
    gpio_set_level(PA_MUTE_PIN,0);
    gpio_set_level(PA_SHDN_PIN,0);

    ESP_LOGI(TAG,"初始化输出i2s总线");
    i2s_chan_config_t chan_cfg=I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0,I2S_ROLE_MASTER);
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg,&tx_chan,NULL));

    i2s_std_config_t std_cfg={
        .clk_cfg=I2S_STD_CLK_DEFAULT_CONFIG(44100), //44.1kHz 44100
        .slot_cfg=I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,I2S_SLOT_MODE_STEREO),
        .gpio_cfg={
            .mclk=I2S_GPIO_UNUSED,
            .bclk=I2S_BCLK_PIN,
            .ws=I2S_LRCK_PIN,
            .dout=I2S_DOUT_PIN,
            .din=I2S_GPIO_UNUSED
        }
    };
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx_chan,&std_cfg));
    ESP_ERROR_CHECK(i2s_channel_enable(tx_chan));

    ESP_LOGI(TAG,"音频输出初始化完成");
    return ESP_OK;
}

void bsp_audio_unmute(void){
    ESP_LOGI(TAG,"解除静音");

    gpio_set_level(DAC_XSMT_PIN,1);
    vTaskDelay(pdMS_TO_TICKS(20)); 
    
    
    gpio_set_level(PA_SHDN_PIN,1);
    vTaskDelay(pdMS_TO_TICKS(10)); 
    
    gpio_set_level(PA_MUTE_PIN,1);
    
    ESP_LOGI(TAG,"声音已开启");
}

void bsp_audio_mute(void){
    ESP_LOGI(TAG,"启用静音");

    gpio_set_level(PA_MUTE_PIN,0);
    
    gpio_set_level(PA_SHDN_PIN,0);
    vTaskDelay(pdMS_TO_TICKS(10)); 

    gpio_set_level(DAC_XSMT_PIN,0); 
    
    ESP_LOGI(TAG,"声音已关闭");
}

void bsp_audio_test_sound(void){
    ESP_LOGI(TAG,"开始播放1kHz正弦波");

    int16_t *buffer=heap_caps_malloc(256*2*sizeof(int16_t),MALLOC_CAP_DMA);
    if(buffer==NULL){
        ESP_LOGE(TAG,"内存分配失败");
        return;
    }

    for (int j=0;j<100;j++){
        for(int i=0;i<256;i++){
            int16_t sample=(int16_t)(sin(i*2*M_PI*1000/44100)*30000);
            buffer[i*2]=sample;
            buffer[i*2+1]=sample;
        }
        size_t bytes_written;
        i2s_channel_write(tx_chan,buffer,256*2*sizeof(int16_t),&bytes_written,portMAX_DELAY);
    }
    free(buffer);
    ESP_LOGI(TAG,"测试音播放完毕");
}
