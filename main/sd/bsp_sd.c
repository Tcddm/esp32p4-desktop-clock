#include "bsp_sd.h"
#include "driver/sdmmc_host.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdio.h>

static const char *TAG="BSP_SD";

#define SD_CLK_PIN 31
#define SD_CMD_PIN 32
#define SD_D0_PIN 30
#define SD_D1_PIN 29
#define SD_D2_PIN 34
#define SD_D3_PIN 33

#define BSP_SD_MAX_FREQ_KHZ 50000
#define BSP_SD_MAX_FILES 5
#define BSP_SD_ALLOC_UNIT_SIZE (16 * 1024)
#define BSP_SD_MOUNT_RETRY_MS 1000
#define BSP_SD_POLL_MS 1000
#define BSP_SD_TASK_STACK 6144
#define BSP_SD_TASK_PRIO 5

static SemaphoreHandle_t g_sd_lock=NULL;
static sdmmc_card_t *g_card=NULL;
static TaskHandle_t g_sd_task=NULL;
static volatile bool g_sd_task_run=false;

static sdmmc_host_t g_probe_host;
static bool g_probe_host_inited=false;
static sdmmc_card_t g_probe_card;

static const char *g_quiet_tags[]={
    "vfs_fat_sdmmc",
    "sdmmc_common",
    "sdmmc_init",
    "sdmmc_cmd",
    "sdmmc_io",
    "sdmmc_sd",
    "sdmmc_mmc",
    "sdmmc_periph",
    "sdmmc_req",
    "SD_HOST",
};
static esp_log_level_t g_quiet_saved[sizeof(g_quiet_tags)/sizeof(g_quiet_tags[0])];
static bool g_quiet_active=false;

static void sd_log_quiet(bool quiet){
    size_t count=sizeof(g_quiet_tags)/sizeof(g_quiet_tags[0]);
    if(quiet && !g_quiet_active){
        for(size_t i=0;i<count;i++){
            g_quiet_saved[i]=esp_log_level_get(g_quiet_tags[i]);
            esp_log_level_set(g_quiet_tags[i],ESP_LOG_NONE);
        }
        g_quiet_active=true;
    }else if(!quiet && g_quiet_active){
        for(size_t i=0;i<count;i++){
            esp_log_level_set(g_quiet_tags[i],g_quiet_saved[i]);
        }
        g_quiet_active=false;
    }
}

static void sd_fill_host(sdmmc_host_t *host){
    sdmmc_host_t def=SDMMC_HOST_DEFAULT();
    *host=def;
    host->slot=SDMMC_HOST_SLOT_1;
    host->max_freq_khz=BSP_SD_MAX_FREQ_KHZ;
}

static void sd_fill_slot(sdmmc_slot_config_t *slot){
    sdmmc_slot_config_t def=SDMMC_SLOT_CONFIG_DEFAULT();
    *slot=def;
    slot->width=4;
    slot->clk=SD_CLK_PIN;
    slot->cmd=SD_CMD_PIN;
    slot->d0=SD_D0_PIN;
    slot->d1=SD_D1_PIN;
    slot->d2=SD_D2_PIN;
    slot->d3=SD_D3_PIN;
    slot->d4=GPIO_NUM_NC;
    slot->d5=GPIO_NUM_NC;
    slot->d6=GPIO_NUM_NC;
    slot->d7=GPIO_NUM_NC;
}

static void sd_host_stop(void){
    if(!g_probe_host_inited){
        return;
    }
    if(g_probe_host.flags & SDMMC_HOST_FLAG_DEINIT_ARG){
        g_probe_host.deinit_p(g_probe_host.slot);
    }else{
        g_probe_host.deinit();
    }
    g_probe_host_inited=false;
}

static esp_err_t sd_host_start(void){
    if(g_probe_host_inited){
        return ESP_OK;
    }

    sd_fill_host(&g_probe_host);
    esp_err_t ret=g_probe_host.init();
    if(ret!=ESP_OK){
        ESP_LOGD(TAG,"主机初始化失败: %s",esp_err_to_name(ret));
        return ret;
    }

    sdmmc_slot_config_t slot_config;
    sd_fill_slot(&slot_config);
    ret=sdmmc_host_init_slot(g_probe_host.slot,&slot_config);
    if(ret!=ESP_OK){
        ESP_LOGD(TAG,"槽位初始化失败: %s",esp_err_to_name(ret));
        if(g_probe_host.flags & SDMMC_HOST_FLAG_DEINIT_ARG){
            g_probe_host.deinit_p(g_probe_host.slot);
        }else{
            g_probe_host.deinit();
        }
        return ret;
    }

    g_probe_host_inited=true;
    return ESP_OK;
}

