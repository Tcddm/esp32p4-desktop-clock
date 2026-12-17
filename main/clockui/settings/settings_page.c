#include "settings_page.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "clockui/font/ui_fonts.h"
#include "clockui/settings/settings.h"
#include "clockui/settings/wifi/wifi_ui.h"
#include "clockui/theme/ui_theme.h"
#include "esp_log.h"

#include "freertos/FreeRTOS.h"

static const char *TAG="SETTINGS_PAGE";

#define PAGE_W 480
#define PAGE_H 320
#define HEADER_H 40
#define SIDEBAR_W 132
#define ROW_H 44
#define CATEGORY_MAX 8
#define ROW_MAX 32
#define SYNC_MS 50

typedef struct{
    settings_key_t key;
    const char *label;
} settings_item_t;

typedef struct{
    const char *name;
    const settings_item_t *items;
    size_t count;
    void (*build)(lv_obj_t *parent);
} settings_category_t;

static const settings_item_t g_net_items[]={
    {SET_KEY_WIFI_AUTO,"自动连接"}
};

static const settings_item_t g_display_items[]={
    {SET_KEY_BRIGHTNESS,"亮度"}
};

static const settings_item_t g_audio_items[]={
    {SET_KEY_VOLUME,"音量"},
    {SET_KEY_MUTE,"静音"}
};

static const settings_category_t g_categories[]={
    {"网络",g_net_items,sizeof(g_net_items)/sizeof(g_net_items[0]),wifi_ui_build},
    {"显示",g_display_items,sizeof(g_display_items)/sizeof(g_display_items[0]),NULL},
    {"声音",g_audio_items,sizeof(g_audio_items)/sizeof(g_audio_items[0]),NULL}
};

typedef struct{
    settings_key_t key;
    lv_obj_t *slider;
    lv_obj_t *value;
    lv_obj_t *sw;
} settings_row_ctx_t;

typedef struct{
    lv_obj_t *screen;
    lv_obj_t *back_screen;
    lv_obj_t *sidebar;
    lv_obj_t *content;
    lv_obj_t *title;
    lv_obj_t *category_btn[CATEGORY_MAX];
    settings_row_ctx_t rows[ROW_MAX];
    size_t row_count;
    lv_timer_t *sync_timer;
    int category;
} settings_page_ctx_t;

static settings_page_ctx_t g_page;

static portMUX_TYPE g_pending_lock=portMUX_INITIALIZER_UNLOCKED;
static bool g_pending[SET_KEY_COUNT];

static void settings_category_cb(lv_event_t *e);
static void settings_slider_cb(lv_event_t *e);
static void settings_switch_cb(lv_event_t *e);
static void settings_back_cb(lv_event_t *e);
static void settings_page_delete_cb(lv_event_t *e);
static void settings_page_listener(settings_key_t key,uint16_t value,
                                   void *user_data);
static void settings_page_sync_cb(lv_timer_t *timer);
static void settings_page_theme_cb(void *user_data);
static void settings_page_apply_accent(void);

static lv_obj_t *settings_label_create(lv_obj_t *parent,const char *text,
                                       ui_font_id_t font_id,lv_color_t color){
    lv_obj_t *label=lv_label_create(parent);
    lv_label_set_text(label,text);
    lv_obj_set_style_text_color(label,color,0);
    const lv_font_t *font=ui_fonts_lv_font(font_id);
    if(font!=NULL){
        lv_obj_set_style_text_font(label,font,0);
    }
    return label;
}

static void settings_page_clear_pending(void){
    portENTER_CRITICAL(&g_pending_lock);
    memset(g_pending,0,sizeof(g_pending));
    portEXIT_CRITICAL(&g_pending_lock);
}

static void settings_page_listener(settings_key_t key,uint16_t value,
                                   void *user_data){
    (void)value;
    (void)user_data;

    if((int)key<0 || (int)key>=SET_KEY_COUNT){
        return;
    }

    portENTER_CRITICAL(&g_pending_lock);
    g_pending[key]=true;
    portEXIT_CRITICAL(&g_pending_lock);
}

