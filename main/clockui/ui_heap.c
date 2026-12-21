#include "ui_heap.h"
#include <stdlib.h>
#include "esp_log.h"

static const char *TAG="UI_HEAP";

#define HEAP_USE_LOG 1
#if HEAP_USE_LOG
#define LOG(format,...) ESP_LOGW(TAG,format,##__VA_ARGS__)
#else
#define LOG(format,...) (void)0;
#endif

void *ui_realloc(void *ptr,size_t size){
    if(size==0){
        ui_free(ptr);
        return NULL;
    }
    void *p=heap_caps_realloc(ptr,size,MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if(p==NULL){
        LOG("在PSRAM内realloc size=%zu失败, 使用内部RAM",size);
        p=heap_caps_realloc(ptr,size,MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    if(p==NULL){
        LOG("在内部RAM内realloc size=%zu失败, 使用标准realloc",size);
        p=realloc(ptr,size);
    }
    if(p==NULL){
        LOG("标准realloc size=%zu失败, 内存分配失败",size);
    }
    return p;
}

void *ui_malloc(size_t size){
    void *p=heap_caps_malloc(size,MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if(p==NULL){
        LOG("在PSRAM内malloc size=%zu失败, 使用内部RAM",size);
        p=heap_caps_malloc(size,MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    if(p==NULL){
        LOG("在内部RAM内malloc size=%zu失败, 使用标准malloc",size);
        p=malloc(size);
    }
    if(p==NULL){
        LOG("标准malloc size=%zu失败, 内存分配失败",size);
    }
    return p;
}

void *ui_calloc(size_t n,size_t size){
    void *p=heap_caps_calloc(n,size,MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if(p==NULL){
        LOG("在PSRAM内calloc size=%zu失败, 使用内部RAM",size);
        p=heap_caps_calloc(n,size,MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    if(p==NULL){
        LOG("在内部RAM内calloc size=%zu失败, 使用标准calloc",size);
        p=calloc(n,size);
    }
    if(p==NULL){
        LOG("标准calloc size=%zu失败, 内存分配失败",size);
    }
    return p;
}
