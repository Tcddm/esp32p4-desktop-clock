#include "ota_service.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "app_version.h"
#include "clockui/music/player/music_player.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "psa/crypto.h"
#include "sdkconfig.h"
#include "update/ota_source_http.h"
#include "update/ota_source_sd.h"
#include "update/update_manifest.h"

static const char *TAG="OTA_SERVICE";

#define OTA_TASK_STACK (8*1024)
#define OTA_TASK_PRIO 4
#define OTA_CHUNK_SIZE 2048
#define OTA_HEX_LEN 64

typedef struct{
    const ota_source_t *source;
    bool force;
} ota_task_arg_t;

static SemaphoreHandle_t g_lock;
static ota_status_t g_status;
static bool g_running;
static volatile bool g_cancel;
static bool g_inited;

static void ota_status_set(ota_state_t state,int progress,
                           const char *message,esp_err_t err){
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return;
    }
    g_status.state=state;
    g_status.progress=progress;
    g_status.last_err=err;
    if(message!=NULL){
        snprintf(g_status.message,sizeof(g_status.message),"%s",message);
    }else{
        g_status.message[0]='\0';
    }
    xSemaphoreGive(g_lock);
}

static const char *ota_source_error_text(const ota_source_t *source,
                                         esp_err_t err){
    if(source!=NULL && source->error_text!=NULL){
        const char *text=source->error_text(err);
        if(text!=NULL && text[0]!='\0'){
            return text;
        }
    }
    return esp_err_to_name(err);
}

