#include "ui_font.h"

#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "clockui/ui_heap.h"
#include "esp_log.h"

#define STB_RECT_PACK_IMPLEMENTATION
#define STBRP_STATIC
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_malloc(x,u) ((void)(u),ui_malloc(x))
#define STBTT_free(x,u) ((void)(u),ui_free(x))
#include "extra/libs/tiny_ttf/stb_rect_pack.h"
#include "extra/libs/tiny_ttf/stb_truetype_htcw.h"

static const char *TAG="UI_FONT";

#define UI_FONT_CACHE_ENTRIES 256
#define UI_FONT_BASE_CACHE (16*1024)
#define UI_FONT_KERN_CACHE_ENTRIES 1024

typedef struct{
    uint32_t letter;
    bool used;
    bool bitmap_loaded;
    int glyph_index;
    int adv_w_raw;
    lv_font_glyph_dsc_t dsc;
    uint8_t *bitmap;
    size_t bitmap_size;
    int32_t hash_next;
    int32_t lru_prev;
    int32_t lru_next;
    int32_t free_next;
} ui_font_cache_t;

typedef struct{
    uint32_t letter;
    uint32_t letter_next;
    int32_t kern;
    bool valid;
} ui_font_kern_cache_t;

struct ui_font{
    lv_font_t lv_font;

    stbtt_fontinfo info;
    float scale;
    bool has_kerning;

    ui_font_cache_t *cache;
    size_t cache_count;
    size_t cache_limit;
    size_t cache_bytes;

    int32_t *buckets;
    size_t bucket_count;
    int32_t lru_head;
    int32_t lru_tail;
    int32_t free_head;

    ui_font_kern_cache_t *kern_cache;
    size_t kern_cache_count;
};

