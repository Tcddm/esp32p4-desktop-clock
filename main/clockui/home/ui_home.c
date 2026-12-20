#include "ui_home.h"

#include <stdint.h>
#include <stdio.h>
#include <time.h>

#include "clockui/font/ui_fonts.h"
#include "clockui/theme/ui_theme.h"
#include "clockui/ambient/ui_ambient.h"
#include "clockui/music/music_app.h"
#include "clockui/music/music_page.h"
#include "clockui/notify_bar/ui_notify_bar.h"
#include "net/net_time.h"

#define UI_CLOCK_UPDATE_MS 1000

static lv_obj_t *g_screen;
static lv_obj_t *g_time_label;
static lv_obj_t *g_date_label;
static lv_obj_t *g_week_label;
static lv_obj_t *g_status_label;
static lv_obj_t *g_theme_btn;
static lv_obj_t *g_lyrics_btn;
static lv_obj_t *g_ambient_btn;

static const uint8_t *g_ttf_data;
static size_t g_ttf_size;

static bool g_shown;
static int g_theme_index;

static void ui_home_apply_theme(void){
    ui_color_t bg_color=(g_theme_index==0) ? UI_COLOR_BG : UI_COLOR_SURFACE_ALT;
    ui_color_t fg_color=(g_theme_index==0) ? UI_COLOR_TEXT : UI_COLOR_TEXT_DIM;

    if(g_screen){
        lv_obj_set_style_bg_color(g_screen,ui_theme_color(bg_color),0);
    }
    if(g_time_label){
        lv_obj_set_style_text_color(g_time_label,ui_theme_color(fg_color),0);
    }
    if(g_date_label){
        lv_obj_set_style_text_color(g_date_label,ui_theme_color(fg_color),0);
    }
    if(g_week_label){
        lv_obj_set_style_text_color(g_week_label,ui_theme_color(fg_color),0);
    }
    if(g_status_label){
        lv_obj_set_style_text_color(g_status_label,
                                    ui_theme_color(UI_COLOR_TEXT_MUTED),0);
    }
    if(g_theme_btn){
        lv_obj_set_style_bg_color(g_theme_btn,
                                  ui_theme_color(UI_COLOR_SURFACE_HIGH),0);
        lv_obj_t *label=lv_obj_get_child(g_theme_btn,0);
        if(label){
            lv_obj_set_style_text_color(label,
                                        ui_theme_color(UI_COLOR_TEXT_DIM),0);
        }
    }
    if(g_lyrics_btn){
        lv_obj_set_style_bg_color(g_lyrics_btn,
                                  ui_theme_color(UI_COLOR_ACCENT),0);
        lv_obj_t *label=lv_obj_get_child(g_lyrics_btn,0);
        if(label){
            lv_obj_set_style_text_color(label,
                                        ui_theme_color(UI_COLOR_ACCENT_TEXT),0);
        }
    }
    if(g_ambient_btn){
        lv_obj_set_style_bg_color(g_ambient_btn,
                                  ui_theme_color(UI_COLOR_SURFACE_HIGH),0);
        lv_obj_t *label=lv_obj_get_child(g_ambient_btn,0);
        if(label){
            lv_obj_set_style_text_color(label,
                                        ui_theme_color(UI_COLOR_TEXT_DIM),0);
        }
    }
}

static void ui_home_theme_change_cb(void *user_data){
    (void)user_data;
    ui_home_apply_theme();
}

static void ui_home_apply_fonts(void){
    const lv_font_t *font_time=ui_fonts_lv_font(UI_FONT_TIME);
    const lv_font_t *font_date=ui_fonts_lv_font(UI_FONT_DATE);
    const lv_font_t *font_small=ui_fonts_lv_font(UI_FONT_SMALL);

    if(font_time==NULL){
        font_time=(const lv_font_t *)&lv_font_montserrat_48;
    }
    if(font_date==NULL){
        font_date=(const lv_font_t *)&lv_font_montserrat_16;
    }
    if(font_small==NULL){
        font_small=(const lv_font_t *)&lv_font_montserrat_16;
    }

    lv_obj_set_style_text_font(g_time_label,font_time,0);
    lv_obj_set_style_text_font(g_date_label,font_date,0);
    lv_obj_set_style_text_font(g_week_label,font_small,0);
    lv_obj_set_style_text_font(g_status_label,font_small,0);
    lv_obj_t *label=lv_obj_get_child(g_theme_btn,0);
    if(label){
        lv_obj_set_style_text_font(label,font_small,0);
    }
    if(g_lyrics_btn){
        label=lv_obj_get_child(g_lyrics_btn,0);
        if(label){
            lv_obj_set_style_text_font(label,font_small,0);
        }
    }
    if(g_ambient_btn){
        label=lv_obj_get_child(g_ambient_btn,0);
        if(label){
            lv_obj_set_style_text_font(label,font_small,0);
        }
    }
}

