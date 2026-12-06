#include "bsp_audio.h"
#include "driver/i2s_std.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/portmacro.h"
#include "esp_heap_caps.h"
#include <string.h>
#include "soc/gpio_struct.h"
#include "soc/io_mux_struct.h"
#include "soc/io_mux_reg.h"
#include "soc/pmu_struct.h"
#include "esp_ldo_regulator.h"

#define I2S_BCLK_PIN 40
#define I2S_LRCK_PIN 42
#define I2S_DOUT_PIN 41
#define PA_MUTE_PIN 4 //PAM8406 MUTE (active low: low = mute)
#define PA_SHDN_PIN 5 //PAM8406 SHDN (active low: low = shutdown)
#define DAC_XSMT_PIN 3 //PCM5102A XSMT (active low: low = soft mute)

#define AUDIO_SAMPLE_RATE 44100
#define AUDIO_TEST_CHUNK_FRAMES 256
#define AUDIO_TEST_AMPLITUDE 5000

#define BSP_SD1_LDO_CHAN 4
#define BSP_SD1_LDO_MV 3300
#define BSP_AUDIO_DEFAULT_VOLUME 2

//音量曲线：0~100映射为dB线性数字增益，100%对应BSP_AUDIO_MAX_DB，0为静音
//v1:PAM8406约+24dB增益，100%只给-24dB以留约4dB余量，v2改硬件后只需调小HW_GAIN
#define BSP_AUDIO_HW_GAIN_DB 24.0f
#define BSP_AUDIO_TARGET_TOTAL_DB 0.0f
#define BSP_AUDIO_MAX_DB (BSP_AUDIO_TARGET_TOTAL_DB - BSP_AUDIO_HW_GAIN_DB)
#define BSP_AUDIO_MIN_DB (-48.0f)
#define BSP_AUDIO_GAIN_ONE 16384 //Q14

static const char *TAG="BSP_AUDIO";
static i2s_chan_handle_t tx_chan=NULL;
static uint8_t g_volume=BSP_AUDIO_DEFAULT_VOLUME;
static bool g_muted=false;
static int16_t *g_gain_buf=NULL;
static size_t g_gain_samples=0;
static uint16_t g_gain_q14[101];
static bool g_gain_ready=false;

static esp_ldo_channel_handle_t g_sd1_ldo_chan=NULL;

static void dump_ldo_state(const char *stage){
    static const int idx[4]={0,3,1,4};
    for(int unit=0;unit<4;unit++){
        int i=idx[unit];
        ESP_LOGI(TAG,"[%s] VO%d: xpd=%d tieh=%d owner_hw=%d dref=%d mul=%d",
                 stage,unit+1,
                 (int)PMU.ext_ldo[i].pmu_ext_ldo.xpd,
                 (int)PMU.ext_ldo[i].pmu_ext_ldo.tieh,
                 (int)PMU.ext_ldo[i].pmu_ext_ldo.force_tieh_sel,
                 (int)PMU.ext_ldo[i].pmu_ext_ldo_ana.dref,
                 (int)PMU.ext_ldo[i].pmu_ext_ldo_ana.mul);
    }
}

void bsp_audio_ldo_init(void){
    dump_ldo_state("before");
    esp_ldo_channel_config_t cfg={
        .chan_id=BSP_SD1_LDO_CHAN,
        .voltage_mv=BSP_SD1_LDO_MV
    };
    esp_err_t ret=esp_ldo_acquire_channel(&cfg,&g_sd1_ldo_chan);
    if(ret==ESP_OK){
        ESP_LOGI(TAG,"LDO VO%d 设置为 %dmV 成功",BSP_SD1_LDO_CHAN,BSP_SD1_LDO_MV);
    }else{
        ESP_LOGE(TAG,"LDO VO%d 设置为 %dmV 失败: %s",BSP_SD1_LDO_CHAN,BSP_SD1_LDO_MV,esp_err_to_name(ret));
    }
    dump_ldo_state("after");
}

