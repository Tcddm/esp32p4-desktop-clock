#include "ui_fonts.h"

#include "esp_log.h"

static const char *TAG="UI_FONTS";

#define UI_FONT_SMALL_SIZE 16
#define UI_FONT_DATE_SIZE 24
#define UI_FONT_TIME_SIZE 64

#define UI_FONT_SMALL_CACHE (64*1024)
#define UI_FONT_DATE_CACHE (256*1024)
#define UI_FONT_TIME_CACHE (128*1024)

static ui_font_t *g_fonts[UI_FONT_COUNT];
static bool g_inited;

static const lv_coord_t g_sizes[UI_FONT_COUNT]={
    UI_FONT_SMALL_SIZE,
    UI_FONT_DATE_SIZE,
    UI_FONT_TIME_SIZE,
};

static const size_t g_caches[UI_FONT_COUNT]={
    UI_FONT_SMALL_CACHE,
    UI_FONT_DATE_CACHE,
    UI_FONT_TIME_CACHE,
};

bool ui_fonts_init(const uint8_t *ttf_data,size_t ttf_size){
    if(g_inited){
        return true;
    }
    if(ttf_data==NULL || ttf_size==0){
        return false;
    }

    for(size_t i=0;i<UI_FONT_COUNT;i++){
        g_fonts[i]=ui_font_create(ttf_data,ttf_size,g_sizes[i],g_caches[i]);
        if(g_fonts[i]==NULL){
            for(size_t j=0;j<i;j++){
                ui_font_destroy(g_fonts[j]);
                g_fonts[j]=NULL;
            }
            return false;
        }
    }

    ui_font_prewarm(g_fonts[UI_FONT_TIME],"0123456789:- ");
    ui_font_prewarm(g_fonts[UI_FONT_DATE],"0123456789- ");
    ui_font_prewarm(g_fonts[UI_FONT_SMALL],
                    "0123456789- TinyTTF readyThemeLyrics"
                    "周日周一周二周三周四周五周六");

    g_inited=true;
    ESP_LOGI(TAG,"UI fonts ready");
    return true;
}

const lv_font_t *ui_fonts_lv_font(ui_font_id_t id){
    if((int)id<0 || (int)id>=UI_FONT_COUNT){
        return NULL;
    }
    return ui_font_lv_font(g_fonts[id]);
}

ui_font_t *ui_fonts_font(ui_font_id_t id){
    if((int)id<0 || (int)id>=UI_FONT_COUNT){
        return NULL;
    }
    return g_fonts[id];
}

void ui_fonts_prewarm(ui_font_id_t id,const char *text){
    if((int)id<0 || (int)id>=UI_FONT_COUNT){
        return;
    }
    ui_font_prewarm(g_fonts[id],text);
}
