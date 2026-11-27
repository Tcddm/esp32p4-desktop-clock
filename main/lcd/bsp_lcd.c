#include "bsp_lcd.h"
#include "esp_log.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_st7796.h"
#include "esp_lcd_io_i80.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/ledc.h"

#define PIN_NUM_LCD_BK 53
#define PIN_NUM_LCD_RS 43
#define PIN_NUM_LCD_WR 44
#define PIN_NUM_LCD_RST 8
#define PIN_NUM_LCD_D0 45
#define PIN_NUM_LCD_D1 46
#define PIN_NUM_LCD_D2 47
#define PIN_NUM_LCD_D3 48
#define PIN_NUM_LCD_D4 49
#define PIN_NUM_LCD_D5 50
#define PIN_NUM_LCD_D6 51
#define PIN_NUM_LCD_D7 52

#define BSP_LCD_I80_PCLK_HZ (20 * 1000 * 1000)
#define BSP_LCD_TEST_CHUNK_LINES 32
#define BSP_LCD_CHECKER_SIZE 32

#define BSP_LCD_SWAP_XY 1
#define BSP_LCD_MIRROR_X 0
#define BSP_LCD_MIRROR_Y 0

#define BSP_LCD_COLOR_RGB565(r, g, b) \
    ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))


static const char *TAG="BSP_LCD";
esp_lcd_panel_handle_t panel_handle=NULL;
esp_lcd_panel_io_handle_t io_handle=NULL;
static uint8_t g_backlight=0;

static SemaphoreHandle_t lcd_trans_done_sem=NULL;

static const ledc_timer_config_t lcd_bl_ledc_timer={
    .duty_resolution=LEDC_TIMER_10_BIT,
    .freq_hz=2000,
    .speed_mode=LEDC_LOW_SPEED_MODE,
    .timer_num=LEDC_TIMER_0,
    .clk_cfg=LEDC_AUTO_CLK
};

static const ledc_channel_config_t lcd_bl_ledc_config={
    .channel=LEDC_CHANNEL_0,
    .duty=0,
    .gpio_num=PIN_NUM_LCD_BK,
    .speed_mode=LEDC_LOW_SPEED_MODE,
    .hpoint=0,
    .timer_sel=LEDC_TIMER_0
};

static bool lcd_on_color_trans_done(esp_lcd_panel_io_handle_t io,
                                    esp_lcd_panel_io_event_data_t *edata,
                                    void *user_ctx){
    BaseType_t high_task_woken=pdFALSE;
    if(lcd_trans_done_sem){
        xSemaphoreGiveFromISR(lcd_trans_done_sem,&high_task_woken);
    }
    return high_task_woken==pdTRUE;
}

static const st7796_lcd_init_cmd_t custom_cmd[]={
    {0xf0,(uint8_t[]){0xc3},1,0},
    {0xf0,(uint8_t[]){0x96},1,0},
    {0x36,(uint8_t[]){0x48},1,0},
    {0x3a,(uint8_t[]){0x55},1,0},
    {0xb4,(uint8_t[]){0x01},1,0},
    {0xb1,(uint8_t[]){0x80,0x10},2,0},
    {0xb5,(uint8_t[]){0x1f,0x50,0x00,0x20},4,0},
    {0xb6,(uint8_t[]){0x8a,0x07,0x3b},3,0},
    {0xc0,(uint8_t[]){0x80,0x64},2,0},
    {0xc1,(uint8_t[]){0x13},1,0},
    {0xc2,(uint8_t[]){0xa7},1,0},
    {0xc5,(uint8_t[]){0x09},1,0},
    {0xe8,(uint8_t[]){0x40,0x8a,0x00,0x00,0x29,0x19,0xa5,0x33},8,0},
    {0xe0,(uint8_t[]){0xf0,0x06,0x0b,0x07,0x06,0x05,0x2e,0x33,0x47,0x3a,0x17,0x16,0x2e,0x31},14,0},
    {0xe1,(uint8_t[]){0xf0,0x09,0x0d,0x09,0x08,0x23,0x2e,0x33,0x46,0x38,0x13,0x13,0x2c,0x32},14,0},
    {0xf0,(uint8_t[]){0x3c},1,0},
    {0xf0,(uint8_t[]){0x69},1,0},
    {0x35,(uint8_t[]){0x00},1,0},
    {0x11,(uint8_t[]){},0,120},
    {0x29,(uint8_t[]){},0,50},
    {0x21,(uint8_t[]){},0,0},
};

