#include "ota_source_sd.h"

#include <stdio.h>
#include <string.h>

#include "sd/bsp_sd.h"

#define OTA_MANIFEST_BUF_MAX 1024

static FILE *g_fp;
static size_t g_size;
static bool g_sd_locked;

static esp_err_t sd_load_manifest(update_manifest_t *out){
    if(out==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    memset(out,0,sizeof(*out));

    if(!bsp_sd_lock(1000)){
        return ESP_ERR_TIMEOUT;
    }
    if(bsp_sd_get_card()==NULL){
        bsp_sd_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    FILE *fp=fopen(BSP_SD_UPDATE_MANIFEST_PATH,"rb");
    if(fp==NULL){
        bsp_sd_unlock();
        return ESP_ERR_NOT_FOUND;
    }

    char buf[OTA_MANIFEST_BUF_MAX];
    size_t len=fread(buf,1,sizeof(buf)-1,fp);
    int extra=fgetc(fp);
    bool read_err=(ferror(fp)!=0);
    fclose(fp);
    bsp_sd_unlock();

    if(read_err || len==0 || extra!=EOF){
        return ESP_ERR_INVALID_SIZE;
    }
    buf[len]='\0';

    return update_manifest_parse(buf,out);
}

static esp_err_t sd_open(const update_manifest_t *manifest,
                         size_t *out_size,bool *out_size_known){
    if(manifest==NULL || out_size==NULL || out_size_known==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    *out_size=0;
    *out_size_known=false;
    if(g_fp!=NULL || g_sd_locked){
        return ESP_ERR_INVALID_STATE;
    }

    if(!bsp_sd_lock(1000)){
        return ESP_ERR_TIMEOUT;
    }
    if(bsp_sd_get_card()==NULL){
        bsp_sd_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    char path[160];
    int n=snprintf(path,sizeof(path),"%s/%s",
                   BSP_SD_UPDATE_DIR,manifest->file);
    if(n<=0 || (size_t)n>=sizeof(path)){
        bsp_sd_unlock();
        return ESP_ERR_INVALID_SIZE;
    }

    FILE *fp=fopen(path,"rb");
    if(fp==NULL){
        bsp_sd_unlock();
        return ESP_ERR_NOT_FOUND;
    }

    if(fseek(fp,0,SEEK_END)!=0){
        fclose(fp);
        bsp_sd_unlock();
        return ESP_FAIL;
    }
    long size=ftell(fp);
    if(size<=0 || fseek(fp,0,SEEK_SET)!=0){
        fclose(fp);
        bsp_sd_unlock();
        return ESP_ERR_INVALID_SIZE;
    }

    g_fp=fp;
    g_size=(size_t)size;
    g_sd_locked=true;
    *out_size=g_size;
    *out_size_known=true;
    return ESP_OK;
}

static esp_err_t sd_read(uint8_t *buf,size_t cap,size_t *out_read){
    if(buf==NULL || out_read==NULL || g_fp==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    *out_read=0;
    if(cap==0){
        return ESP_OK;
    }

    size_t n=fread(buf,1,cap,g_fp);
    if(n==0 && ferror(g_fp)){
        return ESP_FAIL;
    }
    *out_read=n;
    return ESP_OK;
}

static void sd_close(void){
    if(g_fp!=NULL){
        fclose(g_fp);
        g_fp=NULL;
    }
    if(g_sd_locked){
        bsp_sd_unlock();
        g_sd_locked=false;
    }
    g_size=0;
}

static const char *sd_error_text(esp_err_t err){
    switch(err){
        case ESP_ERR_TIMEOUT:
            return "SD卡忙，请稍后重试";
        case ESP_ERR_INVALID_STATE:
            return "SD卡未挂载";
        case ESP_ERR_NOT_FOUND:
            return "未找到升级文件";
        case ESP_ERR_INVALID_SIZE:
            return "升级文件大小无效";
        case ESP_ERR_INVALID_RESPONSE:
            return "升级包格式错误";
        default:
            return "读取SD升级包失败";
    }
}

static const ota_source_t g_sd_source={
    .name="sd",
    .load_manifest=sd_load_manifest,
    .open=sd_open,
    .read=sd_read,
    .close=sd_close,
    .error_text=sd_error_text
};

const ota_source_t *ota_source_sd_source(void){
    return &g_sd_source;
}