static void ui_font_cache_free_bitmap(ui_font_t *font,ui_font_cache_t *entry){
    if(entry->bitmap!=NULL){
        ui_free(entry->bitmap);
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

static size_t ui_font_hash_letter(uint32_t letter){
    uint32_t h=letter;
    h^=h>>16;
    h*=0x7feb352du;
    h^=h>>15;
    h*=0x846ca68bu;
    h^=h>>16;
    return (size_t)h;
}

static size_t ui_font_hash_bucket(ui_font_t *font,uint32_t letter){
    return ui_font_hash_letter(letter) & (font->bucket_count-1);
}

static size_t ui_font_kern_hash(uint32_t letter,uint32_t letter_next){
    uint32_t h=letter*0x9e3779b1u;
    h^=letter_next*0x85ebca6bu;
    h^=h>>16;
    return (size_t)h;
}

static void ui_font_hash_insert(ui_font_t *font,int32_t index){
    ui_font_cache_t *entry=&font->cache[index];
    size_t bucket=ui_font_hash_bucket(font,entry->letter);
    entry->hash_next=font->buckets[bucket];
    font->buckets[bucket]=index;
}

static void ui_font_hash_remove(ui_font_t *font,int32_t index){
    ui_font_cache_t *entry=&font->cache[index];
    size_t bucket=ui_font_hash_bucket(font,entry->letter);
    int32_t current=font->buckets[bucket];
    int32_t prev=-1;

    while(current>=0){
        if(current==index){
            if(prev>=0){
                font->cache[prev].hash_next=entry->hash_next;
            }else{
                font->buckets[bucket]=entry->hash_next;
            }
            entry->hash_next=-1;
            return;
        }
        prev=current;
        current=font->cache[current].hash_next;
    }
}

static void ui_font_lru_remove(ui_font_t *font,int32_t index){
    ui_font_cache_t *entry=&font->cache[index];
    int32_t prev=entry->lru_prev;
    int32_t next=entry->lru_next;

    if(prev>=0){
        font->cache[prev].lru_next=next;
    }else{
        font->lru_head=next;
    }
    if(next>=0){
        font->cache[next].lru_prev=prev;
    }else{
        font->lru_tail=prev;
    }
    entry->lru_prev=-1;
    entry->lru_next=-1;
}

static void ui_font_lru_push_tail(ui_font_t *font,int32_t index){
    ui_font_cache_t *entry=&font->cache[index];
    entry->lru_prev=font->lru_tail;
    entry->lru_next=-1;

    if(font->lru_tail>=0){
        font->cache[font->lru_tail].lru_next=index;
    }else{
        font->lru_head=index;
    }
    font->lru_tail=index;
}

static void ui_font_lru_touch(ui_font_t *font,int32_t index){
    if(index==font->lru_tail){
        return;
    }
    ui_font_lru_remove(font,index);
    ui_font_lru_push_tail(font,index);
}

static int32_t ui_font_cache_find(ui_font_t *font,uint32_t letter){
    size_t bucket=ui_font_hash_bucket(font,letter);
    int32_t index=font->buckets[bucket];

    while(index>=0){
        ui_font_cache_t *entry=&font->cache[index];
        if(entry->used && entry->letter==letter){
            ui_font_lru_touch(font,index);
            return index;
        }
        index=entry->hash_next;
    }
    return -1;
}

static void ui_font_cache_evict(ui_font_t *font,int32_t index){
    ui_font_cache_t *entry=&font->cache[index];
    ui_font_hash_remove(font,index);
    ui_font_lru_remove(font,index);
    ui_font_cache_free_bitmap(font,entry);
    entry->used=false;
    entry->letter=0;
    entry->glyph_index=0;
    entry->adv_w_raw=0;
    memset(&entry->dsc,0,sizeof(entry->dsc));
    entry->hash_next=-1;
    entry->free_next=font->free_head;
    font->free_head=index;
}

static int32_t ui_font_cache_pop_free(ui_font_t *font){
    int32_t index=font->free_head;
    if(index<0){
        return -1;
    }
    ui_font_cache_t *entry=&font->cache[index];
    font->free_head=entry->free_next;
    entry->free_next=-1;
    return index;
}

static int32_t ui_font_cache_alloc(ui_font_t *font){
    int32_t index=ui_font_cache_pop_free(font);
    if(index>=0){
        return index;
    }
    if(font->lru_head<0){
        return -1;
    }
    index=font->lru_head;
    ui_font_cache_evict(font,index);
    return ui_font_cache_pop_free(font);
}

static void ui_font_cache_release(ui_font_t *font,int32_t index){
    ui_font_cache_t *entry=&font->cache[index];
    entry->used=false;
    entry->letter=0;
    entry->glyph_index=0;
    entry->adv_w_raw=0;
    memset(&entry->dsc,0,sizeof(entry->dsc));
    entry->hash_next=-1;
    entry->lru_prev=-1;
    entry->lru_next=-1;
    entry->free_next=font->free_head;
    font->free_head=index;
}

static bool ui_font_cache_make_room(ui_font_t *font,size_t need,int32_t protect_index){
    if(need>font->cache_limit){
        return false;
    }

    while(font->cache_bytes+need>font->cache_limit){
        int32_t index=font->lru_head;
        if(index<0 || index==protect_index){
            return false;
        }
        ui_font_cache_evict(font,index);
    }

    return true;
}

static bool ui_font_glyph_dsc(ui_font_t *font,lv_font_glyph_dsc_t *dsc,
                              uint32_t letter,int *glyph_index,
                              int *adv_w_raw){
    memset(dsc,0,sizeof(*dsc));

    if(letter<0x20 || letter==0xf8ff || letter==0x200c){
        dsc->box_w=0;
        dsc->box_h=0;
        dsc->ofs_x=0;
        dsc->ofs_y=0;
        dsc->adv_w=0;
        dsc->bpp=0;
        dsc->is_placeholder=false;
        dsc->resolved_font=NULL;
        *glyph_index=0;
        *adv_w_raw=0;
        return true;
    }

    int index=stbtt_FindGlyphIndex(&font->info,(int)letter);
    *glyph_index=index;
    if(index==0){
        return false;
    }

    int x0,y0,x1,y1;
    stbtt_GetGlyphBitmapBox(&font->info,index,font->scale,font->scale,
                            &x0,&y0,&x1,&y1);

    int adv_w,lsb;
    stbtt_GetGlyphHMetrics(&font->info,index,&adv_w,&lsb);

    dsc->adv_w=(uint16_t)floor(((float)adv_w*font->scale)+0.5f);
    dsc->box_w=(x1-x0+1);
    dsc->box_h=(y1-y0+1);
    dsc->ofs_x=x0;
    dsc->ofs_y=-y1;
    dsc->bpp=8;
    dsc->is_placeholder=false;

    *adv_w_raw=adv_w;

    return true;
}

static ui_font_cache_t *ui_font_cache_get(ui_font_t *font,uint32_t letter){
    int32_t index=ui_font_cache_find(font,letter);
    if(index>=0){
        return &font->cache[index];
    }

    index=ui_font_cache_alloc(font);
    if(index<0){
        return NULL;
    }

    ui_font_cache_t *entry=&font->cache[index];
    entry->used=false;
    entry->letter=0;
    entry->glyph_index=0;
    entry->adv_w_raw=0;
    memset(&entry->dsc,0,sizeof(entry->dsc));
    entry->bitmap=NULL;
    entry->bitmap_size=0;
    entry->bitmap_loaded=false;
    entry->hash_next=-1;
    entry->lru_prev=-1;
    entry->lru_next=-1;

    lv_font_glyph_dsc_t dsc;
    memset(&dsc,0,sizeof(dsc));
    int glyph_index=0;
    int adv_w_raw=0;
    if(!ui_font_glyph_dsc(font,&dsc,letter,&glyph_index,&adv_w_raw)){
        ui_font_cache_release(font,index);
        return NULL;
    }

    entry->glyph_index=glyph_index;
    entry->adv_w_raw=adv_w_raw;
    entry->used=true;
    entry->letter=letter;
    entry->dsc=dsc;
    entry->bitmap=NULL;
    entry->bitmap_size=0;
    entry->bitmap_loaded=false;
    ui_font_hash_insert(font,index);
    ui_font_lru_push_tail(font,index);
    return entry;
}

static int32_t ui_font_get_kern(ui_font_t *font,uint32_t letter,
                                int glyph_index,uint32_t letter_next){
    if(font->kern_cache==NULL){
        int next_index=stbtt_FindGlyphIndex(&font->info,(int)letter_next);
        if(next_index==0){
            return 0;
        }
        return stbtt_GetGlyphKernAdvance(&font->info,glyph_index,next_index);
    }

    size_t index=ui_font_kern_hash(letter,letter_next) & (font->kern_cache_count-1);
    ui_font_kern_cache_t *entry=&font->kern_cache[index];
    if(entry->valid && entry->letter==letter && entry->letter_next==letter_next){
        return entry->kern;
    }

    int next_index=stbtt_FindGlyphIndex(&font->info,(int)letter_next);
    int32_t kern=0;
    if(next_index!=0){
        kern=stbtt_GetGlyphKernAdvance(&font->info,glyph_index,next_index);
    }

    entry->letter=letter;
    entry->letter_next=letter_next;
    entry->kern=kern;
    entry->valid=true;
    return kern;
}

static bool ui_font_get_glyph_dsc_cb(const lv_font_t *font,lv_font_glyph_dsc_t *dsc_out,
                                     uint32_t letter,uint32_t letter_next){
    ui_font_t *ctx=(ui_font_t *)font->dsc;
    ui_font_cache_t *entry=ui_font_cache_get(ctx,letter);
    if(entry==NULL){
        return false;
    }

    *dsc_out=entry->dsc;

    if(letter_next!=0 && entry->glyph_index!=0 && ctx->has_kerning){
        int32_t k=ui_font_get_kern(ctx,letter,entry->glyph_index,letter_next);
        if(k!=0){
            int raw=entry->adv_w_raw+k;
            dsc_out->adv_w=
                (uint16_t)floor(((float)raw*ctx->scale)+0.5f);
        }
    }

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

    if(entry->dsc.box_w<=0 || entry->dsc.box_h<=0){
        entry->bitmap_loaded=true;
        return NULL;
    }

    uint8_t *copy=NULL;
    size_t size=(size_t)entry->dsc.box_w*(size_t)entry->dsc.box_h;
    int32_t entry_index=(int32_t)(entry-ctx->cache);

    if(!ui_font_cache_make_room(ctx,size,entry_index)){
        return NULL;
    }

    copy=(uint8_t *)ui_calloc(1,size);
    if(copy==NULL){
        return NULL;
    }

    stbtt_MakeGlyphBitmap(&ctx->info,copy,
                          entry->dsc.box_w,entry->dsc.box_h,
                          entry->dsc.box_w,
                          ctx->scale,ctx->scale,entry->glyph_index);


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
    font->cache=(ui_font_cache_t *)ui_calloc(font->cache_count,sizeof(*font->cache));
    if(font->cache==NULL){
        free(font);
        return NULL;
    }

    font->bucket_count=1;
    while(font->bucket_count<font->cache_count*2){
        font->bucket_count<<=1;
    }
    font->buckets=(int32_t *)ui_malloc(font->bucket_count*sizeof(*font->buckets));
    if(font->buckets==NULL){
        ui_free(font->cache);
        free(font);
        return NULL;
    }

    for(size_t i=0;i<font->bucket_count;i++){
        font->buckets[i]=-1;
    }
    font->lru_head=-1;
    font->lru_tail=-1;
    font->free_head=0;
    for(size_t i=0;i<font->cache_count;i++){
        ui_font_cache_t *entry=&font->cache[i];
        entry->hash_next=-1;
        entry->lru_prev=-1;
        entry->lru_next=-1;
        entry->free_next=(i+1<font->cache_count) ? (int32_t)(i+1) : -1;
    }

    if(!stbtt_InitFont(&font->info,ttf_data,
                   stbtt_GetFontOffsetForIndex(ttf_data,0))){
        ui_free(font->buckets);
        ui_free(font->cache);
        free(font);
        return NULL;
    }

    font->scale=stbtt_ScaleForMappingEmToPixels(&font->info,size);

    int ascent,descent,line_gap;
    stbtt_GetFontVMetrics(&font->info,&ascent,&descent,&line_gap);

    font->lv_font.line_height=
        (lv_coord_t)(font->scale*(ascent-descent+line_gap));
    font->lv_font.base_line=
        (lv_coord_t)(font->scale*(line_gap-descent));

    font->cache_limit=(cache_bytes>0) ? cache_bytes : UI_FONT_BASE_CACHE;

    font->has_kerning=(font->info.kern!=0 || font->info.gpos!=0);
    if(font->has_kerning){
        font->kern_cache_count=UI_FONT_KERN_CACHE_ENTRIES;
        font->kern_cache=(ui_font_kern_cache_t *)ui_calloc(font->kern_cache_count,
                                                           sizeof(*font->kern_cache));
        if(font->kern_cache==NULL){
            ESP_LOGW(TAG,"kerning cache alloc failed");
        }
    }

    font->lv_font.get_glyph_dsc=ui_font_get_glyph_dsc_cb;
    font->lv_font.get_glyph_bitmap=ui_font_get_glyph_bitmap_cb;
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
                ui_free(entry->bitmap);
                entry->bitmap=NULL;
            }
        }
        ui_free(font->cache);
    }
    if(font->buckets!=NULL){
        ui_free(font->buckets);
        font->buckets=NULL;
    }
    if(font->kern_cache!=NULL){
        ui_free(font->kern_cache);
        font->kern_cache=NULL;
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
