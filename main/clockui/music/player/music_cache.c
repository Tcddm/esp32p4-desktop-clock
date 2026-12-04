#include "music_cache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG="MUSIC_CACHE";

#define MUSIC_CACHE_CHUNK (64*1024)

void music_cache_free(music_cache_t *cache){
    if(cache==NULL){
        return;
    }
    free(cache->data);
    cache->data=NULL;
    cache->size=0;
}

esp_err_t music_cache_load(const char *path,music_cache_t *cache,
                           music_cache_progress_cb_t cb,void *user){
    if(path==NULL || cache==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    music_cache_free(cache);

    int64_t t0=esp_timer_get_time();
    ESP_LOGI(TAG,"load start: %s",path);

    FILE *fp=fopen(path,"rb");
    if(fp==NULL){
        ESP_LOGW(TAG,"open failed: %s",path);
        return ESP_ERR_NOT_FOUND;
    }

    if(fseek(fp,0,SEEK_END)!=0){
        fclose(fp);
        return ESP_FAIL;
    }
    long file_size=ftell(fp);
    if(file_size<=0){
        fclose(fp);
        return ESP_ERR_INVALID_SIZE;
    }
    if(fseek(fp,0,SEEK_SET)!=0){
        fclose(fp);
        return ESP_FAIL;
    }

    uint8_t *data=(uint8_t *)heap_caps_malloc((size_t)file_size,
                                              MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(data==NULL){
        data=(uint8_t *)malloc((size_t)file_size);
    }
    if(data==NULL){
        fclose(fp);
        ESP_LOGE(TAG,"no memory for %ld bytes",file_size);
        return ESP_ERR_NO_MEM;
    }

    size_t total=0;
    while(total<(size_t)file_size){
        size_t want=MUSIC_CACHE_CHUNK;
        if(want>(size_t)file_size-total){
            want=(size_t)file_size-total;
        }
        size_t rd=fread(data+total,1,want,fp);
        if(rd==0){
            break;
        }
        total+=rd;
        if(cb!=NULL){
            cb(total,(size_t)file_size,user);
        }
    }

    fclose(fp);

    int elapsed_ms=(int)((esp_timer_get_time()-t0)/1000);

    if(total!=(size_t)file_size){
        free(data);
        ESP_LOGW(TAG,"load incomplete: %u/%u bytes in %d ms",
                 (unsigned)total,(unsigned)file_size,elapsed_ms);
        return ESP_FAIL;
    }

    cache->data=data;
    cache->size=total;
    ESP_LOGI(TAG,"loaded %u bytes in %d ms",(unsigned)total,elapsed_ms);
    return ESP_OK;
}