void bsp_lcd_set_backlight(uint8_t percent){
    if(percent>100){
        percent=100;
    }
    g_backlight=percent;
    ledc_set_duty(lcd_bl_ledc_config.speed_mode,lcd_bl_ledc_config.channel,g_backlight*10);
    ledc_update_duty(lcd_bl_ledc_config.speed_mode,lcd_bl_ledc_config.channel);
    ESP_LOGI(TAG,"背光=%d%%",g_backlight);
}

uint8_t bsp_lcd_get_backlight(void){
    return g_backlight;
}

esp_err_t bsp_lcd_init(void){
    ESP_LOGI(TAG,"初始化背光");
    gpio_config_t bk_gpio_config={
        .mode=GPIO_MODE_OUTPUT,
        .pin_bit_mask=1ULL << PIN_NUM_LCD_BK
    };
    ESP_ERROR_CHECK(gpio_config(&bk_gpio_config));
    ESP_ERROR_CHECK(ledc_timer_config(&lcd_bl_ledc_timer));
    ESP_ERROR_CHECK(ledc_channel_config(&lcd_bl_ledc_config));

    ESP_LOGI(TAG,"初始化I8080总线");
    esp_lcd_i80_bus_handle_t i80_bus=NULL;
    esp_lcd_i80_bus_config_t bus_config={
        .clk_src=LCD_CLK_SRC_DEFAULT,
        .dc_gpio_num=PIN_NUM_LCD_RS,
        .wr_gpio_num=PIN_NUM_LCD_WR,
        .data_gpio_nums={
            PIN_NUM_LCD_D0,PIN_NUM_LCD_D1,PIN_NUM_LCD_D2,PIN_NUM_LCD_D3,
            PIN_NUM_LCD_D4,PIN_NUM_LCD_D5,PIN_NUM_LCD_D6,PIN_NUM_LCD_D7
        },
        .bus_width=8,
        .max_transfer_bytes=BSP_LCD_H_RES*BSP_LCD_V_RES*sizeof(uint16_t)
    };
    ESP_ERROR_CHECK(esp_lcd_new_i80_bus(&bus_config,&i80_bus));

    ESP_LOGI(TAG,"初始化面板IO(pclk=%d)",BSP_LCD_I80_PCLK_HZ);
    if(lcd_trans_done_sem==NULL){
        lcd_trans_done_sem=xSemaphoreCreateBinary();
    }
    esp_lcd_panel_io_i80_config_t io_config={
        .cs_gpio_num=-1,
        .pclk_hz=BSP_LCD_I80_PCLK_HZ,
        .on_color_trans_done=lcd_on_color_trans_done,
        .user_ctx=NULL,
        .trans_queue_depth=10,
        .dc_levels={
            .dc_idle_level=0,
            .dc_cmd_level=0,
            .dc_dummy_level=0,
            .dc_data_level=1
        },
        .lcd_cmd_bits=8,
        .lcd_param_bits=8,
        .flags={
            .swap_color_bytes=1,
            .pclk_active_neg=0,
            .pclk_idle_low=0,
            .reverse_color_bits=0
        }
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_i80(i80_bus,&io_config,&io_handle));

    ESP_LOGI(TAG,"初始化ST7796驱动");
    st7796_vendor_config_t vendor_config={
        .init_cmds=custom_cmd,
        .init_cmds_size=sizeof(custom_cmd)/sizeof(st7796_lcd_init_cmd_t),
        .flags={
            .use_mipi_interface=0
        }
    };

    esp_lcd_panel_dev_config_t panel_config={
        .reset_gpio_num=PIN_NUM_LCD_RST,
        .rgb_ele_order=LCD_RGB_ELEMENT_ORDER_BGR,
        .bits_per_pixel=16,
        .vendor_config=&vendor_config
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7796(io_handle,&panel_config,&panel_handle));

    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel_handle));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel_handle));
    ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(panel_handle,BSP_LCD_SWAP_XY));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel_handle,BSP_LCD_MIRROR_X,BSP_LCD_MIRROR_Y));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel_handle,true));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_handle,true));

    ESP_LOGI(TAG,"LCD初始化完成");
    return ESP_OK;
}

