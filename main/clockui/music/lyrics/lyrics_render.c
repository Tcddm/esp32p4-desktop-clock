#include "lyrics_render.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "misc/lv_txt.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG="LYRICS_RENDER";

typedef struct{
    lv_img_dsc_t img;
    uint8_t *data;
    lv_coord_t w;
    lv_coord_t h;
    int32_t min_x;
    int32_t min_y;
    uint16_t char_count;
    uint16_t *char_x;
} line_bitmap_t;

typedef struct{
    line_bitmap_t main;
    line_bitmap_t translation;
} lyric_bitmap_t;

struct lyrics_renderer{
    lv_font_t *font;
    lv_font_t *font_translation;
    bool owns_fonts;
    lyrics_style_t style;
    lyric_bitmap_t *lines;
    size_t count;

    const lyrics_doc_t *job_doc;
    uint8_t *job_done;
    size_t job_left;
    size_t job_ok;

    SemaphoreHandle_t lock;
    volatile int job_focus;
    volatile bool job_abort;
    volatile bool job_active;
};

static int32_t clamp_i32(int32_t v,int32_t lo,int32_t hi){
    if(v<lo){
        return lo;
    }
    if(v>hi){
        return hi;
    }
    return v;
}

static void *alloc_mask(size_t size){
    void *p=heap_caps_malloc(size,MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if(p==NULL){
        p=heap_caps_malloc(size,MALLOC_CAP_8BIT);
    }
    if(p==NULL){
        p=malloc(size);
    }
    return p;
}

void lyrics_style_init(lyrics_style_t *style){
    if(style==NULL){
        return;
    }
    style->font_size=22;
    style->translation_font_size=16;
    style->max_render_width=2048;
    style->letter_space=2;
    style->line_space=8;
    style->translation_gap=4;
    style->glyph_cache_size=96*1024;
    style->color_dim=lv_color_hex(0x4a5568);
    style->color_normal=lv_color_hex(0xd8e2ea);
    style->color_highlight=lv_color_hex(0xffd166);
}

static esp_err_t measure_text(const lv_font_t *font,const char *text,
                              const lyrics_style_t *style,line_bitmap_t *out){
    const lv_coord_t line_height=font->line_height;
    const lv_coord_t base_line=font->base_line;

    int32_t min_x=INT32_MAX;
    int32_t min_y=INT32_MAX;
    int32_t max_x=INT32_MIN;
    int32_t max_y=INT32_MIN;
    int32_t pen=0;
    uint32_t i=0;

    while(text[i]!='\0'){
        uint32_t letter=_lv_txt_encoded_next(text,&i);
        lv_font_glyph_dsc_t g;
        if(lv_font_get_glyph_dsc(font,&g,letter,0)){
            if(g.box_w>0 && g.box_h>0){
                int32_t gx=pen+g.ofs_x;
                int32_t gy=(line_height-base_line)-g.box_h-g.ofs_y;
                if(gx<min_x){
                    min_x=gx;
                }
                if(gx+g.box_w>max_x){
                    max_x=gx+g.box_w;
                }
                if(gy<min_y){
                    min_y=gy;
                }
                if(gy+g.box_h>max_y){
                    max_y=gy+g.box_h;
                }
            }
            pen+=(int32_t)g.adv_w+style->letter_space;
        }else{
            pen+=style->letter_space;
        }
    }

    int32_t w=(max_x > min_x) ? (max_x-min_x) : 1;
    int32_t h=(max_y > min_y) ? (max_y-min_y) : 1;
    if(max_x<=min_x){
        min_x=0;
    }
    if(max_y<=min_y){
        min_y=0;
    }
    if(w>style->max_render_width){
        w=style->max_render_width;
    }

    out->data=NULL;
    out->w=(lv_coord_t)w;
    out->h=(lv_coord_t)h;
    out->min_x=min_x;
    out->min_y=min_y;
    out->char_count=0;
    out->char_x=NULL;
    memset(&out->img,0,sizeof(out->img));
    return ESP_OK;
}

static esp_err_t raster_text(const lv_font_t *font,const char *text,
                             const lyrics_style_t *style,line_bitmap_t *out){
    int32_t w=out->w;
    int32_t h=out->h;
    if(w<=0 || h<=0){
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t *pixels=(uint8_t *)alloc_mask((size_t)w*(size_t)h);
    if(pixels==NULL){
        return ESP_ERR_NO_MEM;
    }
    memset(pixels,0,(size_t)w*(size_t)h);

    uint32_t ci_count=0;
    uint32_t ti=0;
    while(text[ti]!='\0'){
        _lv_txt_encoded_next(text,&ti);
        ci_count++;
    }
    uint16_t char_count=(ci_count>0xFFFFu) ? 0xFFFFu : (uint16_t)ci_count;
    uint16_t *char_x=(uint16_t *)malloc(((size_t)char_count+1)*sizeof(uint16_t));
    if(char_x==NULL){
        free(pixels);
        return ESP_ERR_NO_MEM;
    }

    const lv_coord_t line_height=font->line_height;
    const lv_coord_t base_line=font->base_line;
    int32_t min_x=out->min_x;
    int32_t min_y=out->min_y;

    int32_t pen=0;
    uint32_t i=0;
    uint16_t ci=0;

    while(text[i]!='\0'){
        if(ci<char_count){
            char_x[ci]=(uint16_t)clamp_i32(pen-min_x,0,w);
        }

        uint32_t letter=_lv_txt_encoded_next(text,&i);
        lv_font_glyph_dsc_t g;
        if(lv_font_get_glyph_dsc(font,&g,letter,0)){
            if(g.box_w>0 && g.box_h>0){
                const lv_font_t *resolved=(g.resolved_font!=NULL) ? g.resolved_font : font;
                const uint8_t *map=lv_font_get_glyph_bitmap(resolved,letter);
                if(map!=NULL){
                    int32_t gx=pen+g.ofs_x-min_x;
                    int32_t gy=(line_height-base_line)-g.box_h-g.ofs_y-min_y;
                    for(int32_t row=0;row<g.box_h;row++){
                        int32_t dy=gy+row;
                        if(dy<0 || dy>=h){
                            continue;
                        }
                        uint8_t *dst=pixels+(size_t)dy*w;
                        const uint8_t *src=map+(size_t)row*g.box_w;
                        int32_t x0=(gx<0) ? 0 : gx;
                        int32_t x1=gx+g.box_w;
                        if(x1>w){
                            x1=w;
                        }
                        for(int32_t x=x0;x<x1;x++){
                            uint8_t v=src[x-gx];
                            if(v>dst[x]){
                                dst[x]=v;
                            }
                        }
                    }
                }
            }
            pen+=(int32_t)g.adv_w+style->letter_space;
        }else{
            pen+=style->letter_space;
        }
        ci++;
    }

    if(char_count>0){
        char_x[char_count]=(uint16_t)clamp_i32(pen-min_x,0,w);
    }

    out->data=pixels;
    out->char_count=char_count;
    out->char_x=char_x;

    lv_img_dsc_t *img=&out->img;
    memset(img,0,sizeof(*img));
    img->header.cf=LV_IMG_CF_ALPHA_8BIT;
    img->header.always_zero=0;
    img->header.reserved=0;
    img->header.w=(uint32_t)w;
    img->header.h=(uint32_t)h;
    img->data_size=(uint32_t)((size_t)w*(size_t)h);
    img->data=pixels;
    return ESP_OK;
}

static esp_err_t render_text(const lv_font_t *font,const char *text,
                             const lyrics_style_t *style,line_bitmap_t *out){
    esp_err_t err=measure_text(font,text,style,out);
    if(err!=ESP_OK){
        return err;
    }
    return raster_text(font,text,style,out);
}

static lyrics_renderer_t *renderer_alloc(void){
    lyrics_renderer_t *r=(lyrics_renderer_t *)calloc(1,sizeof(*r));
    return r;
}

static esp_err_t create_fonts(const void *ttf_data,size_t ttf_size,
                              lyrics_renderer_t *renderer){
    if(ttf_data==NULL || ttf_size==0 || renderer==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    const lyrics_style_t *style=&renderer->style;

    renderer->font=lv_tiny_ttf_create_data_ex(ttf_data,ttf_size,style->font_size,
                                              style->glyph_cache_size);
    if(renderer->font==NULL){
        return ESP_FAIL;
    }

    renderer->font_translation=lv_tiny_ttf_create_data_ex(ttf_data,ttf_size,
                                                          style->translation_font_size,
                                                          style->glyph_cache_size);
    if(renderer->font_translation==NULL){
        lv_tiny_ttf_destroy(renderer->font);
        renderer->font=NULL;
        return ESP_FAIL;
    }

    renderer->owns_fonts=true;

    return ESP_OK;
}

lyrics_renderer_t *lyrics_renderer_create(const void *ttf_data,size_t ttf_size,
                                          const lyrics_style_t *style){
    if(ttf_data==NULL || ttf_size==0 || style==NULL){
        return NULL;
    }

    lyrics_renderer_t *r=renderer_alloc();
    if(r==NULL){
        return NULL;
    }
    r->style=*style;

    r->lock=xSemaphoreCreateMutex();
    if(r->lock==NULL){
        free(r);
        return NULL;
    }

    if(create_fonts(ttf_data,ttf_size,r)!=ESP_OK){
        ESP_LOGE(TAG,"fonts create failed");
        vSemaphoreDelete(r->lock);
        free(r);
        return NULL;
    }

    return r;
}

static void free_fonts(lyrics_renderer_t *renderer){
    if(renderer->owns_fonts){
        if(renderer->font!=NULL){
            lv_tiny_ttf_destroy(renderer->font);
            renderer->font=NULL;
        }
        if(renderer->font_translation!=NULL){
            lv_tiny_ttf_destroy(renderer->font_translation);
            renderer->font_translation=NULL;
        }
    }
    renderer->owns_fonts=false;
}    

void lyrics_renderer_clean(lyrics_renderer_t *renderer){
    if(renderer==NULL){
        return;
    }
    for(size_t i=0;i<renderer->count;i++){
        free(renderer->lines[i].main.data);
        free(renderer->lines[i].main.char_x);
        free(renderer->lines[i].translation.data);
        free(renderer->lines[i].translation.char_x);
    }
    free(renderer->lines);
    renderer->lines=NULL;
    renderer->count=0;

    free(renderer->job_done);
    renderer->job_done=NULL;
    renderer->job_doc=NULL;
    renderer->job_left=0;
    renderer->job_ok=0;
}

void lyrics_renderer_destroy(lyrics_renderer_t *renderer){
    if(renderer==NULL){
        return;
    }
    lyrics_renderer_stop_job(renderer);
    lyrics_renderer_clean(renderer);
    free_fonts(renderer);
    if(renderer->lock!=NULL){
        vSemaphoreDelete(renderer->lock);
        renderer->lock=NULL;
    }
    free(renderer);
}

#define LYRICS_WORKER_STACK (12*1024)
#define LYRICS_WORKER_PRIO 2
#define LYRICS_WORKER_CORE 0

static TaskHandle_t g_worker_task;
static SemaphoreHandle_t g_worker_start;
static SemaphoreHandle_t g_worker_stop;
static lyrics_renderer_t *g_worker_renderer;

static void lyrics_render_worker_task(void *arg){
    (void)arg;

    for(;;){
        xSemaphoreTake(g_worker_start,portMAX_DELAY);

        lyrics_renderer_t *r=g_worker_renderer;
        if(r==NULL){
            continue;
        }

        int64_t t0=esp_timer_get_time();
        size_t done=0;
        bool aborted=false;

        for(;;){
            if(r->job_abort){
                aborted=true;
                break;
            }

            int best=-1;
            int count=0;
            int focus=0;

            xSemaphoreTake(r->lock,portMAX_DELAY);
            if(r->job_left==0){
                xSemaphoreGive(r->lock);
                break;
            }
            count=(int)r->count;
            focus=r->job_focus;
            if(focus<0){
                focus=0;
            }
            if(focus>=count){
                focus=count-1;
            }
            int best_dist=0x7FFFFFFF;
            for(int i=0;i<count;i++){
                if(r->job_done[i]){
                    continue;
                }
                int d=i-focus;
                if(d<0){
                    d=-d;
                }
                if(d<best_dist){
                    best_dist=d;
                    best=i;
                }
            }
            xSemaphoreGive(r->lock);

            if(best<0){
                break;
            }
            if(r->job_abort){
                aborted=true;
                break;
            }

            line_bitmap_t main_bmp;
            line_bitmap_t trans_bmp;
            memset(&main_bmp,0,sizeof(main_bmp));
            memset(&trans_bmp,0,sizeof(trans_bmp));

            const char *text=r->job_doc->lines[best].text;
            const char *trans=r->job_doc->lines[best].translation;
            bool has_trans=(trans!=NULL && trans[0]!='\0');

            int64_t t_line=esp_timer_get_time();

            esp_err_t err=ESP_FAIL;
            if(r->font!=NULL){
                err=render_text(r->font,text,&r->style,&main_bmp);
            }
            if(has_trans && r->font_translation!=NULL){
                render_text(r->font_translation,trans,&r->style,&trans_bmp);
            }

            xSemaphoreTake(r->lock,portMAX_DELAY);
            if(r->job_abort){
                xSemaphoreGive(r->lock);
                free(main_bmp.data);
                free(main_bmp.char_x);
                free(trans_bmp.data);
                free(trans_bmp.char_x);
                aborted=true;
                break;
            }

            r->lines[best].main=main_bmp;
            r->lines[best].translation=trans_bmp;
            r->job_done[best]=1;
            r->job_left--;
            if(err==ESP_OK){
                r->job_ok++;
            }
            done++;
            bool finished=(r->job_left==0);
            size_t left_after=r->job_left;
            xSemaphoreGive(r->lock);

            ESP_LOGI(TAG,"PERF worker line=%d ms=%d done=%u left=%u",
                     best,(int)((esp_timer_get_time()-t_line)/1000),
                     (unsigned)done,(unsigned)left_after);

            vTaskDelay(pdMS_TO_TICKS(10));

            if(finished){
                break;
            }
        }

        size_t left=0;
        xSemaphoreTake(r->lock,portMAX_DELAY);
        left=r->job_left;
        r->job_active=false;
        xSemaphoreGive(r->lock);

        int elapsed=(int)((esp_timer_get_time()-t0)/1000);
        ESP_LOGI(TAG,"PERF worker done=%u left=%u abort=%d ms=%d",
                 (unsigned)done,(unsigned)left,(int)aborted,elapsed);

        xSemaphoreGive(g_worker_stop);
    }
}

esp_err_t lyrics_render_worker_init(void){
    if(g_worker_task!=NULL){
        return ESP_OK;
    }

    g_worker_start=xSemaphoreCreateBinary();
    g_worker_stop=xSemaphoreCreateBinary();
    if(g_worker_start==NULL || g_worker_stop==NULL){
        if(g_worker_start!=NULL){
            vSemaphoreDelete(g_worker_start);
            g_worker_start=NULL;
        }
        if(g_worker_stop!=NULL){
            vSemaphoreDelete(g_worker_stop);
            g_worker_stop=NULL;
        }
        return ESP_ERR_NO_MEM;
    }

    BaseType_t ret=xTaskCreatePinnedToCore(lyrics_render_worker_task,"lyrics_render",
                                           LYRICS_WORKER_STACK,NULL,
                                           LYRICS_WORKER_PRIO,&g_worker_task,
                                           LYRICS_WORKER_CORE);
    if(ret!=pdPASS){
        vSemaphoreDelete(g_worker_start);
        vSemaphoreDelete(g_worker_stop);
        g_worker_start=NULL;
        g_worker_stop=NULL;
        g_worker_task=NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void lyrics_renderer_set_focus(lyrics_renderer_t *renderer,int focus_index){
    if(renderer==NULL){
        return;
    }
    renderer->job_focus=focus_index;
}

void lyrics_renderer_stop_job(lyrics_renderer_t *renderer){
    if(renderer==NULL || renderer->lock==NULL){
        return;
    }

    xSemaphoreTake(renderer->lock,portMAX_DELAY);
    bool active=renderer->job_active;
    renderer->job_abort=true;
    xSemaphoreGive(renderer->lock);

    if(g_worker_stop!=NULL){
        if(active){
            xSemaphoreTake(g_worker_stop,portMAX_DELAY);
        }else{
            xSemaphoreTake(g_worker_stop,0);
        }
    }

    g_worker_renderer=NULL;
}

void lyrics_renderer_start_job(lyrics_renderer_t *renderer,int focus_index){
    if(renderer==NULL){
        return;
    }
    if(lyrics_render_worker_init()!=ESP_OK){
        return;
    }

    lyrics_renderer_stop_job(renderer);

    xSemaphoreTake(renderer->lock,portMAX_DELAY);
    renderer->job_focus=focus_index;
    renderer->job_abort=false;
    renderer->job_active=true;
    xSemaphoreGive(renderer->lock);

    g_worker_renderer=renderer;
    xSemaphoreGive(g_worker_start);
}

esp_err_t lyrics_renderer_prepare(lyrics_renderer_t *renderer,const lyrics_doc_t *doc){
    if(renderer==NULL || doc==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    lyrics_renderer_clean(renderer);

    if(doc->count==0){
        return ESP_OK;
    }

    renderer->lines=(lyric_bitmap_t *)calloc(doc->count,sizeof(lyric_bitmap_t));
    if(renderer->lines==NULL){
        return ESP_ERR_NO_MEM;
    }
    renderer->count=doc->count;

    int64_t t0=esp_timer_get_time();
    size_t ok_count=0;
    size_t translation_count=0;

    for(size_t i=0;i<doc->count;i++){
        const lv_font_t *font=renderer->font;
        if(font==NULL){
            continue;
        }

        esp_err_t err=render_text(font,doc->lines[i].text,&renderer->style,
                                    &renderer->lines[i].main);
        if(err!=ESP_OK){
            ESP_LOGW(TAG,"render line %u failed: %s",(unsigned)i,esp_err_to_name(err));
            continue;
        }
        ok_count++;

        if(doc->lines[i].translation!=NULL && doc->lines[i].translation[0]!='\0'){
            const lv_font_t *translation_font=renderer->font_translation;
            if(translation_font!=NULL){
                err=render_text(translation_font,doc->lines[i].translation,
                                  &renderer->style,&renderer->lines[i].translation);
                if(err==ESP_OK){
                    translation_count++;
                }else{
                    ESP_LOGW(TAG,"render translation %u failed: %s",
                             (unsigned)i,esp_err_to_name(err));
                }
            }
        }
    }

    int64_t elapsed_ms=(esp_timer_get_time()-t0)/1000;
    ESP_LOGI(TAG,"prepared %u/%u lyric lines (%u translations) in %d ms",
             (unsigned)ok_count,(unsigned)doc->count,
             (unsigned)translation_count,(int)elapsed_ms);
    return (ok_count > 0) ? ESP_OK : ESP_FAIL;
}

esp_err_t lyrics_renderer_prepare_begin(lyrics_renderer_t *renderer,const lyrics_doc_t *doc){
    if(renderer==NULL || doc==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    lyrics_renderer_clean(renderer);
    renderer->job_doc=doc;

    if(doc->count==0){
        return ESP_OK;
    }

    renderer->lines=(lyric_bitmap_t *)calloc(doc->count,sizeof(lyric_bitmap_t));
    if(renderer->lines==NULL){
        lyrics_renderer_clean(renderer);
        return ESP_ERR_NO_MEM;
    }
    renderer->count=doc->count;

    renderer->job_done=(uint8_t *)calloc(doc->count,1);
    if(renderer->job_done==NULL){
        lyrics_renderer_clean(renderer);
        return ESP_ERR_NO_MEM;
    }
    renderer->job_left=doc->count;
    renderer->job_ok=0;

    return ESP_OK;
}

esp_err_t lyrics_renderer_prepare_step(lyrics_renderer_t *renderer,int focus_index,int max_lines){
    if(renderer==NULL || renderer->job_doc==NULL || renderer->job_done==NULL){
        return ESP_ERR_INVALID_STATE;
    }
    if(renderer->job_left==0){
        return ESP_OK;
    }
    if(max_lines<1){
        max_lines=1;
    }

    int count=(int)renderer->count;
    if(focus_index<0){
        focus_index=0;
    }
    if(focus_index>=count){
        focus_index=count-1;
    }

    for(int done=0;done<max_lines && renderer->job_left>0;done++){
        int best=-1;
        int best_dist=0x7FFFFFFF;
        for(int i=0;i<count;i++){
            if(renderer->job_done[i]){
                continue;
            }
            int d=i-focus_index;
            if(d<0){
                d=-d;
            }
            if(d<best_dist){
                best_dist=d;
                best=i;
            }
        }
        if(best<0){
            break;
        }

        renderer->job_done[best]=1;
        renderer->job_left--;

        const lyrics_doc_t *doc=renderer->job_doc;
        if(renderer->font!=NULL){
            if(render_text(renderer->font,doc->lines[best].text,&renderer->style,
                           &renderer->lines[best].main)==ESP_OK){
                renderer->job_ok++;
            }
        }
        if(doc->lines[best].translation!=NULL && doc->lines[best].translation[0]!='\0' &&
           renderer->font_translation!=NULL){
            render_text(renderer->font_translation,doc->lines[best].translation,
                        &renderer->style,&renderer->lines[best].translation);
        }
    }

    if(renderer->job_left==0){
        ESP_LOGI(TAG,"lyrics prepared %u lines",(unsigned)renderer->job_ok);
    }
    return ESP_OK;
}

bool lyrics_renderer_prepare_done(const lyrics_renderer_t *renderer){
    if(renderer==NULL || renderer->lock==NULL){
        return true;
    }
    SemaphoreHandle_t lock=(SemaphoreHandle_t)renderer->lock;
    xSemaphoreTake(lock,portMAX_DELAY);
    bool done=(renderer->job_doc==NULL || renderer->job_left==0);
    xSemaphoreGive(lock);
    return done;
}

bool lyrics_renderer_line_attempted(const lyrics_renderer_t *renderer,int index){
    if(renderer==NULL || index<0 || (size_t)index>=renderer->count ||
       renderer->lines==NULL || renderer->lock==NULL){
        return false;
    }
    SemaphoreHandle_t lock=(SemaphoreHandle_t)renderer->lock;
    xSemaphoreTake(lock,portMAX_DELAY);
    bool done=(renderer->job_done==NULL) ? true : (renderer->job_done[index]!=0);
    xSemaphoreGive(lock);
    return done;
}

bool lyrics_renderer_line_rendered(const lyrics_renderer_t *renderer,int index){
    if(renderer==NULL || index<0 || (size_t)index>=renderer->count ||
       renderer->lines==NULL || renderer->lock==NULL){
        return false;
    }
    SemaphoreHandle_t lock=(SemaphoreHandle_t)renderer->lock;
    xSemaphoreTake(lock,portMAX_DELAY);
    bool done=(renderer->lines[index].main.data!=NULL);
    xSemaphoreGive(lock);
    return done;
}

int lyrics_renderer_line_count(const lyrics_renderer_t *renderer){
    return (renderer == NULL) ? 0 : (int)renderer->count;
}

static const line_bitmap_t *line_at(const lyrics_renderer_t *renderer,int index,
                                    bool translation){
    if(renderer==NULL || index<0 || (size_t)index>=renderer->count){
        return NULL;
    }
    return translation ? &renderer->lines[index].translation : &renderer->lines[index].main;
}

const lv_img_dsc_t *lyrics_renderer_line_img(const lyrics_renderer_t *renderer,int index,
                                             bool translation){
    if(renderer==NULL || renderer->lock==NULL){
        return NULL;
    }
    SemaphoreHandle_t lock=(SemaphoreHandle_t)renderer->lock;
    xSemaphoreTake(lock,portMAX_DELAY);
    const line_bitmap_t *line=line_at(renderer,index,translation);
    const lv_img_dsc_t *img=(line==NULL) ? NULL : &line->img;
    xSemaphoreGive(lock);
    return img;
}

lv_coord_t lyrics_renderer_line_width(const lyrics_renderer_t *renderer,int index,
                                      bool translation){
    if(renderer==NULL || renderer->lock==NULL){
        return 0;
    }
    SemaphoreHandle_t lock=(SemaphoreHandle_t)renderer->lock;
    xSemaphoreTake(lock,portMAX_DELAY);
    const line_bitmap_t *line=line_at(renderer,index,translation);
    lv_coord_t value=(line==NULL) ? 0 : line->w;
    xSemaphoreGive(lock);
    return value;
}

lv_coord_t lyrics_renderer_line_height(const lyrics_renderer_t *renderer,int index,
                                       bool translation){
    if(renderer==NULL || renderer->lock==NULL){
        return 0;
    }
    SemaphoreHandle_t lock=(SemaphoreHandle_t)renderer->lock;
    xSemaphoreTake(lock,portMAX_DELAY);
    const line_bitmap_t *line=line_at(renderer,index,translation);
    lv_coord_t value=(line==NULL) ? 0 : line->h;
    xSemaphoreGive(lock);
    return value;
}

lv_coord_t lyrics_renderer_line_offset_x(const lyrics_renderer_t *renderer,int index,
                                         bool translation,uint32_t progress_permille){
    if(renderer==NULL || renderer->lock==NULL){
        return 0;
    }

    SemaphoreHandle_t lock=(SemaphoreHandle_t)renderer->lock;
    xSemaphoreTake(lock,portMAX_DELAY);

    const line_bitmap_t *line=line_at(renderer,index,translation);
    lv_coord_t result=0;

    if(line!=NULL && line->char_count>0 && line->char_x!=NULL && line->w>0){
        uint32_t p=(progress_permille>1000) ? 1000 : progress_permille;
        if(p>=1000){
            result=line->w;
        }else if(p>0){
            uint32_t scaled=p*(uint32_t)line->char_count;
            uint32_t idx=scaled/1000u;
            uint32_t frac=scaled%1000u;
            if(idx>=line->char_count){
                result=line->w;
            }else{
                int32_t x0=line->char_x[idx];
                int32_t x1=line->char_x[idx+1];
                int32_t x=x0+(int32_t)(((int64_t)(x1-x0)*frac)/1000);
                result=(lv_coord_t)clamp_i32(x,0,line->w);
            }
        }
    }

    xSemaphoreGive(lock);
    return result;
}

bool lyrics_renderer_line_has_translation(const lyrics_renderer_t *renderer,int index){
    if(renderer!=NULL && renderer->job_doc!=NULL && index>=0 &&
       (size_t)index<renderer->count){
        const char *text=renderer->job_doc->lines[index].translation;
        return (text!=NULL && text[0]!='\0');
    }
    const line_bitmap_t *line=line_at(renderer,index,true);
    return (line!=NULL && line->char_count>0 && line->w>0 && line->h>0);
}

lv_coord_t lyrics_renderer_main_line_height(const lyrics_renderer_t *renderer){
    if(renderer==NULL || renderer->font==NULL){
        return 0;
    }
    return (renderer->font->line_height>0) ? renderer->font->line_height
                                           : renderer->style.font_size;
}

lv_coord_t lyrics_renderer_translation_line_height(const lyrics_renderer_t *renderer){
    if(renderer==NULL){
        return 0;
    }
    if(renderer->font_translation!=NULL && renderer->font_translation->line_height>0){
        return renderer->font_translation->line_height;
    }
    return renderer->style.translation_font_size;
}

lv_coord_t lyrics_renderer_estimate_width(const lyrics_renderer_t *renderer,
                                          const char *text,bool translation){
    if(renderer==NULL || text==NULL){
        return 0;
    }

    int32_t size=translation ? renderer->style.translation_font_size
                             : renderer->style.font_size;
    if(size<=0){
        size=16;
    }

    int32_t w=0;
    uint32_t i=0;
    while(text[i]!='\0'){
        uint32_t letter=_lv_txt_encoded_next(text,&i);
        if(letter<0x80){
            w+=size/2;
        }else{
            w+=size;
        }
    }

    if(w<=0){
        w=1;
    }
    if(w>renderer->style.max_render_width){
        w=renderer->style.max_render_width;
    }
    return (lv_coord_t)w;
}

lv_coord_t lyrics_renderer_translation_gap(const lyrics_renderer_t *renderer){
    return (renderer==NULL) ? 0 : renderer->style.translation_gap;
}

const lyrics_style_t *lyrics_renderer_style(const lyrics_renderer_t *renderer){
    return (renderer==NULL) ? NULL : &renderer->style;
}