static void ota_task(void *arg){
    const ota_source_t *source=NULL;
    bool force=false;

    if(arg!=NULL){
        ota_task_arg_t *task_arg=(ota_task_arg_t *)arg;
        source=task_arg->source;
        force=task_arg->force;
        free(task_arg);
    }

    if(source==NULL || source->load_manifest==NULL ||
       source->open==NULL || source->read==NULL || source->close==NULL){
        ota_status_set(OTA_STATE_ERROR,0,"升级来源无效",ESP_ERR_INVALID_ARG);
        goto finish;
    }

    esp_ota_handle_t handle=0;
    bool handle_active=false;
    psa_hash_operation_t hash=psa_hash_operation_init();
    bool hash_active=false;
    update_manifest_t manifest;
    memset(&manifest,0,sizeof(manifest));
    const esp_partition_t *update=NULL;
    size_t image_size=0;
    bool size_known=false;
    bool source_opened=false;
    esp_err_t err=ESP_OK;
    char message[128]="";

    err=source->load_manifest(&manifest);
    if(err!=ESP_OK){
        snprintf(message,sizeof(message),"%s",ota_source_error_text(source,err));
        goto done;
    }

    app_version_info_t current;
    err=app_version_get(&current);
    if(err!=ESP_OK){
        err=ESP_FAIL;
        snprintf(message,sizeof(message),"读取当前版本失败");
        goto done;
    }

    int cmp=app_semver_compare(&manifest.firmware_ver,&current.firmware_ver);
    if(cmp<0 || (cmp==0 && !force)){
        err=ESP_ERR_INVALID_STATE;
        snprintf(message,sizeof(message),"%s",
                 cmp==0 ? "版本相同，请使用强制重刷"
                        : "目标固件版本较低，已拒绝");
        goto done;
    }

    ota_status_set(OTA_STATE_CHECKING,0,"正在打开升级文件",ESP_OK);
    err=source->open(&manifest,&image_size,&size_known);
    if(err!=ESP_OK){
        snprintf(message,sizeof(message),"%s",ota_source_error_text(source,err));
        goto done;
    }
    source_opened=true;

    update=esp_ota_get_next_update_partition(NULL);
    if(update==NULL){
        err=ESP_ERR_NOT_FOUND;
        snprintf(message,sizeof(message),"没有可用的OTA分区");
        goto done;
    }
    if(size_known && (image_size==0 || image_size>update->size)){
        err=ESP_ERR_INVALID_SIZE;
        snprintf(message,sizeof(message),"升级文件大小无效");
        goto done;
    }

    size_t ota_image_size=size_known ? image_size : OTA_WITH_SEQUENTIAL_WRITES;
    err=esp_ota_begin(update,ota_image_size,&handle);
    if(err!=ESP_OK){
        snprintf(message,sizeof(message),"启动OTA失败: %s",esp_err_to_name(err));
        goto done;
    }
    handle_active=true;

    psa_status_t psa=psa_crypto_init();
    if(psa!=PSA_SUCCESS){
        err=ESP_FAIL;
        snprintf(message,sizeof(message),"加密初始化失败");
        goto done;
    }
    psa=psa_hash_setup(&hash,PSA_ALG_SHA_256);
    if(psa!=PSA_SUCCESS){
        err=ESP_FAIL;
        snprintf(message,sizeof(message),"哈希初始化失败");
        goto done;
    }
    hash_active=true;

    ota_status_set(OTA_STATE_WRITING,0,"正在写入固件",ESP_OK);

    uint8_t buf[OTA_CHUNK_SIZE];
    size_t total=0;
    int last_progress=0;
    while(1){
        if(g_cancel){
            err=ESP_ERR_INVALID_STATE;
            snprintf(message,sizeof(message),"升级已取消");
            goto done;
        }

        size_t want=sizeof(buf);
        if(size_known){
            if(total>=image_size){
                break;
            }
            size_t remain=image_size-total;
            if(want>remain){
                want=remain;
            }
        }

        size_t n=0;
        err=source->read(buf,want,&n);
        if(err!=ESP_OK){
            snprintf(message,sizeof(message),"%s",ota_source_error_text(source,err));
            goto done;
        }
        if(n==0){
            if(size_known && total<image_size){
                err=ESP_ERR_INVALID_SIZE;
                snprintf(message,sizeof(message),"升级文件不完整");
                goto done;
            }
            break;
        }
        if(size_known && total+n>image_size){
            err=ESP_ERR_INVALID_SIZE;
            snprintf(message,sizeof(message),"升级文件大小无效");
            goto done;
        }
        if(total+n>update->size){
            err=ESP_ERR_INVALID_SIZE;
            snprintf(message,sizeof(message),"升级文件超出OTA分区容量");
            goto done;
        }

        psa=psa_hash_update(&hash,buf,n);
        if(psa!=PSA_SUCCESS){
            err=ESP_FAIL;
            snprintf(message,sizeof(message),"哈希计算失败");
            goto done;
        }

        err=esp_ota_write(handle,buf,n);
        if(err!=ESP_OK){
            snprintf(message,sizeof(message),"写入固件失败: %s",esp_err_to_name(err));
            goto done;
        }

        total+=n;
        if(size_known){
            int progress=(int)((uint64_t)total*100u/(uint64_t)image_size);
            if(progress>100){
                progress=100;
            }
            if(progress!=last_progress){
                last_progress=progress;
                ota_status_set(OTA_STATE_WRITING,progress,"正在写入固件",ESP_OK);
            }
        }
    }

    if(total==0){
        err=ESP_ERR_INVALID_SIZE;
        snprintf(message,sizeof(message),"升级文件为空");
        goto done;
    }

    source->close();
    source_opened=false;

    uint8_t digest[32];
    size_t digest_len=0;
    psa=psa_hash_finish(&hash,digest,sizeof(digest),&digest_len);
    if(psa!=PSA_SUCCESS || digest_len!=32){
        psa_hash_abort(&hash);
        hash_active=false;
        err=ESP_FAIL;
        snprintf(message,sizeof(message),"哈希计算失败");
        goto done;
    }
    hash_active=false;

    static const char hex_chars[]="0123456789abcdef";
    char hex[OTA_HEX_LEN+1];
    for(size_t i=0;i<sizeof(digest);i++){
        hex[i*2]=hex_chars[(digest[i]>>4)&0x0F];
        hex[i*2+1]=hex_chars[digest[i]&0x0F];
    }
    hex[OTA_HEX_LEN]='\0';
    if(strcmp(hex,manifest.sha256)!=0){
        err=ESP_ERR_INVALID_RESPONSE;
        snprintf(message,sizeof(message),"升级包SHA256校验失败");
        goto done;
    }

    err=esp_ota_end(handle);
    handle_active=false;
    if(err!=ESP_OK){
        snprintf(message,sizeof(message),"固件校验失败: %s",esp_err_to_name(err));
        goto done;
    }

    esp_app_desc_t desc;
    memset(&desc,0,sizeof(desc));
    err=esp_ota_get_partition_description(update,&desc);
    if(err!=ESP_OK){
        snprintf(message,sizeof(message),"读取新固件版本失败: %s",esp_err_to_name(err));
        goto done;
    }
    if(strcmp(desc.version,manifest.firmware_version)!=0){
        err=ESP_ERR_INVALID_RESPONSE;
        snprintf(message,sizeof(message),"固件版本与清单不一致");
        goto done;
    }

    err=esp_ota_set_boot_partition(update);
    if(err!=ESP_OK){
        snprintf(message,sizeof(message),"设置启动分区失败: %s",esp_err_to_name(err));
        goto done;
    }

    ota_status_set(OTA_STATE_DONE,100,"升级完成，请重启设备",ESP_OK);
    ESP_LOGI(TAG,"OTA done: %s",manifest.firmware_version);
    goto finish;

done:
    if(hash_active){
        psa_hash_abort(&hash);
        hash_active=false;
    }
    if(handle_active){
        esp_ota_abort(handle);
        handle_active=false;
    }
    if(source_opened){
        source->close();
        source_opened=false;
    }
    ota_status_set(OTA_STATE_ERROR,0,message[0]!='\0' ? message : "升级失败",err);
    ESP_LOGW(TAG,"OTA failed: %s",message[0]!='\0' ? message : esp_err_to_name(err));

finish:
    if(xSemaphoreTake(g_lock,portMAX_DELAY)==pdTRUE){
        g_running=false;
        xSemaphoreGive(g_lock);
    }
    vTaskDelete(NULL);
}

