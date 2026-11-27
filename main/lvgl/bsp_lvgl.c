#include "bsp_lvgl.h"
#include "lcd/bsp_lcd.h"
#include "lcd/bsp_touch.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "lvgl.h"
#include "lv_demos.h"


#define LVGL_BUF_LINES 60
#define LVGL_TICK_PERIOD_US 2000
#define LVGL_TASK_PERIOD_MS 10
#define LVGL_TASK_STACK 10240
#define LVGL_TASK_PRIO 5
#define LVGL_FLUSH_TIMEOUT_MS 1000

static const char *TAG="BSP_LVGL";

static lv_color_t *g_draw_buf_mem;
static lv_color_t *g_draw_buf_mem2;
static lv_disp_draw_buf_t g_draw_buf;
static lv_disp_drv_t g_disp_drv;
static lv_indev_drv_t g_indev_drv;
static esp_timer_handle_t g_tick_timer;
static SemaphoreHandle_t g_lock;
static TaskHandle_t g_task;
static bool g_flush_pending;


/*显示*/
static void lvgl_flush_cb(lv_disp_drv_t *drv,const lv_area_t *area,
                          lv_color_t *color_p){
    esp_err_t ret=bsp_lcd_draw_bitmap_async(area->x1,area->y1,
                                            area->x2+1,area->y2+1,
                                            color_p);
    if(ret!=ESP_OK){
        ESP_LOGW(TAG,"flush start failed: %s",esp_err_to_name(ret));
        g_flush_pending=false;
        lv_disp_flush_ready(drv);
        return;
    }
    g_flush_pending=true;
}

static void lvgl_wait_cb(lv_disp_drv_t *drv){
    if(!g_flush_pending){
        return;
    }
    esp_err_t ret=bsp_lcd_wait_trans_done(LVGL_FLUSH_TIMEOUT_MS);
    if(ret!=ESP_OK){
        ESP_LOGW(TAG,"flush wait failed: %s",esp_err_to_name(ret));
    }
    g_flush_pending=false;
    lv_disp_flush_ready(drv);
}

static esp_err_t lvgl_disp_init(void){
    size_t px=BSP_LCD_H_RES*LVGL_BUF_LINES;
    size_t bytes=px*sizeof(lv_color_t);

    g_draw_buf_mem=heap_caps_malloc(bytes,
                                    MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if(g_draw_buf_mem==NULL){
        ESP_LOGE(TAG,"分配显示缓冲区失败");
        return ESP_ERR_NO_MEM;
    }

    g_draw_buf_mem2=heap_caps_malloc(bytes,
                                     MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if(g_draw_buf_mem2==NULL){
        ESP_LOGW(TAG,"分配第二显示缓冲区失败，使用单缓冲");
    }

    lv_disp_draw_buf_init(&g_draw_buf,g_draw_buf_mem,g_draw_buf_mem2,px);

    lv_disp_drv_init(&g_disp_drv);
    g_disp_drv.hor_res=BSP_LCD_H_RES;
    g_disp_drv.ver_res=BSP_LCD_V_RES;
    g_disp_drv.draw_buf=&g_draw_buf;
    g_disp_drv.flush_cb=lvgl_flush_cb;
    g_disp_drv.wait_cb=lvgl_wait_cb;

    if(lv_disp_drv_register(&g_disp_drv)==NULL){
        ESP_LOGE(TAG,"注册显示失败");
        return ESP_FAIL;
    }
    return ESP_OK;
}

/*触摸*/
static void lvgl_touch_read_cb(lv_indev_drv_t *drv,lv_indev_data_t *data){
    (void)drv;

    esp_lcd_touch_point_data_t pt[1];
    uint8_t cnt=0;

    esp_err_t ret=esp_lcd_touch_read_data(tp_handle);
    if(ret==ESP_OK &&
        esp_lcd_touch_get_data(tp_handle,pt,&cnt,1)==ESP_OK &&
        cnt>0){
        data->point.x=pt[0].x;
        data->point.y=pt[0].y;
        data->state=LV_INDEV_STATE_PRESSED;
    }else{
        data->state=LV_INDEV_STATE_RELEASED;
    }
}

static esp_err_t lvgl_indev_init(void){
    if(tp_handle==NULL){
        return ESP_ERR_INVALID_STATE;
    }

    lv_indev_drv_init(&g_indev_drv);
    g_indev_drv.type=LV_INDEV_TYPE_POINTER;
    g_indev_drv.read_cb=lvgl_touch_read_cb;

    if(lv_indev_drv_register(&g_indev_drv)==NULL){
        return ESP_FAIL;
    }
    return ESP_OK;
}

/*时钟*/
static void lvgl_tick_cb(void *arg){
    (void)arg;
    lv_tick_inc(LVGL_TICK_PERIOD_US/1000);
}

static esp_err_t lvgl_tick_init(void){
    const esp_timer_create_args_t args={
        .callback=lvgl_tick_cb,
        .name="lvgl_tick",
    };

    esp_err_t ret=esp_timer_create(&args,&g_tick_timer);
    if(ret!=ESP_OK){
        return ret;
    }
    return esp_timer_start_periodic(g_tick_timer,LVGL_TICK_PERIOD_US);
}

/*任务与锁*/
static void lvgl_task(void *arg){
    (void)arg;

    while(1){
        if(bsp_lvgl_lock()){
            lv_timer_handler();
            bsp_lvgl_unlock();
        }
        vTaskDelay(pdMS_TO_TICKS(LVGL_TASK_PERIOD_MS));
    }
}

bool bsp_lvgl_lock(void){
    return (g_lock!=NULL) &&
           (xSemaphoreTake(g_lock,portMAX_DELAY)==pdTRUE);
}

void bsp_lvgl_unlock(void){
    if(g_lock!=NULL){
        xSemaphoreGive(g_lock);
    }
}

/*初始化*/
esp_err_t bsp_lvgl_init(void){
    if(g_task!=NULL){
        return ESP_OK;
    }
    if(panel_handle==NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    g_lock=xSemaphoreCreateMutex();
    if(g_lock==NULL) {
        return ESP_ERR_NO_MEM;
    }

    g_flush_pending=false;

    lv_init();

    esp_err_t ret=lvgl_disp_init();
    if(ret!=ESP_OK){
        return ret;
    }

    ret=lvgl_tick_init();
    if(ret!=ESP_OK){
        return ret;
    }

    if(lvgl_indev_init()!=ESP_OK){
        ESP_LOGW(TAG,"触摸不存在，仅显示");
    }

    if(xTaskCreate(lvgl_task,"lvgl",
                   LVGL_TASK_STACK,NULL,
                   LVGL_TASK_PRIO,&g_task)!=pdPASS){
        return ESP_ERR_NO_MEM;
    }

    return ESP_OK;
}

esp_err_t bsp_lvgl_start_music_demo(void){
    if(!bsp_lvgl_lock()){
        return ESP_ERR_INVALID_STATE;
    }
    lv_demo_music();
    bsp_lvgl_unlock();
    return ESP_OK;
}