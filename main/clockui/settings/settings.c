#include "settings.h"

#include <string.h>

#include "audio/bsp_audio.h"
#include "lcd/bsp_lcd.h"
#include "esp_log.h"
#include "nvs.h"

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG="SETTINGS";

#define SETTINGS_NAMESPACE "settings"
#define SETTINGS_VERSION 1
#define SETTINGS_LISTENER_MAX 8
#define SETTINGS_TASK_STACK (8*1024)
#define SETTINGS_TASK_PRIO 3
#define SETTINGS_TASK_CORE 0
#define SETTINGS_FLUSH_TIMEOUT_MS 1000

typedef struct{
    const char *nvs_key;
    settings_type_t type;
    uint16_t def;
    uint16_t min;
    uint16_t max;
    const char *unit;
    void (*apply)(uint16_t value);
} settings_def_t;

typedef struct{
    settings_change_cb_t cb;
    void *user_data;
} settings_listener_t;

static void apply_brightness(uint16_t value){
    bsp_lcd_set_backlight((uint8_t)value);
}

static void apply_volume(uint16_t value){
    bsp_audio_set_volume((uint8_t)value);
}

static void apply_mute(uint16_t value){
    if(value){
        bsp_audio_mute();
    }else{
        bsp_audio_unmute();
    }
}

static const settings_def_t g_defs[SET_KEY_COUNT]={
    [SET_KEY_BRIGHTNESS]={"bright",SET_TYPE_U8,100,5,100,"%",apply_brightness},
    [SET_KEY_VOLUME]={"vol",SET_TYPE_U8,40,0,100,"%",apply_volume},
    [SET_KEY_MUTE]={"mute",SET_TYPE_BOOL,0,0,1,NULL,apply_mute},
    [SET_KEY_WIFI_AUTO]={"wifi_auto",SET_TYPE_BOOL,1,0,1,NULL,NULL},
};

static uint16_t g_values[SET_KEY_COUNT];
static bool g_dirty[SET_KEY_COUNT];
static bool g_pending_apply[SET_KEY_COUNT];
static bool g_pending_save;
static esp_err_t g_last_error=ESP_OK;

static SemaphoreHandle_t g_lock;
static QueueHandle_t g_work_queue;
static SemaphoreHandle_t g_idle_sem;
static TaskHandle_t g_task;

static settings_listener_t g_listeners[SETTINGS_LISTENER_MAX];
static size_t g_listener_count;

static bool g_async;
static bool g_inited;
static bool g_busy;

static bool settings_lock(void){
    return (g_lock!=NULL) &&
           (xSemaphoreTake(g_lock,portMAX_DELAY)==pdTRUE);
}

static void settings_unlock(void){
    if(g_lock!=NULL){
        xSemaphoreGive(g_lock);
    }
}

static void settings_wake(void){
    if(g_work_queue==NULL){
        return;
    }

    uint8_t token=1;
    (void)xQueueOverwrite(g_work_queue,&token);
}

static esp_err_t settings_save_dirty(void){
    bool dirty[SET_KEY_COUNT];
    uint16_t values[SET_KEY_COUNT];

    if(!settings_lock()){
        return ESP_ERR_INVALID_STATE;
    }
    memcpy(dirty,g_dirty,sizeof(dirty));
    memcpy(values,g_values,sizeof(values));
    settings_unlock();

    size_t count=0;
    for(size_t i=0;i<SET_KEY_COUNT;i++){
        if(dirty[i]){
            count++;
        }
    }

    esp_err_t err=ESP_OK;
    if(count>0){
        nvs_handle_t handle;
        err=nvs_open(SETTINGS_NAMESPACE,NVS_READWRITE,&handle);
        if(err==ESP_OK){
            err=nvs_set_u8(handle,"ver",SETTINGS_VERSION);
            for(size_t i=0;err==ESP_OK && i<SET_KEY_COUNT;i++){
                if(dirty[i]){
                    err=nvs_set_u16(handle,g_defs[i].nvs_key,values[i]);
                }
            }
            if(err==ESP_OK){
                err=nvs_commit(handle);
            }
            nvs_close(handle);
        }else{
            ESP_LOGW(TAG,"nvs open failed: %s",esp_err_to_name(err));
        }

        if(err==ESP_OK){
            if(settings_lock()){
                for(size_t i=0;i<SET_KEY_COUNT;i++){
                    if(dirty[i] && g_dirty[i] && g_values[i]==values[i]){
                        g_dirty[i]=false;
                    }
                }
                settings_unlock();
            }
        }else{
            ESP_LOGW(TAG,"save failed: %s",esp_err_to_name(err));
        }
    }

    if(settings_lock()){
        g_last_error=err;
        settings_unlock();
    }
    return err;
}