static esp_err_t sd_mount_locked(void){
    if(g_card!=NULL){
        return ESP_OK;
    }

    esp_err_t ret=sd_host_start();
    if(ret!=ESP_OK){
        return ret;
    }

    ret=sdmmc_card_init(&g_probe_host,&g_probe_card);
    if(ret!=ESP_OK){
        return ret;
    }

    sd_host_stop();

    sdmmc_host_t host;
    sd_fill_host(&host);
    sdmmc_slot_config_t slot_config;
    sd_fill_slot(&slot_config);

    esp_vfs_fat_mount_config_t mount_config={
        .format_if_mount_failed=false,
        .max_files=BSP_SD_MAX_FILES,
        .allocation_unit_size=BSP_SD_ALLOC_UNIT_SIZE,
    };

    sdmmc_card_t *card=NULL;
    ret=esp_vfs_fat_sdmmc_mount(BSP_SD_MOUNT_POINT,&host,&slot_config,&mount_config,&card);
    if(ret==ESP_OK){
        g_card=card;
        sdmmc_card_print_info(stdout,card);
    }else{
        ESP_LOGD(TAG,"挂载失败: %s",esp_err_to_name(ret));
    }
    return ret;
}

esp_err_t bsp_sd_mount(void){
    if(g_sd_lock==NULL){
        return ESP_ERR_INVALID_STATE;
    }
    if(xSemaphoreTake(g_sd_lock,portMAX_DELAY)!=pdTRUE){
        return ESP_FAIL;
    }
    esp_err_t ret=sd_mount_locked();
    xSemaphoreGive(g_sd_lock);
    return ret;
}

esp_err_t bsp_sd_unmount(void){
    if(g_sd_lock==NULL){
        return ESP_ERR_INVALID_STATE;
    }
    if(xSemaphoreTake(g_sd_lock,portMAX_DELAY)!=pdTRUE){
        return ESP_FAIL;
    }
    esp_err_t ret=ESP_OK;
    if(g_card!=NULL){
        ret=esp_vfs_fat_sdcard_unmount(BSP_SD_MOUNT_POINT,g_card);
        g_card=NULL;
    }
    xSemaphoreGive(g_sd_lock);
    return ret;
}

bool bsp_sd_is_mounted(void){
    if(g_sd_lock==NULL){
        return false;
    }
    if(xSemaphoreTake(g_sd_lock,portMAX_DELAY)!=pdTRUE){
        return false;
    }
    bool mounted=(g_card!=NULL);
    xSemaphoreGive(g_sd_lock);
    return mounted;
}

sdmmc_card_t *bsp_sd_get_card(void){
    return g_card;
}

bool bsp_sd_lock(uint32_t timeout_ms){
    if(g_sd_lock==NULL){
        return false;
    }
    return xSemaphoreTake(g_sd_lock,pdMS_TO_TICKS(timeout_ms))==pdTRUE;
}

void bsp_sd_unlock(void){
    if(g_sd_lock!=NULL){
        xSemaphoreGive(g_sd_lock);
    }
}

static void bsp_sd_task(void *arg){
    (void)arg;

    sd_log_quiet(true);
    int fail_count=0;

    while(g_sd_task_run){
        if(!bsp_sd_is_mounted()){
            sd_log_quiet(true);
            esp_err_t ret=bsp_sd_mount();
            if(ret==ESP_OK){
                sd_log_quiet(false);
                fail_count=0;
                ESP_LOGI(TAG,"SD卡已挂载到 %s",BSP_SD_MOUNT_POINT);
                vTaskDelay(pdMS_TO_TICKS(BSP_SD_POLL_MS));
                continue;
            }
            vTaskDelay(pdMS_TO_TICKS(BSP_SD_MOUNT_RETRY_MS));
            continue;
        }

        vTaskDelay(pdMS_TO_TICKS(BSP_SD_POLL_MS));

        bool status_ok=false;
        if(xSemaphoreTake(g_sd_lock,portMAX_DELAY)==pdTRUE){
            if(g_card!=NULL){
                status_ok=(sdmmc_get_status(g_card)==ESP_OK);
            }else{
                status_ok=true;
            }
            xSemaphoreGive(g_sd_lock);
        }else{
            status_ok=true;
        }

        if(status_ok){
            fail_count=0;
            continue;
        }

        fail_count++;
        if(fail_count>=3){
            ESP_LOGW(TAG,"SD卡已拔出");
            bsp_sd_unmount();
            fail_count=0;
            sd_log_quiet(true);
        }
    }

    bsp_sd_unmount();
    sd_host_stop();
    sd_log_quiet(false);
    g_sd_task=NULL;
    vTaskDelete(NULL);
}

esp_err_t bsp_sd_init(void){
    if(g_sd_task!=NULL){
        return ESP_OK;
    }

    if(g_sd_lock==NULL){
        g_sd_lock=xSemaphoreCreateMutex();
        if(g_sd_lock==NULL){
            ESP_LOGE(TAG,"创建互斥锁失败");
            return ESP_ERR_NO_MEM;
        }
    }

    g_sd_task_run=true;
    BaseType_t ret=xTaskCreate(bsp_sd_task,"bsp_sd",
                               BSP_SD_TASK_STACK,NULL,
                               BSP_SD_TASK_PRIO,&g_sd_task);
    if(ret!=pdPASS){
        g_sd_task_run=false;
        g_sd_task=NULL;
        ESP_LOGE(TAG,"创建SD任务失败");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG,"SD自动挂载已启动");
    return ESP_OK;
}