static void ui_home_clock_update(void){
    static int last_year=9999;
    static int last_mon=-1;
    static int last_day=-1;

    if(!net_time_synced()){
        lv_label_set_text(g_time_label,"--:--:--");
        lv_label_set_text(g_date_label,"----/--/--");
        lv_label_set_text(g_week_label,"--");
        last_year=9999;
        last_mon=-1;
        last_day=-1;
        return;
    }

    time_t now=time(NULL);
    struct tm tm_now;
    localtime_r(&now,&tm_now);

    char buf[32];
    snprintf(buf,sizeof(buf),"%02d:%02d:%02d",
             tm_now.tm_hour,tm_now.tm_min,tm_now.tm_sec);
    lv_label_set_text(g_time_label,buf);

    if(tm_now.tm_year!=last_year ||
       tm_now.tm_mon!=last_mon ||
       tm_now.tm_mday!=last_day){
        snprintf(buf,sizeof(buf),"%04d-%02d-%02d",
                 tm_now.tm_year+1900,tm_now.tm_mon+1,tm_now.tm_mday);
        lv_label_set_text(g_date_label,buf);

        static const char *week_cn[]={
            "周日","周一","周二","周三","周四","周五","周六"
        };
        lv_label_set_text(g_week_label,week_cn[tm_now.tm_wday%7]);

        last_year=tm_now.tm_year;
        last_mon=tm_now.tm_mon;
        last_day=tm_now.tm_mday;
    }
}

static void ui_home_clock_timer_cb(lv_timer_t *timer){
    (void)timer;
    ui_home_clock_update();
}

static void ui_home_theme_event_cb(lv_event_t *event){
    (void)event;
    g_theme_index=(g_theme_index+1)%2;
    ui_home_apply_theme();
}

static void ui_home_lyrics_event_cb(lv_event_t *event){
    (void)event;
    music_ctrl_t *ctrl=music_app_ctrl();
    if(ctrl==NULL){
        return;
    }
    music_page_show(ctrl,g_ttf_data,g_ttf_size,g_screen);
}

static void ui_home_ambient_event_cb(lv_event_t *event){
    (void)event;
    ui_ambient_show();
}

bool ui_home_prepare(const uint8_t *ttf_data,size_t ttf_size){
    g_ttf_data=ttf_data;
    g_ttf_size=ttf_size;
    return ui_fonts_init(ttf_data,ttf_size);
}

void ui_home_show(void){
    if(g_shown){
        return;
    }
    g_shown=true;

    g_screen=lv_obj_create(NULL);
    lv_obj_set_style_bg_opa(g_screen,LV_OPA_COVER,0);

    g_time_label=lv_label_create(g_screen);
    lv_label_set_text(g_time_label,"00:00:00");
    lv_obj_set_style_text_color(g_time_label,
                                ui_theme_color(UI_COLOR_TEXT),0);
    lv_obj_align(g_time_label,LV_ALIGN_CENTER,0,-30);

    g_date_label=lv_label_create(g_screen);
    lv_label_set_text(g_date_label,"0000-00-00");
    lv_obj_set_style_text_color(g_date_label,
                                ui_theme_color(UI_COLOR_TEXT_DIM),0);
    lv_obj_align(g_date_label,LV_ALIGN_CENTER,0,30);

    g_week_label=lv_label_create(g_screen);
    lv_label_set_text(g_week_label,"周一");
    lv_obj_set_style_text_color(g_week_label,
                                ui_theme_color(UI_COLOR_TEXT_DIM),0);
    lv_obj_align(g_week_label,LV_ALIGN_CENTER,0,60);

    g_status_label=lv_label_create(g_screen);
    lv_label_set_text(g_status_label,
                      ui_fonts_lv_font(UI_FONT_TIME)?"TinyTTF ready":"Fallback font");
    lv_obj_set_style_text_color(g_status_label,
                                ui_theme_color(UI_COLOR_TEXT_MUTED),0);
    lv_obj_align(g_status_label,LV_ALIGN_BOTTOM_LEFT,10,-10);

    g_theme_btn=lv_btn_create(g_screen);
    lv_obj_set_size(g_theme_btn,90,40);
    lv_obj_align(g_theme_btn,LV_ALIGN_BOTTOM_RIGHT,-10,-10);
    lv_obj_t *btn_label=lv_label_create(g_theme_btn);
    lv_label_set_text(btn_label,"Theme");
    lv_obj_center(btn_label);
    lv_obj_add_event_cb(g_theme_btn,ui_home_theme_event_cb,LV_EVENT_CLICKED,NULL);

    g_lyrics_btn=lv_btn_create(g_screen);
    lv_obj_set_size(g_lyrics_btn,90,40);
    lv_obj_align(g_lyrics_btn,LV_ALIGN_BOTTOM_RIGHT,-10,-60);
    lv_obj_t *lyrics_label=lv_label_create(g_lyrics_btn);
    lv_label_set_text(lyrics_label,"Lyrics");
    lv_obj_center(lyrics_label);
    lv_obj_add_event_cb(g_lyrics_btn,ui_home_lyrics_event_cb,LV_EVENT_CLICKED,NULL);

    g_ambient_btn=lv_btn_create(g_screen);
    lv_obj_set_size(g_ambient_btn,90,40);
    lv_obj_align(g_ambient_btn,LV_ALIGN_BOTTOM_RIGHT,-10,-110);
    lv_obj_t *ambient_label=lv_label_create(g_ambient_btn);
    lv_label_set_text(ambient_label,"Ambient");
    lv_obj_center(ambient_label);
    lv_obj_add_event_cb(g_ambient_btn,ui_home_ambient_event_cb,LV_EVENT_CLICKED,NULL);

    ui_home_apply_fonts();
    ui_home_apply_theme();
    ui_home_clock_update();
    lv_timer_create(ui_home_clock_timer_cb,UI_CLOCK_UPDATE_MS,NULL);
    ui_theme_add_listener(ui_home_theme_change_cb,NULL);

    lv_scr_load(g_screen);
    ui_notify_bar_init();
}

lv_obj_t *ui_home_screen(void){
    return g_screen;
}
