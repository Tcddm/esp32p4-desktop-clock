#include "app_version.h"

#include <stdio.h>
#include <string.h>

#include "clockui/ui_version.h"
#include "esp_app_desc.h"
#include "esp_log.h"

static const char *TAG="APP_VERSION";

static bool parse_number(const char **cursor,uint16_t *out){
    const char *p=*cursor;
    if(*p<'0' || *p>'9'){
        return false;
    }

    uint32_t value=0;
    while(*p>='0' && *p<='9'){
        value=value*10u+(uint32_t)(*p-'0');
        if(value>0xFFFFu){
            return false;
        }
        p++;
    }

    *out=(uint16_t)value;
    *cursor=p;
    return true;
}

bool app_semver_parse(const char *text,app_semver_t *out){
    if(text==NULL || out==NULL){
        return false;
    }

    const char *p=text;
    app_semver_t value={0};
    if(!parse_number(&p,&value.major) || *p!='.'){
        return false;
    }
    p++;
    if(!parse_number(&p,&value.minor) || *p!='.'){
        return false;
    }
    p++;
    if(!parse_number(&p,&value.patch) || *p!='\0'){
        return false;
    }

    *out=value;
    return true;
}

int app_semver_compare(const app_semver_t *a,const app_semver_t *b){
    if(a==NULL || b==NULL){
        return 0;
    }
    if(a->major!=b->major){
        return (a->major>b->major) ? 1 : -1;
    }
    if(a->minor!=b->minor){
        return (a->minor>b->minor) ? 1 : -1;
    }
    if(a->patch!=b->patch){
        return (a->patch>b->patch) ? 1 : -1;
    }
    return 0;
}

esp_err_t app_version_get(app_version_info_t *out){
    if(out==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    memset(out,0,sizeof(*out));

    const esp_app_desc_t *desc=esp_app_get_description();
    const char *firmware=(desc!=NULL && desc->version[0]!='\0') ? desc->version : "0.0.0";
    snprintf(out->firmware,sizeof(out->firmware),"%s",firmware);
    if(!app_semver_parse(out->firmware,&out->firmware_ver)){
        ESP_LOGW(TAG,"firmware version invalid semver: %s",out->firmware);
    }

    snprintf(out->clockui,sizeof(out->clockui),"%s",CLOCKUI_VERSION_STRING);
    out->clockui_ver.major=CLOCKUI_VERSION_MAJOR;
    out->clockui_ver.minor=CLOCKUI_VERSION_MINOR;
    out->clockui_ver.patch=CLOCKUI_VERSION_PATCH;

    return ESP_OK;
}

void app_version_log(void){
    app_version_info_t version;
    if(app_version_get(&version)!=ESP_OK){
        return;
    }
    ESP_LOGI(TAG,"FW=%s CLOCKUI=%s",version.firmware,version.clockui);
}
