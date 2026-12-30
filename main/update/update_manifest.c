#include "update_manifest.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"

static const char *manifest_string(cJSON *root,const char *key){
    cJSON *item=cJSON_GetObjectItemCaseSensitive(root,key);
    if(!cJSON_IsString(item) || item->valuestring==NULL){
        return NULL;
    }
    return item->valuestring;
}

static bool manifest_file_valid(const char *file,size_t cap){
    if(file==NULL || file[0]=='\0'){
        return false;
    }
    size_t len=strlen(file);
    if(len>=cap){
        return false;
    }
    if(strcmp(file,".")==0 || strcmp(file,"..")==0){
        return false;
    }
    if(strchr(file,'/')!=NULL || strchr(file,'\\')!=NULL){
        return false;
    }
    return true;
}

static bool manifest_sha256_valid(const char *sha){
    if(sha==NULL || strlen(sha)!=UPDATE_MANIFEST_SHA256_MAX-1){
        return false;
    }
    for(size_t i=0;i<UPDATE_MANIFEST_SHA256_MAX-1;i++){
        if(!isxdigit((unsigned char)sha[i])){
            return false;
        }
    }
    return true;
}

esp_err_t update_manifest_parse(const char *json,update_manifest_t *out){
    if(json==NULL || out==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    memset(out,0,sizeof(*out));

    cJSON *root=cJSON_Parse(json);
    if(root==NULL){
        return ESP_ERR_INVALID_RESPONSE;
    }

    const char *firmware=manifest_string(root,"firmware_version");
    const char *clockui=manifest_string(root,"clockui_version");
    const char *file=manifest_string(root,"file");
    const char *sha=manifest_string(root,"sha256");
    const char *url=manifest_string(root,"url");

    esp_err_t err=ESP_ERR_INVALID_RESPONSE;
    if(firmware==NULL || clockui==NULL || file==NULL || sha==NULL){
        goto done;
    }
    if(strlen(firmware)>=sizeof(out->firmware_version) ||
       strlen(clockui)>=sizeof(out->clockui_version)){
        goto done;
    }
    if(!app_semver_parse(firmware,&out->firmware_ver) ||
       !app_semver_parse(clockui,&out->clockui_ver)){
        goto done;
    }
    if(!manifest_file_valid(file,sizeof(out->file))){
        goto done;
    }
    if(!manifest_sha256_valid(sha)){
        goto done;
    }
    if(url!=NULL && strlen(url)>=sizeof(out->url)){
        goto done;
    }

    snprintf(out->firmware_version,sizeof(out->firmware_version),"%s",firmware);
    snprintf(out->clockui_version,sizeof(out->clockui_version),"%s",clockui);
    snprintf(out->file,sizeof(out->file),"%s",file);
    for(size_t i=0;i<UPDATE_MANIFEST_SHA256_MAX-1;i++){
        out->sha256[i]=(char)tolower((unsigned char)sha[i]);
    }
    out->sha256[UPDATE_MANIFEST_SHA256_MAX-1]='\0';
    if(url!=NULL){
        snprintf(out->url,sizeof(out->url),"%s",url);
    }

    err=ESP_OK;

done:
    cJSON_Delete(root);
    return err;
}
