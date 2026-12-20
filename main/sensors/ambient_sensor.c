#include "ambient_sensor.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "esp_log.h"
#include "dht30.h"
#include "i2c/bsp_i2c.h"

static const char *TAG="AMBIENT_SENSOR";

#define AMBIENT_SENSOR_PERIOD_MS 2000
#define AMBIENT_SENSOR_TASK_STACK 4096
#define AMBIENT_SENSOR_TASK_PRIO 2

static i2c_master_dev_handle_t g_dht30_dev;
static SemaphoreHandle_t g_lock;
static ambient_sensor_data_t g_data;
static bool g_inited;

static void ambient_sensor_task(void *arg){
    (void)arg;

    bool was_valid=false;
    for(;;){
        dht30_data_t raw={0};
        esp_err_t err=dht30_read(g_dht30_dev,&raw);

        ambient_sensor_data_t snap={0};
        if(err==ESP_OK &&
           raw.humidity_rh>=0.0f && raw.humidity_rh<=100.0f &&
           raw.temperature_c>=-40.0f && raw.temperature_c<=125.0f){
            snap.valid=true;
            snap.temperature_c=raw.temperature_c;
            snap.humidity_rh=raw.humidity_rh;
            snap.status=raw.status;
            snap.last_err=ESP_OK;
            if(!was_valid){
                ESP_LOGI(TAG,"温湿度读取正常");
            }
            was_valid=true;
        }else{
            snap.valid=false;
            snap.last_err=(err==ESP_OK) ? ESP_FAIL : err;
            if(was_valid){
                ESP_LOGW(TAG,"DHT30读取失败: %s",esp_err_to_name(snap.last_err));
            }
            was_valid=false;
        }

        if(g_lock!=NULL && xSemaphoreTake(g_lock,portMAX_DELAY)==pdTRUE){
            g_data=snap;
            xSemaphoreGive(g_lock);
        }

        vTaskDelay(pdMS_TO_TICKS(AMBIENT_SENSOR_PERIOD_MS));
    }
}

esp_err_t ambient_sensor_init(void){
    if(g_inited){
        return ESP_OK;
    }

    i2c_master_bus_handle_t bus=bsp_i2c_bus();
    if(bus==NULL){
        ESP_LOGE(TAG,"I2C0总线未初始化");
        return ESP_ERR_INVALID_STATE;
    }

    g_lock=xSemaphoreCreateMutex();
    if(g_lock==NULL){
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err=dht30_init(bus,&g_dht30_dev);
    if(err!=ESP_OK){
        ESP_LOGE(TAG,"DHT30初始化失败: %s",esp_err_to_name(err));
        vSemaphoreDelete(g_lock);
        g_lock=NULL;
        return err;
    }

    BaseType_t ret=xTaskCreate(ambient_sensor_task,"ambient_sensor",
                               AMBIENT_SENSOR_TASK_STACK,NULL,
                               AMBIENT_SENSOR_TASK_PRIO,NULL);
    if(ret!=pdPASS){
        ESP_LOGE(TAG,"创建采集任务失败");
        vSemaphoreDelete(g_lock);
        g_lock=NULL;
        return ESP_ERR_NO_MEM;
    }

    memset(&g_data,0,sizeof(g_data));
    g_inited=true;
    ESP_LOGI(TAG,"DHT30初始化完成");
    return ESP_OK;
}

bool ambient_sensor_get(ambient_sensor_data_t *out){
    if(out==NULL){
        return false;
    }

    if(g_lock==NULL){
        memset(out,0,sizeof(*out));
        out->valid=false;
        out->last_err=ESP_ERR_INVALID_STATE;
        return false;
    }

    if(xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        memset(out,0,sizeof(*out));
        out->valid=false;
        out->last_err=ESP_ERR_TIMEOUT;
        return false;
    }

    *out=g_data;
    xSemaphoreGive(g_lock);
    return out->valid;
}