esp_err_t bsp_lcd_draw_bitmap_async(int x_start,int y_start,
                                    int x_end,int y_end,
                                    const void *data){
    if(panel_handle==NULL){
        return ESP_ERR_INVALID_STATE;
    }
    return esp_lcd_panel_draw_bitmap(panel_handle,
                                     x_start,y_start,
                                     x_end,y_end,data);
}

esp_err_t bsp_lcd_wait_trans_done(uint32_t timeout_ms){
    if(lcd_trans_done_sem==NULL){
        return ESP_ERR_INVALID_STATE;
    }
    if(xSemaphoreTake(lcd_trans_done_sem,pdMS_TO_TICKS(timeout_ms))!=pdTRUE){
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

esp_err_t bsp_lcd_draw_bitmap_wait(int x_start,int y_start,
                                   int x_end,int y_end,
                                   const void *data,uint32_t timeout_ms){
    if(panel_handle==NULL || lcd_trans_done_sem==NULL){
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(lcd_trans_done_sem,0);

    esp_err_t ret=bsp_lcd_draw_bitmap_async(x_start,y_start,x_end,y_end,data);
    if(ret!=ESP_OK){
        return ret;
    }

    return bsp_lcd_wait_trans_done(timeout_ms);
}

#if BSP_LCD_TEST
static uint16_t *lcd_test_alloc_chunk(size_t lines){
    return heap_caps_malloc((size_t)BSP_LCD_H_RES*lines*sizeof(uint16_t),
                            MALLOC_CAP_DMA|MALLOC_CAP_INTERNAL);
}

static esp_err_t lcd_test_draw_chunk(int y_start,int y_end,const uint16_t *buf){
    esp_err_t ret=bsp_lcd_draw_bitmap_wait(0,y_start,
                                            BSP_LCD_H_RES,y_end,
                                            buf,1000);
    if(ret!=ESP_OK){
        ESP_LOGE(TAG,"绘制失败: %s",esp_err_to_name(ret));
    }
    return ret;
}

static esp_err_t lcd_test_render_rows(void (*paint)(uint16_t *buf,int y,int rows)){
    size_t lines=BSP_LCD_TEST_CHUNK_LINES;
    uint16_t *buf=lcd_test_alloc_chunk(lines);
    if(buf==NULL){
        ESP_LOGE(TAG,"内存分配失败");
        return ESP_ERR_NO_MEM;
    }
    esp_err_t ret=ESP_OK;
    for(int y=0;y<BSP_LCD_V_RES;y+=lines){
        int rows=(int)lines;
        if(y+rows>BSP_LCD_V_RES){
            rows=BSP_LCD_V_RES-y;
        }
        paint(buf,y,rows);
        ret=lcd_test_draw_chunk(y,y+rows,buf);
        if(ret!=ESP_OK){
            break;
        }
    }
    free(buf);
    return ret;
}

static esp_err_t lcd_test_fill_color(uint16_t color){
    size_t lines=BSP_LCD_TEST_CHUNK_LINES;
    size_t pixels=(size_t)BSP_LCD_H_RES*lines;
    uint16_t *buf=lcd_test_alloc_chunk(lines);
    if(buf==NULL){
        ESP_LOGE(TAG,"内存分配失败");
        return ESP_ERR_NO_MEM;
    }
    for(size_t i=0;i<pixels;i++){
        buf[i]=color;
    }
    esp_err_t ret=ESP_OK;
    for(int y=0;y<BSP_LCD_V_RES;y+=lines){
        int rows=(int)lines;
        if(y+rows>BSP_LCD_V_RES){
            rows=BSP_LCD_V_RES-y;
        }
        ret=lcd_test_draw_chunk(y,y+rows,buf);
        if(ret!=ESP_OK){
            break;
        }
    }
    free(buf);
    return ret;
}

static void lcd_test_paint_color_bars(uint16_t *buf,int y,int rows){
    static const uint16_t colors[8]={
        BSP_LCD_COLOR_RGB565(255,255,255),
        BSP_LCD_COLOR_RGB565(255,255,0),
        BSP_LCD_COLOR_RGB565(0,255,255),
        BSP_LCD_COLOR_RGB565(0,255,0),
        BSP_LCD_COLOR_RGB565(255,0,255),
        BSP_LCD_COLOR_RGB565(255,0,0),
        BSP_LCD_COLOR_RGB565(0,0,255),
        BSP_LCD_COLOR_RGB565(0,0,0)
    };
    (void)y;
    for(int r=0;r<rows;r++){
        for(int x=0;x<BSP_LCD_H_RES;x++){
            int bar=x*8/BSP_LCD_H_RES;
            buf[r*BSP_LCD_H_RES+x]=colors[bar];
        }
    }
}

static void lcd_test_paint_gradient(uint16_t *buf,int y,int rows){
    (void)y;
    for(int r=0;r<rows;r++){
        for(int x=0;x<BSP_LCD_H_RES;x++){
            uint8_t v=(uint8_t)((uint32_t)x*255/(BSP_LCD_H_RES-1));
            buf[r*BSP_LCD_H_RES+x]=BSP_LCD_COLOR_RGB565(v,v,v);
        }
    }
}

static void lcd_test_paint_checkerboard(uint16_t *buf,int y,int rows){
    for(int r=0;r<rows;r++){
        for(int x=0;x<BSP_LCD_H_RES;x++){
            bool on=(((x/BSP_LCD_CHECKER_SIZE)+(y+r)/BSP_LCD_CHECKER_SIZE)&1)!=0;
            buf[r*BSP_LCD_H_RES+x]=on?0xFFFF:0x0000;
        }
    }
}

void bsp_lcd_test_screen(void){
    static const uint16_t solid_colors[]={
        BSP_LCD_COLOR_RGB565(255,0,0),
        BSP_LCD_COLOR_RGB565(0,255,0),
        BSP_LCD_COLOR_RGB565(0,0,255),
        BSP_LCD_COLOR_RGB565(255,255,255),
        BSP_LCD_COLOR_RGB565(0,0,0)
    };
    static const char *solid_names[]={"红","绿","蓝","白","黑"};

    if(panel_handle==NULL){
        ESP_LOGE(TAG,"LCD尚未初始化");
        return;
    }

    ESP_LOGI(TAG,"开始屏幕测试: 纯色/彩条/渐变/棋盘格");

    for(size_t i=0;i<sizeof(solid_colors)/sizeof(solid_colors[0]);i++){
        ESP_LOGI(TAG,"纯色: %s",solid_names[i]);
        if(lcd_test_fill_color(solid_colors[i])!=ESP_OK){
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    ESP_LOGI(TAG,"彩条");
    if(lcd_test_render_rows(lcd_test_paint_color_bars)!=ESP_OK){
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(1000));

    ESP_LOGI(TAG,"渐变");
    if(lcd_test_render_rows(lcd_test_paint_gradient)!=ESP_OK){
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(1000));

    ESP_LOGI(TAG,"棋盘格");
    if(lcd_test_render_rows(lcd_test_paint_checkerboard)!=ESP_OK){
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(1000));

    ESP_LOGI(TAG,"屏幕测试完成");
}
#endif