static void settings_page_sync_cb(lv_timer_t *timer){
    (void)timer;

    bool pending[SET_KEY_COUNT];
    portENTER_CRITICAL(&g_pending_lock);
    memcpy(pending,g_pending,sizeof(pending));
    memset(g_pending,0,sizeof(g_pending));
    portEXIT_CRITICAL(&g_pending_lock);

    for(size_t i=0;i<g_page.row_count;i++){
        settings_row_ctx_t *row=&g_page.rows[i];
        if(!pending[row->key]){
            continue;
        }

        uint16_t value=settings_get(row->key);
        if(row->slider!=NULL){
            if(lv_slider_get_value(row->slider)!=(int32_t)value){
                lv_slider_set_value(row->slider,(int32_t)value,LV_ANIM_OFF);
                if(row->value!=NULL){
                    settings_meta_t meta;
                    if(settings_get_meta(row->key,&meta)){
                        lv_label_set_text_fmt(row->value,"%u%s",(unsigned)value,
                                              meta.unit ? meta.unit : "");
                    }
                }
            }
        }else if(row->sw!=NULL){
            bool checked=lv_obj_has_state(row->sw,LV_STATE_CHECKED);
            if(checked!=(value!=0)){
                if(value!=0){
                    lv_obj_add_state(row->sw,LV_STATE_CHECKED);
                }else{
                    lv_obj_clear_state(row->sw,LV_STATE_CHECKED);
                }
            }
        }
    }
}

static void settings_page_prewarm(void){
    ui_fonts_prewarm(UI_FONT_DATE,"设置返回");
    ui_fonts_prewarm(UI_FONT_SMALL,"设置返回%");

    size_t count=sizeof(g_categories)/sizeof(g_categories[0]);
    for(size_t i=0;i<count;i++){
        ui_fonts_prewarm(UI_FONT_DATE,g_categories[i].name);
        for(size_t j=0;j<g_categories[i].count;j++){
            ui_fonts_prewarm(UI_FONT_SMALL,g_categories[i].items[j].label);
        }
    }
}

static void settings_page_apply_category_style(int selected){
    size_t count=sizeof(g_categories)/sizeof(g_categories[0]);
    if(count>CATEGORY_MAX){
        count=CATEGORY_MAX;
    }

    for(size_t i=0;i<count;i++){
        lv_obj_t *btn=g_page.category_btn[i];
        if(btn==NULL){
            continue;
        }
        bool on=((int)i==selected);
        lv_obj_set_style_bg_color(btn,
                                  ui_theme_color(on ? UI_COLOR_SURFACE_HIGH
                                                    : UI_COLOR_SURFACE),0);
        lv_obj_t *label=lv_obj_get_child(btn,0);
        if(label!=NULL){
            lv_obj_set_style_text_color(label,
                                        ui_theme_color(on ? UI_COLOR_ACCENT
                                                          : UI_COLOR_TEXT_DIM),0);
        }
    }
}

