#pragma once

#include "esp_heap_caps.h"

void *ui_realloc(void *ptr,size_t size);
void *ui_malloc(size_t size);
void *ui_calloc(size_t n,size_t size);

static inline void *ui_realloc_custom(void *ptr,size_t size,uint32_t caps){
    return heap_caps_realloc(ptr,size,caps);
}

static inline void *ui_malloc_custom(size_t size,uint32_t caps){
    return heap_caps_malloc(size,caps);
}

static inline void *ui_calloc_custom(size_t n,size_t size,uint32_t caps){
    return heap_caps_calloc(n,size,caps);
}

static inline void ui_free(void *ptr){
    heap_caps_free(ptr);
}