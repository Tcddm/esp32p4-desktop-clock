#include "music_theme.h"
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG="MUSIC_THEME";

#define BIN_SHIFT 4 //颜色分桶粒度，每16一档，越小越精细
#define BIN_COUNT (256 >> BIN_SHIFT)
#define BIN_IDX(r,g,b)  (((size_t)(r)*BIN_COUNT+(size_t)(g))*BIN_COUNT+(size_t)(b))
#define MIN(a,b) ((a)<(b) ? (a) : (b))

typedef struct {
    uint32_t r,g,b;
    uint32_t cnt;
} color_bin_t;

static uint8_t calc_luma(uint8_t r,uint8_t g,uint8_t b){
    return (uint8_t)(0.299f*r+0.587f*g+0.114f*b);
}

static void rgb565_to_rgb888(uint16_t c,uint8_t *r,uint8_t *g,uint8_t *b){
    *r=(((c >> 11) & 0x1F) << 3) | (((c >> 11) & 0x1F) >> 2);
    *g=(((c >> 5) & 0x3F) << 2) | (((c >> 5) & 0x3F) >> 4);
    *b=((c & 0x1F) << 3) | ((c & 0x1F) >> 2);
}

static void theme_generate_from_accent(uint32_t accent_rgb,music_theme_t *out){
    out->accent=accent_rgb;

    uint8_t r=(accent_rgb >> 16) & 0xFF;
    uint8_t g=(accent_rgb >> 8) & 0xFF;
    uint8_t b=accent_rgb & 0xFF;
    uint8_t luma=calc_luma(r,g,b);

    //highlight：提亮
    uint8_t hr=MIN(r+40,255);
    uint8_t hg=MIN(g+40,255);
    uint8_t hb=MIN(b+40,255);
    out->highlight=(hr << 16) | (hg << 8) | hb;

    if(luma>140){
        //主题色亮，深色文字
        out->bg=0x08080c;
        out->normal=0x18181c;
        out->dim=0x444448;
    }else{
        //主题色暗，浅色文字
        out->bg=0x0b1020;
        out->normal=0xffffff;
        out->dim=0x90a4ae;
    }
}

static uint32_t cover_calc_most_freq_rgb565(const cover_image_t *cover){
    if(!cover || !cover->img.data || cover->width==0 || cover->height==0){
        return 0xffd166;
    }
        
    size_t bytes=(size_t)BIN_COUNT*BIN_COUNT*BIN_COUNT*sizeof(color_bin_t);
    color_bin_t *bins=(color_bin_t *)heap_caps_malloc(
        bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(bins==NULL){
        bins=(color_bin_t *)heap_caps_malloc(bytes,MALLOC_CAP_8BIT);
    }
    if(bins==NULL){
        return 0xffd166;
    }
    memset(bins,0,bytes);

    const uint16_t *p16=(const uint16_t *)cover->img.data;
    size_t total_pixel=(size_t)cover->width*cover->height;

    //跳采，每4像素采1个
    const size_t step=4;
    for(size_t i=0;i<total_pixel;i+=step){
        uint16_t c565=p16[i];
        uint8_t r,g,b;
        rgb565_to_rgb888(c565,&r,&g,&b);

        //分桶，相近色合并
        uint8_t br=r >> BIN_SHIFT;
        uint8_t bg=g >> BIN_SHIFT;
        uint8_t bb=b >> BIN_SHIFT;
        bins[BIN_IDX(br,bg,bb)].r+=r;
        bins[BIN_IDX(br,bg,bb)].g+=g;
        bins[BIN_IDX(br,bg,bb)].b+=b;
        bins[BIN_IDX(br,bg,bb)].cnt++;
    }

    //找出频次最高，亮度适中的桶，跳过太黑/太白
    uint32_t best_cnt=0;
    uint8_t best_r=0,best_g=0,best_b=0;

    for(int sr=0;sr<BIN_COUNT;sr++){
        for(int sg=0;sg<BIN_COUNT;sg++){
            for(int sb=0;sb<BIN_COUNT;sb++){
                color_bin_t *bin=&bins[BIN_IDX(sr,sg,sb)];
                if(bin->cnt==0){
                    continue;
                }

                uint8_t ar=bin->r/bin->cnt;
                uint8_t ag=bin->g/bin->cnt;
                uint8_t ab=bin->b/bin->cnt;
                uint8_t lu=calc_luma(ar,ag,ab);

                //过滤死黑，死白噪点，只选中等亮度的颜色作为主题色
                if(lu<30 || lu>220){
                    continue;
                }

                if(bin->cnt > best_cnt){
                    best_cnt=bin->cnt;
                    best_r=ar;
                    best_g=ag;
                    best_b=ab;
                }
            }
        }
    }

    free(bins);
    //没找到合适颜色，回退
    if(best_cnt==0){
        return 0xffd166;
    }
    return ((uint32_t)best_r << 16) | ((uint32_t)best_g << 8) | best_b;
}

void music_theme_default(music_theme_t *out){
    if(out==NULL){
        return;
    }
    out->accent=0xffd166;
    out->highlight=0xffdd88;
    out->dim=0x90a4ae;
    out->normal=0xffffff;
    out->bg=0x0b1020;
}

esp_err_t music_theme_from_cover(const uint8_t *data,size_t size,music_theme_t *out){
    if(out==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    if(data==NULL || size==0){
        music_theme_default(out);
        return ESP_OK;
    }
    int64_t t0=esp_timer_get_time();

    cover_image_t img={0};
    esp_err_t err=cover_decode_image(data,size,&img);
    if(err!=ESP_OK){
        music_theme_default(out);
        return ESP_OK;
    }
    int64_t t1=esp_timer_get_time();

    uint32_t accent=cover_calc_most_freq_rgb565(&img);
    theme_generate_from_accent(accent,out);
    cover_image_free(&img);

    int64_t t2=esp_timer_get_time();
    ESP_LOGI(TAG,"PERF decode=%d ms color=%d ms",
             (int)((t1-t0)/1000),(int)((t2-t1)/1000));
    return ESP_OK;
}