static void settings_task(void *arg){
    (void)arg;
    uint8_t token;

    for(;;){
        if(xQueueReceive(g_work_queue,&token,portMAX_DELAY)!=pdTRUE){
            continue;
        }

        if(settings_lock()){
            g_busy=true;
            settings_unlock();
        }

        for(;;){
            bool apply[SET_KEY_COUNT];
            uint16_t values[SET_KEY_COUNT];
            bool save=false;

            if(!settings_lock()){
                break;
            }
            memcpy(apply,g_pending_apply,sizeof(apply));
            memset(g_pending_apply,0,sizeof(g_pending_apply));
            save=g_pending_save;
            g_pending_save=false;
            memcpy(values,g_values,sizeof(values));
            settings_unlock();

            for(size_t i=0;i<SET_KEY_COUNT;i++){
                if(apply[i] && g_defs[i].apply!=NULL){
                    g_defs[i].apply(values[i]);
                }
            }

            if(save){
                (void)settings_save_dirty();
            }

            if(!settings_lock()){
                break;
            }
            bool more=false;
            for(size_t i=0;i<SET_KEY_COUNT;i++){
                if(g_pending_apply[i]){
                    more=true;
                    break;
                }
            }
            if(g_pending_save){
                more=true;
            }
            if(!more){
                g_busy=false;
            }
            settings_unlock();

            if(!more){
                break;
            }
        }

        xSemaphoreGive(g_idle_sem);
    }
}

esp_err_t settings_init(void){
    if(g_inited){
        return ESP_OK;
    }

    for(size_t i=0;i<SET_KEY_COUNT;i++){
        g_values[i]=g_defs[i].def;
        g_dirty[i]=false;
        g_pending_apply[i]=false;
    }
    g_pending_save=false;
    g_last_error=ESP_OK;
    g_listener_count=0;
    g_async=false;
    g_busy=false;

    g_lock=xSemaphoreCreateMutex();
    if(g_lock==NULL){
        return ESP_ERR_NO_MEM;
    }

    g_work_queue=xQueueCreate(1,sizeof(uint8_t));
    g_idle_sem=xSemaphoreCreateBinary();
    if(g_work_queue!=NULL && g_idle_sem!=NULL){
        g_async=true;
    }else{
        if(g_work_queue!=NULL){
            vQueueDelete(g_work_queue);
            g_work_queue=NULL;
        }
        if(g_idle_sem!=NULL){
            vSemaphoreDelete(g_idle_sem);
            g_idle_sem=NULL;
        }
        ESP_LOGW(TAG,"async settings disabled");
    }

    if(!settings_lock()){
        return ESP_ERR_INVALID_STATE;
    }

    nvs_handle_t handle;
    esp_err_t err=nvs_open(SETTINGS_NAMESPACE,NVS_READWRITE,&handle);

    if(err==ESP_OK){
        uint8_t version=0;
        bool fresh=(nvs_get_u8(handle,"ver",&version)!=ESP_OK) ||
                   version!=SETTINGS_VERSION;

        if(fresh){
            for(size_t i=0;i<SET_KEY_COUNT;i++){
                g_dirty[i]=true;
            }
        }else{
            for(size_t i=0;i<SET_KEY_COUNT;i++){
                uint16_t value=0;
                if(nvs_get_u16(handle,g_defs[i].nvs_key,&value)==ESP_OK){
                    if(value<g_defs[i].min){
                        value=g_defs[i].min;
                    }
                    if(value>g_defs[i].max){
                        value=g_defs[i].max;
                    }
                    g_values[i]=value;
                }else{
                    g_dirty[i]=true;
                }
            }
        }
        nvs_close(handle);
    }else{
        ESP_LOGW(TAG,"nvs open failed: %s",esp_err_to_name(err));
        g_last_error=err;
        for(size_t i=0;i<SET_KEY_COUNT;i++){
            g_dirty[i]=true;
        }
    }

    settings_unlock();

    esp_err_t save_err=ESP_OK;
    if(err==ESP_OK){
        save_err=settings_save_dirty();
    }

    if(g_async){
        BaseType_t ret=xTaskCreatePinnedToCore(settings_task,"settings",
                                               SETTINGS_TASK_STACK,NULL,
                                               SETTINGS_TASK_PRIO,&g_task,
                                               SETTINGS_TASK_CORE);
        if(ret!=pdPASS){
            g_async=false;
            if(g_work_queue!=NULL){
                vQueueDelete(g_work_queue);
                g_work_queue=NULL;
            }
            if(g_idle_sem!=NULL){
                vSemaphoreDelete(g_idle_sem);
                g_idle_sem=NULL;
            }
            ESP_LOGW(TAG,"settings task create failed, sync mode");
        }
    }

    g_inited=true;

    ESP_LOGI(TAG,"brightness=%u volume=%u mute=%u",
             (unsigned)settings_get(SET_KEY_BRIGHTNESS),
             (unsigned)settings_get(SET_KEY_VOLUME),
             (unsigned)settings_get(SET_KEY_MUTE));

    return (err!=ESP_OK) ? err : save_err;
}