static esp_err_t audio_gain_ensure(size_t samples){
    if(samples<=g_gain_samples){
        return ESP_OK;
    }
    int16_t *buf=(int16_t *)heap_caps_realloc(g_gain_buf,samples*sizeof(int16_t),
                                              MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    if(buf==NULL){
        return ESP_ERR_NO_MEM;
    }
    g_gain_buf=buf;
    g_gain_samples=samples;
    return ESP_OK;
}

static void volume_table_init(void){
    if(g_gain_ready){
        return;
    }

    for(int v=0;v<=100;v++){
        if(v==0){
            g_gain_q14[v]=0;
            continue;
        }

        float t=(float)v/100.0f;
        float db=BSP_AUDIO_MIN_DB+t*(BSP_AUDIO_MAX_DB-BSP_AUDIO_MIN_DB);
        float g=powf(10.0f,db/20.0f);
        uint32_t q=(uint32_t)(g*BSP_AUDIO_GAIN_ONE+0.5f);
        if(q>(uint32_t)BSP_AUDIO_GAIN_ONE){
            q=BSP_AUDIO_GAIN_ONE;
        }
        g_gain_q14[v]=(uint16_t)q;
    }

    g_gain_ready=true;
}

static esp_err_t audio_write(const void *data,size_t bytes){
    const uint8_t *out=(const uint8_t *)data;

    if(!g_gain_ready){
        volume_table_init();
    }

    if(bytes>=2){
        size_t samples=bytes/2;
        esp_err_t gain_ret=audio_gain_ensure(samples);
        if(gain_ret!=ESP_OK){
            ESP_LOGE(TAG,"gain buffer alloc failed");
            return gain_ret;
        }

        const int16_t *src=(const int16_t *)data;
        uint8_t vol=(g_volume>100) ? 100 : g_volume;
        int32_t gain=(int32_t)g_gain_q14[vol];

        for(size_t i=0;i<samples;i++){
            int32_t v=((int32_t)src[i]*gain+(1<<13))>>14;
            if(v>32767){
                v=32767;
            }else if(v<-32768){
                v=-32768;
            }
            g_gain_buf[i]=(int16_t)v;
        }

        size_t tail=bytes-samples*2;
        if(tail){
            memcpy((uint8_t *)g_gain_buf+samples*2,
                   (const uint8_t *)data+samples*2,tail);
        }
        out=(const uint8_t *)g_gain_buf;
    }

    size_t total=0;
    while(total<bytes){
        size_t written=0;
        esp_err_t ret=i2s_channel_write(tx_chan,out+total,bytes-total,&written,portMAX_DELAY);
        if(ret!=ESP_OK){
            ESP_LOGE(TAG,"i2s_channel_write失败: %s (已写 %u/%u 字节)",
                     esp_err_to_name(ret),(unsigned)total,(unsigned)bytes);
            return ret;
        }
        if(written==0){
            ESP_LOGW(TAG,"i2s_channel_write写入0字节,停止本次写入");
            break;
        }
        total+=written;
    }
    return ESP_OK;
}

static int16_t *audio_alloc_buffer(int16_t **buffer,size_t *bytes){
    int16_t *buf=heap_caps_calloc(AUDIO_TEST_CHUNK_FRAMES*2,sizeof(int16_t),MALLOC_CAP_DMA);
    if(buf==NULL){
        ESP_LOGE(TAG,"内存分配失败");
        return NULL;
    }
    *buffer=buf;
    *bytes=AUDIO_TEST_CHUNK_FRAMES*2*sizeof(int16_t);
    return buf;
}

static void pa_enable(void){
    gpio_set_level(PA_SHDN_PIN,1);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PA_MUTE_PIN,1);
    vTaskDelay(pdMS_TO_TICKS(20));
}

static void pa_disable(void){
    gpio_set_level(PA_MUTE_PIN,0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PA_SHDN_PIN,0);
    vTaskDelay(pdMS_TO_TICKS(10));
}

void bsp_audio_set_volume(uint8_t percent){
    if(percent>100){
        percent=100;
    }
    g_volume=percent;
    ESP_LOGD(TAG,"音量=%d%%",g_volume);
}

uint8_t bsp_audio_get_volume(void){
    return g_volume;
}


static i2s_std_clk_config_t bsp_audio_make_clk_cfg(uint32_t rate){
    i2s_std_clk_config_t cfg=I2S_STD_CLK_DEFAULT_CONFIG(rate);
    cfg.clk_src=I2S_CLK_SRC_APLL;
    cfg.mclk_multiple=I2S_MCLK_MULTIPLE_256;
    return cfg;
}

static void bsp_audio_play_silence(uint32_t duration_ms){
    int16_t *buffer=NULL;
    size_t bytes=0;
    if(audio_alloc_buffer(&buffer,&bytes)==NULL){
        return;
    }

    uint64_t total_frames=(uint64_t)AUDIO_SAMPLE_RATE*duration_ms/1000;
    if(total_frames<AUDIO_TEST_CHUNK_FRAMES){
        total_frames=AUDIO_TEST_CHUNK_FRAMES;
    }
    uint64_t written_frames=0;
    while(written_frames<total_frames){
        audio_write(buffer,bytes);
        written_frames+=AUDIO_TEST_CHUNK_FRAMES;
    }
    free(buffer);
}