static void settings_page_build_content(int index){
    if(g_page.content==NULL){
        return;
    }

    lv_obj_clean(g_page.content);
    g_page.row_count=0;

    size_t count=sizeof(g_categories)/sizeof(g_categories[0]);
    if(index<0 || (size_t)index>=count){
        return;
    }

    const settings_category_t *category=&g_categories[index];
    if(category->build!=NULL){
        category->build(g_page.content);
    }
    for(size_t i=0;i<category->count;i++){
        const settings_item_t *item=&category->items[i];
        settings_meta_t meta;
        if(!settings_get_meta(item->key,&meta)){
            continue;
        }

        lv_obj_t *row=lv_obj_create(g_page.content);
        lv_obj_remove_style_all(row);
        lv_obj_clear_flag(row,LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(row,LV_PCT(100),ROW_H);
        lv_obj_set_flex_flow(row,LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row,LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row,8,0);

        lv_obj_t *label=settings_label_create(row,item->label,
                                              UI_FONT_SMALL,
                                              ui_theme_color(UI_COLOR_TEXT_DIM));
        lv_label_set_long_mode(label,LV_LABEL_LONG_DOT);
        lv_obj_set_width(label,76);

        if(meta.type==SET_TYPE_BOOL){
            lv_obj_set_flex_grow(label,1);

            lv_obj_t *sw=lv_switch_create(row);
            lv_obj_set_size(sw,52,26);
            lv_obj_set_style_bg_color(sw,ui_theme_color(UI_COLOR_TRACK),
                                      LV_PART_MAIN);
            lv_obj_set_style_bg_color(sw,ui_theme_color(UI_COLOR_ACCENT),
                                      LV_PART_INDICATOR|LV_STATE_CHECKED);
            if(settings_get(item->key)!=0){
                lv_obj_add_state(sw,LV_STATE_CHECKED);
            }
            lv_obj_add_event_cb(sw,settings_switch_cb,LV_EVENT_VALUE_CHANGED,
                                (void *)(uintptr_t)item->key);

            if(g_page.row_count<ROW_MAX){
                settings_row_ctx_t *row_ctx=&g_page.rows[g_page.row_count++];
                row_ctx->key=item->key;
                row_ctx->slider=NULL;
                row_ctx->value=NULL;
                row_ctx->sw=sw;
            }
        }else{
            lv_obj_t *slider=lv_slider_create(row);
            lv_obj_set_width(slider,0);
            lv_obj_set_flex_grow(slider,1);
            lv_obj_set_height(slider,8);
            lv_slider_set_range(slider,meta.min,meta.max);
            lv_slider_set_value(slider,(int32_t)settings_get(item->key),LV_ANIM_OFF);
            lv_obj_set_style_bg_color(slider,ui_theme_color(UI_COLOR_TRACK),
                                      LV_PART_MAIN);
            lv_obj_set_style_bg_color(slider,ui_theme_color(UI_COLOR_ACCENT),
                                      LV_PART_INDICATOR);
            lv_obj_set_style_bg_color(slider,ui_theme_color(UI_COLOR_ACCENT),
                                      LV_PART_KNOB);
            lv_obj_set_style_pad_left(slider,10,LV_PART_MAIN);
            lv_obj_set_style_pad_right(slider,10,LV_PART_MAIN);
            lv_obj_add_event_cb(slider,settings_slider_cb,LV_EVENT_VALUE_CHANGED,
                                (void *)(uintptr_t)item->key);
            lv_obj_add_event_cb(slider,settings_slider_cb,LV_EVENT_RELEASED,
                                (void *)(uintptr_t)item->key);
            lv_obj_add_event_cb(slider,settings_slider_cb,LV_EVENT_PRESS_LOST,
                                (void *)(uintptr_t)item->key);

            lv_obj_t *value=settings_label_create(row,"",
                                                  UI_FONT_SMALL,
                                                  ui_theme_color(UI_COLOR_TEXT_MUTED));
            lv_obj_set_width(value,52);
            lv_obj_set_style_text_align(value,LV_TEXT_ALIGN_RIGHT,0);
            lv_label_set_text_fmt(value,"%u%s",(unsigned)settings_get(item->key),
                                  meta.unit ? meta.unit : "");

            if(g_page.row_count<ROW_MAX){
                settings_row_ctx_t *row_ctx=&g_page.rows[g_page.row_count++];
                row_ctx->key=item->key;
                row_ctx->slider=slider;
                row_ctx->value=value;
                row_ctx->sw=NULL;
            }
        }
    }

    lv_obj_scroll_to_y(g_page.content,0,LV_ANIM_OFF);
}

static void settings_page_apply_accent(void){
    if(g_page.screen==NULL){
        return;
    }

    settings_page_apply_category_style(g_page.category);
    for(size_t i=0;i<g_page.row_count;i++){
        settings_row_ctx_t *row=&g_page.rows[i];
        if(row->slider!=NULL){
            lv_obj_set_style_bg_color(row->slider,ui_theme_color(UI_COLOR_ACCENT),
                                      LV_PART_INDICATOR);
            lv_obj_set_style_bg_color(row->slider,ui_theme_color(UI_COLOR_ACCENT),
                                      LV_PART_KNOB);
        }
        if(row->sw!=NULL){
            lv_obj_set_style_bg_color(row->sw,ui_theme_color(UI_COLOR_ACCENT),
                                      LV_PART_INDICATOR|LV_STATE_CHECKED);
        }
    }
}

static void settings_page_theme_cb(void *user_data){
    (void)user_data;
    settings_page_apply_accent();
}

static void settings_page_select(int index){
    size_t count=sizeof(g_categories)/sizeof(g_categories[0]);
    if(index<0 || (size_t)index>=count){
        index=0;
    }

    g_page.category=index;
    settings_page_apply_category_style(index);
    settings_page_build_content(index);
}

static void settings_page_build_sidebar(void){
    size_t count=sizeof(g_categories)/sizeof(g_categories[0]);
    if(count>CATEGORY_MAX){
        count=CATEGORY_MAX;
    }

    for(size_t i=0;i<count;i++){
        lv_obj_t *btn=lv_btn_create(g_page.sidebar);
        lv_obj_set_size(btn,LV_PCT(100),40);
        lv_obj_set_style_bg_color(btn,ui_theme_color(UI_COLOR_SURFACE),0);
        lv_obj_set_style_radius(btn,8,0);
        lv_obj_set_style_shadow_width(btn,0,0);

        lv_obj_t *label=settings_label_create(btn,g_categories[i].name,
                                              UI_FONT_DATE,
                                              ui_theme_color(UI_COLOR_TEXT_DIM));
        lv_obj_center(label);

        lv_obj_add_event_cb(btn,settings_category_cb,LV_EVENT_CLICKED,
                            (void *)(uintptr_t)i);
        g_page.category_btn[i]=btn;
    }
}

static void settings_category_cb(lv_event_t *e){
    int index=(int)(uintptr_t)lv_event_get_user_data(e);
    if(index==g_page.category){
        return;
    }
    settings_page_select(index);
}

static void settings_slider_cb(lv_event_t *e){
    lv_event_code_t code=lv_event_get_code(e);
    lv_obj_t *slider=lv_event_get_target(e);
    settings_key_t key=(settings_key_t)(uintptr_t)lv_event_get_user_data(e);
    uint16_t value=(uint16_t)lv_slider_get_value(slider);

    if(code==LV_EVENT_VALUE_CHANGED){
        settings_set(key,value,false);

        lv_obj_t *row=lv_obj_get_parent(slider);
        lv_obj_t *value_label=lv_obj_get_child(row,2);
        settings_meta_t meta;
        if(value_label!=NULL && settings_get_meta(key,&meta)){
            lv_label_set_text_fmt(value_label,"%u%s",(unsigned)value,
                                  meta.unit ? meta.unit : "");
        }
    }else{
        settings_set(key,value,true);
    }
}

static void settings_switch_cb(lv_event_t *e){
    lv_obj_t *sw=lv_event_get_target(e);
    settings_key_t key=(settings_key_t)(uintptr_t)lv_event_get_user_data(e);
    bool checked=lv_obj_has_state(sw,LV_STATE_CHECKED);
    settings_set(key,checked ? 1 : 0,true);
}

static void settings_back_cb(lv_event_t *e){
    (void)e;
    if(g_page.back_screen==NULL){
        return;
    }
    lv_scr_load_anim(g_page.back_screen,LV_SCR_LOAD_ANIM_MOVE_RIGHT,260,0,true);
}

static void settings_page_delete_cb(lv_event_t *e){
    (void)e;

    ui_theme_remove_listener(settings_page_theme_cb,NULL);
    settings_remove_listener(settings_page_listener,NULL);
    if(g_page.sync_timer!=NULL){
        lv_timer_del(g_page.sync_timer);
        g_page.sync_timer=NULL;
    }
    settings_page_clear_pending();

    memset(&g_page,0,sizeof(g_page));
    g_page.category=-1;
}

void settings_page_show(lv_obj_t *back_screen){
    if(g_page.screen!=NULL || back_screen==NULL){
        return;
    }

    memset(&g_page,0,sizeof(g_page));
    g_page.back_screen=back_screen;
    g_page.category=-1;

    settings_page_clear_pending();
    if(settings_add_listener(settings_page_listener,NULL)!=ESP_OK){
        ESP_LOGW(TAG,"listener add failed");
    }

    settings_page_prewarm();

    g_page.screen=lv_obj_create(NULL);
    lv_obj_set_style_bg_color(g_page.screen,
                              ui_theme_color(UI_COLOR_BG),0);
    lv_obj_set_style_bg_opa(g_page.screen,LV_OPA_COVER,0);
    lv_obj_clear_flag(g_page.screen,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(g_page.screen,settings_page_delete_cb,LV_EVENT_DELETE,NULL);

    lv_obj_t *back_btn=lv_btn_create(g_page.screen);
    lv_obj_set_size(back_btn,64,26);
    lv_obj_align(back_btn,LV_ALIGN_TOP_LEFT,8,12);
    lv_obj_set_style_bg_color(back_btn,
                              ui_theme_color(UI_COLOR_SURFACE_HIGH),0);
    lv_obj_set_style_radius(back_btn,8,0);
    lv_obj_set_style_shadow_width(back_btn,0,0);
    lv_obj_t *back_label=settings_label_create(back_btn,"返回",
                                               UI_FONT_SMALL,
                                               ui_theme_color(UI_COLOR_TEXT_DIM));
    lv_obj_center(back_label);
    lv_obj_add_event_cb(back_btn,settings_back_cb,LV_EVENT_CLICKED,NULL);

    g_page.title=settings_label_create(g_page.screen,"设置",
                                       UI_FONT_DATE,
                                       ui_theme_color(UI_COLOR_TEXT));
    lv_obj_align(g_page.title,LV_ALIGN_TOP_MID,0,6);

    g_page.sidebar=lv_obj_create(g_page.screen);
    lv_obj_remove_style_all(g_page.sidebar);
    lv_obj_set_pos(g_page.sidebar,0,HEADER_H);
    lv_obj_set_size(g_page.sidebar,SIDEBAR_W,PAGE_H-HEADER_H);
    lv_obj_set_style_bg_color(g_page.sidebar,
                              ui_theme_color(UI_COLOR_SURFACE_ALT),0);
    lv_obj_set_style_bg_opa(g_page.sidebar,LV_OPA_COVER,0);
    lv_obj_set_flex_flow(g_page.sidebar,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_page.sidebar,LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_all(g_page.sidebar,8,0);
    lv_obj_set_style_pad_row(g_page.sidebar,8,0);
    lv_obj_add_flag(g_page.sidebar,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(g_page.sidebar,LV_DIR_VER);

    g_page.content=lv_obj_create(g_page.screen);
    lv_obj_remove_style_all(g_page.content);
    lv_obj_set_pos(g_page.content,SIDEBAR_W,HEADER_H);
    lv_obj_set_size(g_page.content,PAGE_W-SIDEBAR_W,PAGE_H-HEADER_H);
    lv_obj_set_flex_flow(g_page.content,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_page.content,LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_all(g_page.content,10,0);
    lv_obj_set_style_pad_row(g_page.content,10,0);
    lv_obj_add_flag(g_page.content,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(g_page.content,LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_page.content,LV_SCROLLBAR_MODE_AUTO);

    settings_page_build_sidebar();
    settings_page_select(0);
    ui_theme_add_listener(settings_page_theme_cb,NULL);

    g_page.sync_timer=lv_timer_create(settings_page_sync_cb,SYNC_MS,NULL);
    if(g_page.sync_timer==NULL){
        ESP_LOGW(TAG,"sync timer create failed");
    }

    lv_scr_load_anim(g_page.screen,LV_SCR_LOAD_ANIM_MOVE_LEFT,260,0,false);
}

bool settings_page_is_open(void){
    return g_page.screen!=NULL;
}
