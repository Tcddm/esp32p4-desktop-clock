#include "ui_main.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "boot/ui_boot.h"
#include "home/ui_home.h"
#include "lvgl/bsp_lvgl.h"
#include "sd/bsp_sd.h"
#include "update/ota_service.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG="CLOCK_UI";

#define UI_FONT_FS_PATH BSP_SD_FONT_PATH
#define UI_FONT_MAX_SIZE (24 * 1024 * 1024)

#define UI_BOOT_TASK_STACK 8192
#define UI_BOOT_TASK_PRIO 4
#define UI_BOOT_TIMEOUT_MS 15000
#define UI_BOOT_RETRY_MS 500
#define UI_BOOT_CHUNK_SIZE (64 * 1024)

#define UI_MEM_LOG_ENABLE 0
#define UI_MEM_LOG_INTERVAL_MS 1000

static uint8_t *s_ttf_data;
static size_t s_ttf_size;

static bool s_boot_warned;

static uint8_t *ui_read_ttf(size_t *out_size){
    uint8_t *data=NULL;
    size_t total=0;
    size_t file_size=0;
    int last_pct=-1;

    if(!bsp_sd_lock(1000)){
        return NULL;
    }
    if(bsp_sd_get_card()==NULL){
        bsp_sd_unlock();
        return NULL;
    }

    FILE *fp=fopen(UI_FONT_FS_PATH,"rb");
    if(fp==NULL){
        if(!s_boot_warned){
            ESP_LOGW(TAG,"TTF not found: %s",UI_FONT_FS_PATH);
            s_boot_warned=true;
        }
        bsp_sd_unlock();
        return NULL;
    }

    fseek(fp,0,SEEK_END);
    long size=ftell(fp);
    fseek(fp,0,SEEK_SET);

    if(size<=0 || size>UI_FONT_MAX_SIZE){
        ESP_LOGW(TAG,"invalid TTF size: %ld",size);
        fclose(fp);
        bsp_sd_unlock();
        return NULL;
    }
    file_size=(size_t)size;

    data=heap_caps_malloc(file_size,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(data==NULL){
        ESP_LOGE(TAG,"no PSRAM for TTF (%u bytes)",(unsigned)file_size);
        fclose(fp);
        bsp_sd_unlock();
        return NULL;
    }

    while(total<file_size){
        size_t chunk=UI_BOOT_CHUNK_SIZE;
        if(chunk>file_size-total){
            chunk=file_size-total;
        }
        size_t rd=fread(data+total,1,chunk,fp);
        if(rd==0){
            break;
        }
        total+=rd;
        int pct=(int)((uint64_t)total*90/file_size);
        if(pct!=last_pct){
            last_pct=pct;
            if(bsp_lvgl_lock()){
                ui_boot_set_progress(pct,"Loading font...");
                bsp_lvgl_unlock();
            }
        }
    }

    fclose(fp);
    bsp_sd_unlock();

    if(total!=file_size){
        ESP_LOGW(TAG,"TTF read incomplete: %u/%u",
                 (unsigned)total,(unsigned)file_size);
        heap_caps_free(data);
        return NULL;
    }

    *out_size=file_size;
    return data;
}

static void ui_boot_task(void *arg){
    (void)arg;

    TickType_t start=xTaskGetTickCount();

    while(!s_ttf_data){
        if(bsp_sd_is_mounted()){
            s_ttf_data=ui_read_ttf(&s_ttf_size);
            if(s_ttf_data){
                break;
            }
        }

        if((xTaskGetTickCount()-start)>pdMS_TO_TICKS(UI_BOOT_TIMEOUT_MS)){
            ESP_LOGW(TAG,"font load timeout, using fallback");
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(UI_BOOT_RETRY_MS));
    }

    if(s_ttf_data){
        if(bsp_lvgl_lock()){
            ui_boot_set_progress(95,"Creating font...");
            bool ok=ui_home_prepare(s_ttf_data,s_ttf_size);
            ui_boot_set_progress(100,ok?"Ready":"Font fallback");
            bsp_lvgl_unlock();
        }
        vTaskDelay(pdMS_TO_TICKS(300));
    }else{
        if(bsp_lvgl_lock()){
            ui_boot_set_progress(100,"Font timeout, fallback");
            bsp_lvgl_unlock();
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    if(bsp_lvgl_lock()){
        ui_home_show();
        ui_boot_destroy();
        bsp_lvgl_unlock();
    }

    ota_service_mark_boot_valid();

    vTaskDelete(NULL);
}

#if UI_MEM_LOG_ENABLE
static void ui_mem_log_cb(lv_timer_t *timer){
    (void)timer;

    multi_heap_info_t psram;
    heap_caps_get_info(&psram,MALLOC_CAP_SPIRAM);

    multi_heap_info_t internal;
    heap_caps_get_info(&internal,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);

    ESP_LOGI(TAG,"MEM psram free=%u used=%u largest=%u min=%u | int free=%u largest=%u min=%u",
             (unsigned)psram.total_free_bytes,
             (unsigned)psram.total_allocated_bytes,
             (unsigned)psram.largest_free_block,
             (unsigned)psram.minimum_free_bytes,
             (unsigned)internal.total_free_bytes,
             (unsigned)internal.largest_free_block,
             (unsigned)internal.minimum_free_bytes);
}
#endif

const uint8_t *ui_get_ttf_data(size_t *out_size){
    if(out_size){
        *out_size=s_ttf_size;
    }
    return s_ttf_data;
}

lv_obj_t *ui_get_main_screen(void){
    return ui_home_screen();
}

void ui_start(void){
    setenv("TZ","CST-8",1);
    tzset();

    ui_boot_show();

#if UI_MEM_LOG_ENABLE
    lv_timer_create(ui_mem_log_cb,UI_MEM_LOG_INTERVAL_MS,NULL);
#endif

    BaseType_t ret=xTaskCreate(ui_boot_task,"ui_boot",
                               UI_BOOT_TASK_STACK,NULL,
                               UI_BOOT_TASK_PRIO,NULL);
    if(ret!=pdPASS){
        ESP_LOGE(TAG,"create boot task failed");
        ui_home_show();
        ui_boot_destroy();
    }
}