esp_err_t bsp_audio_init(void){
    volume_table_init();
    ESP_LOGI(TAG,"初始化DAC和功放控制脚");

    gpio_config_t ctrl_conf={
        .mode=GPIO_MODE_OUTPUT,
        .pin_bit_mask=(1ULL << DAC_XSMT_PIN) |
                    (1ULL << PA_MUTE_PIN) |
                    (1ULL << PA_SHDN_PIN)
    };
    ESP_ERROR_CHECK(gpio_config(&ctrl_conf));

    gpio_set_level(DAC_XSMT_PIN,0);
    gpio_set_level(PA_MUTE_PIN,0);
    gpio_set_level(PA_SHDN_PIN,0);

    ESP_LOGI(TAG,"初始化输出i2s总线");
    i2s_chan_config_t chan_cfg=I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0,I2S_ROLE_MASTER);
    chan_cfg.auto_clear_after_cb=true;
    chan_cfg.auto_clear_before_cb=true;
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg,&tx_chan,NULL));

    i2s_std_slot_config_t slot_cfg=
        I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,I2S_SLOT_MODE_STEREO);

    i2s_std_config_t std_cfg={
        .clk_cfg=bsp_audio_make_clk_cfg(AUDIO_SAMPLE_RATE),
        .slot_cfg=slot_cfg,
        .gpio_cfg={
            .bclk=I2S_BCLK_PIN,
            .ws=I2S_LRCK_PIN,
            .dout=I2S_DOUT_PIN,
            .din=I2S_GPIO_UNUSED
        }
    };
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx_chan,&std_cfg));

    ESP_ERROR_CHECK(i2s_channel_enable(tx_chan));


    bsp_audio_play_silence(20);

    ESP_LOGI(TAG,"音频输出初始化完成");
    return ESP_OK;
}

void bsp_audio_unmute(void){
    ESP_LOGI(TAG,"解除静音");

    bsp_audio_play_silence(50);

    gpio_set_level(DAC_XSMT_PIN,1);
    vTaskDelay(pdMS_TO_TICKS(50));

    pa_enable();
    g_muted=false;

    ESP_LOGI(TAG,"声音已开启");
}

void bsp_audio_mute(void){
    ESP_LOGI(TAG,"启用静音");

    pa_disable();

    gpio_set_level(DAC_XSMT_PIN,0);
    g_muted=true;

    ESP_LOGI(TAG,"声音已关闭");
}

bool bsp_audio_is_muted(void){
    return g_muted;
}

static void bsp_audio_test_tone_amp(uint32_t frequency_hz,uint32_t duration_ms,int16_t amplitude){
    if(frequency_hz==0){
        frequency_hz=1000;
    }
    if(amplitude<0){
        amplitude=-amplitude;
    }
    if(amplitude>AUDIO_TEST_AMPLITUDE){
        amplitude=AUDIO_TEST_AMPLITUDE;
    }
    ESP_LOGI(TAG,"播放%uHz正弦波 %u ms, 幅度%u",
             (unsigned)frequency_hz,(unsigned)duration_ms,(unsigned)amplitude);

    int16_t *buffer=NULL;
    size_t bytes=0;
    if(audio_alloc_buffer(&buffer,&bytes)==NULL){
        return;
    }

    const double phase_step=2.0*M_PI*frequency_hz/AUDIO_SAMPLE_RATE;
    double phase=0.0;

    uint64_t total_frames=(uint64_t)AUDIO_SAMPLE_RATE*duration_ms/1000;
    uint64_t written_frames=0;
    while(written_frames<total_frames){
        size_t frames=AUDIO_TEST_CHUNK_FRAMES;
        if(total_frames-written_frames<frames){
            frames=(size_t)(total_frames-written_frames);
        }
        for(size_t i=0;i<frames;i++){
            int16_t sample=(int16_t)(sin(phase)*amplitude);
            phase+=phase_step;
            if(phase>=2.0*M_PI){
                phase-=2.0*M_PI;
            }
            buffer[i*2]=sample;
            buffer[i*2+1]=sample;
        }
        audio_write(buffer,frames*2*sizeof(int16_t));
        written_frames+=frames;
    }
    free(buffer);
    ESP_LOGI(TAG,"正弦波播放完毕");
}

static void bsp_audio_test_tone(uint32_t frequency_hz,uint32_t duration_ms){
    bsp_audio_test_tone_amp(frequency_hz,duration_ms,AUDIO_TEST_AMPLITUDE);
}

void bsp_audio_test_sound(void){
    bsp_audio_test_tone(1000,3000);
}

esp_err_t bsp_audio_write_pcm(const void *data,size_t bytes){
    return audio_write(data,bytes);
}

esp_err_t bsp_audio_set_sample_rate(uint32_t rate){
    i2s_std_clk_config_t clk_cfg=bsp_audio_make_clk_cfg(rate);
    i2s_channel_disable(tx_chan);
    esp_err_t ret=i2s_channel_reconfig_std_clock(tx_chan,&clk_cfg);
    if(ret!=ESP_OK){
        i2s_std_clk_config_t fallback=I2S_STD_CLK_DEFAULT_CONFIG(rate);
        ret=i2s_channel_reconfig_std_clock(tx_chan,&fallback);
    }
    i2s_channel_enable(tx_chan);
    return ret;
}