void settings_apply_all(void){
    uint16_t values[SET_KEY_COUNT];

    if(settings_lock()){
        memcpy(values,g_values,sizeof(values));
        settings_unlock();
    }else{
        memcpy(values,g_values,sizeof(values));
    }

    for(size_t i=0;i<SET_KEY_COUNT;i++){
        if(g_defs[i].apply!=NULL){
            g_defs[i].apply(values[i]);
        }
    }
}

uint16_t settings_get(settings_key_t key){
    if((int)key<0 || (int)key>=SET_KEY_COUNT){
        return 0;
    }

    uint16_t value;
    if(settings_lock()){
        value=g_values[key];
        settings_unlock();
    }else{
        value=g_values[key];
    }
    return value;
}

esp_err_t settings_set(settings_key_t key,uint16_t value,bool save){
    if((int)key<0 || (int)key>=SET_KEY_COUNT){
        return ESP_ERR_INVALID_ARG;
    }
    if(!g_inited){
        return ESP_ERR_INVALID_STATE;
    }

    if(value<g_defs[key].min){
        value=g_defs[key].min;
    }
    if(value>g_defs[key].max){
        value=g_defs[key].max;
    }

    if(!settings_lock()){
        return ESP_ERR_INVALID_STATE;
    }

    bool changed=(g_values[key]!=value);
    bool async=g_async;
    g_values[key]=value;
    if(changed){
        g_dirty[key]=true;
    }
    if(async){
        if(changed){
            g_pending_apply[key]=true;
        }
        if(save){
            g_pending_save=true;
        }
    }

    settings_listener_t listeners[SETTINGS_LISTENER_MAX];
    size_t listener_count=0;
    if(changed){
        listener_count=g_listener_count;
        memcpy(listeners,g_listeners,listener_count*sizeof(listeners[0]));
    }
    settings_unlock();

    esp_err_t err=ESP_OK;
    if(!async){
        if(changed && g_defs[key].apply!=NULL){
            g_defs[key].apply(value);
        }
        if(save){
            err=settings_save_dirty();
        }
    }else if(changed || save){
        settings_wake();
    }

    for(size_t i=0;i<listener_count;i++){
        if(listeners[i].cb!=NULL){
            listeners[i].cb(key,value,listeners[i].user_data);
        }
    }

    return err;
}