esp_err_t ota_service_init(void){
    if(g_inited){
        return ESP_OK;
    }
    g_lock=xSemaphoreCreateMutex();
    if(g_lock==NULL){
        return ESP_ERR_NO_MEM;
    }
    memset(&g_status,0,sizeof(g_status));
    g_status.state=OTA_STATE_IDLE;
    g_status.last_err=ESP_OK;
    snprintf(g_status.message,sizeof(g_status.message),"就绪");
    g_running=false;
    g_cancel=false;
    g_inited=true;
    return ESP_OK;
}

esp_err_t ota_service_get_versions(char *firmware,size_t firmware_cap,
                                   char *clockui,size_t clockui_cap){
    if(firmware==NULL || clockui==NULL || firmware_cap==0 || clockui_cap==0){
        return ESP_ERR_INVALID_ARG;
    }
    app_version_info_t version;
    esp_err_t err=app_version_get(&version);
    if(err!=ESP_OK){
        return err;
    }
    snprintf(firmware,firmware_cap,"%s",version.firmware);
    snprintf(clockui,clockui_cap,"%s",version.clockui);
    return ESP_OK;
}

esp_err_t ota_service_check_source(const ota_source_t *source,
                                   ota_check_t *out){
    if(out==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    memset(out,0,sizeof(*out));
    if(source==NULL || source->load_manifest==NULL){
        out->last_err=ESP_ERR_INVALID_ARG;
        snprintf(out->message,sizeof(out->message),"升级来源未就绪");
        return ESP_ERR_INVALID_ARG;
    }
    out->last_err=ESP_OK;

    app_version_info_t current;
    esp_err_t err=app_version_get(&current);
    if(err!=ESP_OK){
        out->last_err=err;
        return err;
    }
    snprintf(out->current_firmware,sizeof(out->current_firmware),"%s",current.firmware);
    snprintf(out->current_clockui,sizeof(out->current_clockui),"%s",current.clockui);

    update_manifest_t manifest;
    err=source->load_manifest(&manifest);
    if(err!=ESP_OK){
        out->last_err=err;
        snprintf(out->message,sizeof(out->message),"%s",
                 ota_source_error_text(source,err));
        return err;
    }

    out->valid=true;
    snprintf(out->firmware_version,sizeof(out->firmware_version),"%s",
             manifest.firmware_version);
    snprintf(out->clockui_version,sizeof(out->clockui_version),"%s",
             manifest.clockui_version);
    out->version_cmp=app_semver_compare(&manifest.firmware_ver,&current.firmware_ver);

    if(out->version_cmp>0){
        out->allowed=true;
        out->force_required=false;
        snprintf(out->message,sizeof(out->message),"发现新固件 %s",
                 manifest.firmware_version);
    }else if(out->version_cmp==0){
        out->allowed=false;
        out->force_required=true;
        snprintf(out->message,sizeof(out->message),"当前已是最新版本，可强制重刷");
    }else{
        out->allowed=false;
        out->force_required=true;
        snprintf(out->message,sizeof(out->message),"升级包版本较低，可强制重刷");
    }
    return ESP_OK;
}

esp_err_t ota_service_start_source(const ota_source_t *source,bool force){
    if(source==NULL || source->load_manifest==NULL ||
       source->open==NULL || source->read==NULL || source->close==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    if(!g_inited || g_lock==NULL){
        return ESP_ERR_INVALID_STATE;
    }
    if(xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return ESP_FAIL;
    }
    if(g_running){
        xSemaphoreGive(g_lock);
        return ESP_ERR_INVALID_STATE;
    }

    ota_task_arg_t *task_arg=(ota_task_arg_t *)calloc(1,sizeof(*task_arg));
    if(task_arg==NULL){
        xSemaphoreGive(g_lock);
        return ESP_ERR_NO_MEM;
    }
    task_arg->source=source;
    task_arg->force=force;

    g_running=true;
    g_cancel=false;
    g_status.state=OTA_STATE_CHECKING;
    g_status.progress=0;
    g_status.last_err=ESP_OK;
    snprintf(g_status.message,sizeof(g_status.message),"准备升级");
    xSemaphoreGive(g_lock);

    music_player_stop();

    BaseType_t ret=xTaskCreate(ota_task,"ota_update",
                               OTA_TASK_STACK,
                               task_arg,
                               OTA_TASK_PRIO,NULL);
    if(ret!=pdPASS){
        free(task_arg);
        if(xSemaphoreTake(g_lock,portMAX_DELAY)==pdTRUE){
            g_running=false;
            g_status.state=OTA_STATE_ERROR;
            g_status.last_err=ESP_ERR_NO_MEM;
            snprintf(g_status.message,sizeof(g_status.message),"创建升级任务失败");
            xSemaphoreGive(g_lock);
        }
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t ota_service_check_sd(ota_check_t *out){
    return ota_service_check_source(ota_source_sd_source(),out);
}

esp_err_t ota_service_start_sd(bool force){
    return ota_service_start_source(ota_source_sd_source(),force);
}

esp_err_t ota_service_check_http(ota_check_t *out){
    return ota_service_check_source(ota_source_http_source(),out);
}

esp_err_t ota_service_start_http(bool force){
    return ota_service_start_source(ota_source_http_source(),force);
}

void ota_service_status(ota_status_t *out){
    if(out==NULL){
        return;
    }
    memset(out,0,sizeof(*out));
    out->state=OTA_STATE_IDLE;
    out->last_err=ESP_OK;
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        out->last_err=ESP_ERR_INVALID_STATE;
        return;
    }
    *out=g_status;
    xSemaphoreGive(g_lock);
}

void ota_service_cancel(void){
    g_cancel=true;
}

bool ota_service_is_busy(void){
    if(g_lock==NULL || xSemaphoreTake(g_lock,portMAX_DELAY)!=pdTRUE){
        return false;
    }
    bool busy=g_running;
    xSemaphoreGive(g_lock);
    return busy;
}

void ota_service_restart(void){
    esp_restart();
}

void ota_service_mark_boot_valid(void){
#if CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
    esp_err_t err=esp_ota_mark_app_valid_cancel_rollback();
    if(err==ESP_OK){
        ESP_LOGI(TAG,"OTA boot marked valid");
    }else if(err!=ESP_ERR_NOT_SUPPORTED){
        ESP_LOGW(TAG,"OTA mark boot valid failed: %s",esp_err_to_name(err));
    }
#endif
}
