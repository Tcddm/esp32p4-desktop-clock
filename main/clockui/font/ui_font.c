#include "ui_font.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG="UI_FONT";

#define UI_FONT_CACHE_ENTRIES 256
#define UI_FONT_BASE_CACHE (16*1024)

typedef struct{
    uint32_t letter;
    bool used;
    bool bitmap_loaded;
    lv_font_glyph_dsc_t dsc;
    uint8_t *bitmap;
    size_t bitmap_size;
    uint32_t last_used;
} ui_font_cache_t;

struct ui_font{
    lv_font_t lv_font;
    lv_font_t *base;

    ui_font_cache_t *cache;
    size_t cache_count;
    size_t cache_limit;
    size_t cache_bytes;

    uint32_t use_counter;
};

static void *ui_font_bitmap_alloc(size_t size){
    void *data=heap_caps_malloc(size,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(data==NULL){
        data=heap_caps_malloc(size,MALLOC_CAP_8BIT);
    }
    return data;
}

static void ui_font_cache_free_bitmap(ui_font_t *font,ui_font_cache_t *entry){
    if(entry->bitmap!=NULL){
        heap_caps_free(entry->bitmap);
        entry->bitmap=NULL;
    }
    if(font->cache_bytes>=entry->bitmap_size){
        font->cache_bytes-=entry->bitmap_size;
    }else{
        font->cache_bytes=0;
    }
    entry->bitmap_size=0;
    entry->bitmap_loaded=false;
}

static ui_font_cache_t *ui_font_cache_find(ui_font_t *font,uint32_t letter){
    for(size_t i=0;i<font->cache_count;i++){
        ui_font_cache_t *entry=&font->cache[i];
        if(entry->used && entry->letter==letter){
            entry->last_used=++font->use_counter;
            return entry;
        }
    }
    return NULL;
}

static ui_font_cache_t *ui_font_cache_alloc(ui_font_t *font){
    ui_font_cache_t *victim=NULL;

    for(size_t i=0;i<font->cache_count;i++){
        ui_font_cache_t *entry=&font->cache[i];
        if(!entry->used){
            return entry;
        }
        if(victim==NULL || entry->last_used<victim->last_used){
            victim=entry;
        }
    }

    if(victim==NULL){
        return NULL;
    }

    ui_font_cache_free_bitmap(font,victim);
    victim->used=false;
    return victim;
}

static bool ui_font_cache_make_room(ui_font_t *font,size_t need){
    if(need>font->cache_limit){
        return false;
    }

    while(font->cache_bytes+need>font->cache_limit){
        ui_font_cache_t *victim=NULL;

        for(size_t i=0;i<font->cache_count;i++){
            ui_font_cache_t *entry=&font->cache[i];
            if(entry->used && entry->bitmap!=NULL){
                if(victim==NULL || entry->last_used<victim->last_used){
                    victim=entry;
                }
            }
        }

        if(victim==NULL){
            return false;
        }
        ui_font_cache_free_bitmap(font,victim);
    }

    return true;
}

static ui_font_cache_t *ui_font_cache_get(ui_font_t *font,uint32_t letter){
    ui_font_cache_t *entry=ui_font_cache_find(font,letter);
    if(entry!=NULL){
        return entry;
    }

    entry=ui_font_cache_alloc(font);
    if(entry==NULL){
        return NULL;
    }

    lv_font_glyph_dsc_t dsc;
    memset(&dsc,0,sizeof(dsc));
    if(!lv_font_get_glyph_dsc(font->base,&dsc,letter,0)){
        entry->used=false;
        return NULL;
    }

    entry->used=true;
    entry->letter=letter;
    entry->dsc=dsc;
    entry->bitmap=NULL;
    entry->bitmap_size=0;
    entry->bitmap_loaded=false;
    entry->last_used=++font->use_counter;
    return entry;
}

static bool ui_font_get_glyph_dsc_cb(const lv_font_t *font,lv_font_glyph_dsc_t *dsc_out,
                                     uint32_t letter,uint32_t letter_next){
    (void)letter_next;

    ui_font_t *ctx=(ui_font_t *)font->dsc;
    ui_font_cache_t *entry=ui_font_cache_get(ctx,letter);
    if(entry==NULL){
        return false;
    }

    *dsc_out=entry->dsc;
    return true;
}

static const uint8_t *ui_font_get_glyph_bitmap_cb(const lv_font_t *font,uint32_t letter){
    ui_font_t *ctx=(ui_font_t *)font->dsc;
    ui_font_cache_t *entry=ui_font_cache_get(ctx,letter);
    if(entry==NULL){
        return NULL;
    }

    if(entry->bitmap_loaded){
        return entry->bitmap;
    }

    if(entry->dsc.box_w==0 || entry->dsc.box_h==0){
        entry->bitmap_loaded=true;
        return NULL;
    }

    const lv_font_t *resolved=(entry->dsc.resolved_font!=NULL) ? entry->dsc.resolved_font : ctx->base;
    const uint8_t *src=lv_font_get_glyph_bitmap(resolved,letter);
    if(src==NULL){
        entry->bitmap_loaded=true;
        return NULL;
    }

    size_t bits=(size_t)entry->dsc.box_w*(size_t)entry->dsc.box_h*(size_t)entry->dsc.bpp;
    size_t size=(bits+7)/8;
    if(size==0){
        entry->bitmap_loaded=true;
        return NULL;
    }

    if(!ui_font_cache_make_room(ctx,size)){
        return src;
    }

    uint8_t *copy=(uint8_t *)ui_font_bitmap_alloc(size);
    if(copy==NULL){
        return src;
    }
    memcpy(copy,src,size);

    entry->bitmap=copy;
    entry->bitmap_size=size;
    entry->bitmap_loaded=true;
    ctx->cache_bytes+=size;
    return copy;
}

ui_font_t *ui_font_create(const uint8_t *ttf_data,size_t ttf_size,
                          lv_coord_t size,size_t cache_bytes){
    if(ttf_data==NULL || ttf_size==0 || size<=0){
        return NULL;
    }

    ui_font_t *font=(ui_font_t *)calloc(1,sizeof(*font));
    if(font==NULL){
        return NULL;
    }

    font->cache_count=UI_FONT_CACHE_ENTRIES;
    font->cache=(ui_font_cache_t *)calloc(font->cache_count,sizeof(*font->cache));
    if(font->cache==NULL){
        free(font);
        return NULL;
    }

    font->base=lv_tiny_ttf_create_data_ex(ttf_data,ttf_size,size,UI_FONT_BASE_CACHE);
    if(font->base==NULL){
        free(font->cache);
        free(font);
        return NULL;
    }

    font->cache_limit=(cache_bytes>0) ? cache_bytes : (64*1024);

    font->lv_font.get_glyph_dsc=ui_font_get_glyph_dsc_cb;
    font->lv_font.get_glyph_bitmap=ui_font_get_glyph_bitmap_cb;
    font->lv_font.line_height=font->base->line_height;
    font->lv_font.base_line=font->base->base_line;
    font->lv_font.subpx=font->base->subpx;
    font->lv_font.underline_position=font->base->underline_position;
    font->lv_font.underline_thickness=font->base->underline_thickness;
    font->lv_font.dsc=font;
    font->lv_font.fallback=NULL;
#if LV_USE_USER_DATA
    font->lv_font.user_data=NULL;
#endif

    ESP_LOGI(TAG,"font size=%d cache=%u",(int)size,(unsigned)font->cache_limit);
    return font;
}

void ui_font_destroy(ui_font_t *font){
    if(font==NULL){
        return;
    }

    if(font->cache!=NULL){
        for(size_t i=0;i<font->cache_count;i++){
            ui_font_cache_t *entry=&font->cache[i];
            if(entry->bitmap!=NULL){
                heap_caps_free(entry->bitmap);
                entry->bitmap=NULL;
            }
        }
        free(font->cache);
    }

    if(font->base!=NULL){
        lv_tiny_ttf_destroy(font->base);
    }

    free(font);
}

const lv_font_t *ui_font_lv_font(const ui_font_t *font){
    return (font==NULL) ? NULL : &font->lv_font;
}

void ui_font_prewarm(ui_font_t *font,const char *text){
    if(font==NULL || text==NULL){
        return;
    }

    uint32_t i=0;
    while(text[i]!='\0'){
        uint32_t letter=_lv_txt_encoded_next(text,&i);
        (void)ui_font_get_glyph_bitmap_cb(&font->lv_font,letter);
    }
}