bool settings_get_meta(settings_key_t key,settings_meta_t *out){
    if(out==NULL || (int)key<0 || (int)key>=SET_KEY_COUNT){
        return false;
    }

    out->type=g_defs[key].type;
    out->def=g_defs[key].def;
    out->min=g_defs[key].min;
    out->max=g_defs[key].max;
    out->unit=g_defs[key].unit;
    return true;
}

uint8_t settings_get_brightness(void){
    return (uint8_t)settings_get(SET_KEY_BRIGHTNESS);
}

esp_err_t settings_set_brightness(uint8_t percent,bool save){
    return settings_set(SET_KEY_BRIGHTNESS,percent,save);
}

uint8_t settings_get_volume(void){
    return (uint8_t)settings_get(SET_KEY_VOLUME);
}

esp_err_t settings_set_volume(uint8_t percent,bool save){
    return settings_set(SET_KEY_VOLUME,percent,save);
}

bool settings_get_mute(void){
    return settings_get(SET_KEY_MUTE)!=0;
}

esp_err_t settings_set_mute(bool mute,bool save){
    return settings_set(SET_KEY_MUTE,mute ? 1 : 0,save);
}

bool settings_get_wifi_auto(void){
    return settings_get(SET_KEY_WIFI_AUTO)!=0;
}

esp_err_t settings_set_wifi_auto(bool auto_connect,bool save){
    return settings_set(SET_KEY_WIFI_AUTO,auto_connect ? 1 : 0,save);
}

esp_err_t settings_save(void){
    return settings_flush(SETTINGS_FLUSH_TIMEOUT_MS);
}

esp_err_t settings_flush(uint32_t timeout_ms){
    if(!g_inited){
        return ESP_ERR_INVALID_STATE;
    }
    if(!g_async){
        return settings_save_dirty();
    }

    if(!settings_lock()){
        return ESP_ERR_INVALID_STATE;
    }
    g_pending_save=true;
    settings_unlock();

    settings_wake();

    TickType_t start=xTaskGetTickCount();
    TickType_t timeout=pdMS_TO_TICKS(timeout_ms);

    for(;;){
        bool idle=true;
        esp_err_t err=ESP_OK;

        if(!settings_lock()){
            return ESP_ERR_INVALID_STATE;
        }
        if(g_busy){
            idle=false;
        }
        for(size_t i=0;i<SET_KEY_COUNT;i++){
            if(g_pending_apply[i]){
                idle=false;
                break;
            }
        }
        if(g_pending_save){
            idle=false;
        }
        err=g_last_error;
        settings_unlock();

        if(idle){
            return err;
        }

        TickType_t elapsed=xTaskGetTickCount()-start;
        if(elapsed>=timeout){
            return ESP_ERR_TIMEOUT;
        }

        TickType_t remaining=timeout-elapsed;
        TickType_t wait=pdMS_TO_TICKS(10);
        if(wait>remaining){
            wait=remaining;
        }
        (void)xSemaphoreTake(g_idle_sem,wait);
    }
}

esp_err_t settings_add_listener(settings_change_cb_t cb,void *user_data){
    if(cb==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    if(!settings_lock()){
        return ESP_ERR_INVALID_STATE;
    }

    for(size_t i=0;i<g_listener_count;i++){
        if(g_listeners[i].cb==cb && g_listeners[i].user_data==user_data){
            settings_unlock();
            return ESP_OK;
        }
    }

    if(g_listener_count>=SETTINGS_LISTENER_MAX){
        settings_unlock();
        return ESP_ERR_NO_MEM;
    }

    g_listeners[g_listener_count].cb=cb;
    g_listeners[g_listener_count].user_data=user_data;
    g_listener_count++;
    settings_unlock();
    return ESP_OK;
}

void settings_remove_listener(settings_change_cb_t cb,void *user_data){
    if(cb==NULL || !settings_lock()){
        return;
    }

    for(size_t i=0;i<g_listener_count;i++){
        if(g_listeners[i].cb==cb && g_listeners[i].user_data==user_data){
            for(size_t j=i+1;j<g_listener_count;j++){
                g_listeners[j-1]=g_listeners[j];
            }
            g_listener_count--;
            break;
        }
    }
    settings_unlock();
}
