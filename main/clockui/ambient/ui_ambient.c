#include "ui_ambient.h"
#include "lvgl.h"
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "clockui/theme/ui_theme.h"
#include "clockui/font/ui_fonts.h"
#include "clockui/home/ui_home.h"
#include "clockui/icon/ui_weather_icon.h"
#include "clockui/widgets/ui_icon_button.h"
#include "sensors/ambient_sensor.h"
#include "weather/weather_service.h"

#define AMBIENT_UI_TICK_MS 500
#define AMBIENT_SIDE_PAD 24
#define AMBIENT_TOP_Y 52
#define AMBIENT_TEMP_HUM_GAP 0
#define AMBIENT_WEATHER_GAP 24
#define AMBIENT_BOTTOM_PAD AMBIENT_WEATHER_GAP

typedef struct{
    lv_obj_t *screen;
    lv_obj_t *temp_value;
    lv_obj_t *hum_value;
    lv_obj_t *hum_icon;
    lv_obj_t *weather_card;
    lv_obj_t *weather_main;
    lv_obj_t *weather_icon;
    lv_obj_t *weather_condition;
    lv_obj_t *weather_temp;
    lv_obj_t *weather_wind_group;
    lv_obj_t *weather_wind_icon;
    lv_obj_t *weather_wind;
    lv_obj_t *weather_wait;
    int weather_icon_code;
    bool weather_ready;
    lv_timer_t *timer;
} page_ctx_t;

static page_ctx_t g_ctx;

static void ambient_back_cb(lv_event_t *e){
    (void)e;
    lv_obj_t *home=ui_home_screen();
    if(home!=NULL){
        lv_scr_load_anim(home,LV_SCR_LOAD_ANIM_MOVE_RIGHT,260,0,true);
    }
}

static lv_obj_t *ambient_label_create(lv_obj_t *parent,const char *text,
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

static lv_obj_t *ambient_icon_create(lv_obj_t *parent,const lv_img_dsc_t *src,
                                     lv_color_t color){
    lv_obj_t *img=lv_img_create(parent);
    lv_img_set_src(img,src);
    lv_obj_set_style_img_recolor(img,color,0);
    lv_obj_set_style_img_recolor_opa(img,LV_OPA_COVER,0);
    return img;
}

static void ambient_set_icon(lv_obj_t *img,const lv_img_dsc_t *src){
    if(img==NULL || src==NULL){
        return;
    }
    if(lv_img_get_src(img)!=(const void *)src){
        lv_img_set_src(img,src);
    }
}

static void ambient_set_icon_color(lv_obj_t *img,lv_color_t color){
    if(img!=NULL){
        lv_obj_set_style_img_recolor(img,color,0);
    }
}

static lv_obj_t *ambient_group_create(lv_obj_t *parent,lv_coord_t pad_column){
    lv_obj_t *group=lv_obj_create(parent);
    lv_obj_remove_style_all(group);
    lv_obj_clear_flag(group,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(group,LV_SIZE_CONTENT,LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(group,LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(group,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(group,pad_column,0);
    return group;
}

static lv_obj_t *ambient_card_create(lv_obj_t * parent){
    lv_obj_t *card=lv_obj_create(parent);
    lv_obj_remove_style_all(card);
    lv_obj_clear_flag(card,LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_set_flex_flow(card,LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(card,LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_set_size(card,LV_SIZE_CONTENT,LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(card,ui_theme_color(UI_COLOR_SURFACE),0);
    lv_obj_set_style_bg_opa(card,LV_OPA_COVER,0);
    lv_obj_set_style_radius(card,12,0);
    lv_obj_set_style_pad_left(card,8,0);
    lv_obj_set_style_pad_right(card,8,0);
    lv_obj_set_style_pad_top(card,4,0);
    lv_obj_set_style_pad_bottom(card,4,0);

    return card;
}

static void ambient_set_label(lv_obj_t *label,const char *text){
    if(label==NULL || text==NULL){
        return;
    }
    const char *old=lv_label_get_text(label);
    if(old==NULL || strcmp(old,text)!=0){
        lv_label_set_text(label,text);
    }
}

static void ambient_refresh(void){
    ambient_sensor_data_t data;
    bool ok=ambient_sensor_get(&data);

    if(ok && data.valid){
        char buf[16];
        snprintf(buf,sizeof(buf),"%.1f",(double)data.temperature_c);
        ambient_set_label(g_ctx.temp_value,buf);

        snprintf(buf,sizeof(buf),"湿度：%.0f%%",(double)data.humidity_rh);
        ambient_set_label(g_ctx.hum_value,buf);
    }else{
        ambient_set_label(g_ctx.temp_value,"--.-");
        ambient_set_label(g_ctx.hum_value,"湿度：--%");
    }

    lv_color_t icon_color=ui_theme_color(UI_COLOR_ACCENT);
    ambient_set_icon_color(g_ctx.hum_icon,icon_color);
    ambient_set_icon_color(g_ctx.weather_icon,icon_color);
    ambient_set_icon_color(g_ctx.weather_wind_icon,icon_color);

    weather_data_t weather;
    bool ready=weather_service_get(&weather) && weather.valid;
    if(ready){
        ambient_set_label(g_ctx.weather_condition,
                          weather.condition[0]!='\0'?weather.condition:"--");

        char buf[32];
        snprintf(buf,sizeof(buf),"%.0f° / %.0f°",
                 (double)weather.temp_max_c,(double)weather.temp_min_c);
        ambient_set_label(g_ctx.weather_temp,buf);

        snprintf(buf,sizeof(buf),"风力 %d级",weather.wind_scale);
        ambient_set_label(g_ctx.weather_wind,buf);

        if(g_ctx.weather_icon_code!=weather.condition_code){
            ui_weather_icon_id_t icon_id=ui_weather_icon_from_code(weather.condition_code);
            ambient_set_icon(g_ctx.weather_icon,ui_weather_icon_get(icon_id));
            g_ctx.weather_icon_code=weather.condition_code;
        }
    }else{
        g_ctx.weather_icon_code=-1;
    }

    if(g_ctx.weather_ready!=ready){
        if(ready){
            lv_obj_clear_flag(g_ctx.weather_main,LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(g_ctx.weather_temp,LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(g_ctx.weather_wind_group,LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(g_ctx.weather_wait,LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_flex_align(g_ctx.weather_card,
                                  LV_FLEX_ALIGN_SPACE_BETWEEN,
                                  LV_FLEX_ALIGN_CENTER,
                                  LV_FLEX_ALIGN_CENTER);
        }else{
            lv_obj_add_flag(g_ctx.weather_main,LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(g_ctx.weather_temp,LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(g_ctx.weather_wind_group,LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(g_ctx.weather_wait,LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_flex_align(g_ctx.weather_card,
                                  LV_FLEX_ALIGN_CENTER,
                                  LV_FLEX_ALIGN_CENTER,
                                  LV_FLEX_ALIGN_CENTER);
        }
        g_ctx.weather_ready=ready;
    }
}

static void ambient_timer_cb(lv_timer_t *timer){
    (void)timer;
    ambient_refresh();
}

static void ambient_delete_cb(lv_event_t *e){
    (void)e;
    if(g_ctx.timer!=NULL){
        lv_timer_del(g_ctx.timer);
        g_ctx.timer=NULL;
    }
    memset(&g_ctx,0,sizeof(page_ctx_t));
}

static void page_main_create(void){

    lv_obj_t *page_body=lv_obj_create(g_ctx.screen);
    lv_obj_remove_style_all(page_body);
    lv_obj_clear_flag(page_body,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(page_body,AMBIENT_SIDE_PAD,AMBIENT_TOP_Y);
    lv_obj_set_size(page_body,
                    lv_disp_get_hor_res(lv_disp_get_default())-AMBIENT_SIDE_PAD*2,
                    lv_disp_get_ver_res(lv_disp_get_default())-AMBIENT_TOP_Y-AMBIENT_BOTTOM_PAD);
    lv_obj_set_flex_flow(page_body,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(page_body,LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(page_body,AMBIENT_WEATHER_GAP,0);

    lv_obj_t *top_group=lv_obj_create(page_body);
    lv_obj_remove_style_all(top_group);
    lv_obj_clear_flag(top_group,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(top_group,LV_SIZE_CONTENT,LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(top_group,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(top_group,LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(top_group,AMBIENT_TEMP_HUM_GAP,0);

    lv_obj_t *temp_row=lv_obj_create(top_group);
    lv_obj_remove_style_all(temp_row);
    lv_obj_clear_flag(temp_row,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(temp_row,LV_SIZE_CONTENT,LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(temp_row,LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(temp_row,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(temp_row,2,0);

    g_ctx.temp_value=ambient_label_create(temp_row,"",UI_FONT_TIME,
                                          ui_theme_color(UI_COLOR_TEXT));
    ambient_label_create(temp_row,"°",UI_FONT_DATE,
                         ui_theme_color(UI_COLOR_TEXT_DIM));
    
    lv_obj_t *hum_box=ambient_card_create(top_group);
    lv_obj_set_style_pad_column(hum_box,4,0);

    lv_color_t icon_color=ui_theme_color(UI_COLOR_ACCENT);
    g_ctx.hum_icon=ambient_icon_create(hum_box,
                                       ui_weather_icon_get(UI_WEATHER_ICON_HUMIDITY),
                                       icon_color);
    g_ctx.hum_value=ambient_label_create(hum_box,"",UI_FONT_SMALL,
                                         ui_theme_color(UI_COLOR_TEXT));

    g_ctx.weather_card=ambient_card_create(page_body);
    lv_obj_set_flex_align(g_ctx.weather_card,
                          LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_width(g_ctx.weather_card,LV_PCT(100));
    lv_obj_set_flex_grow(g_ctx.weather_card,1);

    g_ctx.weather_main=ambient_group_create(g_ctx.weather_card,6);
    g_ctx.weather_icon=ambient_icon_create(g_ctx.weather_main,
                                           ui_weather_icon_get(UI_WEATHER_ICON_UNKNOWN),
                                           icon_color);
    g_ctx.weather_condition=ambient_label_create(g_ctx.weather_main,"天气未就绪",UI_FONT_DATE,
                                                 ui_theme_color(UI_COLOR_TEXT));
    lv_obj_set_width(g_ctx.weather_condition,96);
    lv_label_set_long_mode(g_ctx.weather_condition,LV_LABEL_LONG_DOT);

    g_ctx.weather_temp=ambient_label_create(g_ctx.weather_card,"--° / --°",UI_FONT_DATE,
                                            ui_theme_color(UI_COLOR_TEXT));

    g_ctx.weather_wind_group=ambient_group_create(g_ctx.weather_card,4);
    g_ctx.weather_wind_icon=ambient_icon_create(g_ctx.weather_wind_group,
                                                ui_weather_icon_get(UI_WEATHER_ICON_WIND),
                                                icon_color);
    g_ctx.weather_wind=ambient_label_create(g_ctx.weather_wind_group,"风力 --",UI_FONT_DATE,
                                            ui_theme_color(UI_COLOR_TEXT));

    g_ctx.weather_wait=ambient_label_create(g_ctx.weather_card,"天气未就绪",UI_FONT_DATE,
                                            ui_theme_color(UI_COLOR_TEXT));

    lv_obj_add_flag(g_ctx.weather_main,LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_ctx.weather_temp,LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_ctx.weather_wind_group,LV_OBJ_FLAG_HIDDEN);
}

void ui_ambient_show(void){
    memset(&g_ctx,0,sizeof(page_ctx_t));
    g_ctx.weather_icon_code=-1;

    ui_fonts_prewarm(UI_FONT_DATE,"°");

    g_ctx.screen=lv_obj_create(NULL);
    lv_obj_set_style_bg_color(g_ctx.screen,
                              ui_theme_color(UI_COLOR_BG),0);
    lv_obj_set_style_bg_opa(g_ctx.screen,LV_OPA_COVER,0);
    lv_obj_add_event_cb(g_ctx.screen,ambient_delete_cb,LV_EVENT_DELETE,NULL);

    ui_back_button_create(g_ctx.screen,ambient_back_cb,NULL);

    page_main_create();

    g_ctx.timer=lv_timer_create(ambient_timer_cb,AMBIENT_UI_TICK_MS,NULL);
    ambient_refresh();

    lv_scr_load(g_ctx.screen);
}

void ui_ambient_destory(void){
    if(g_ctx.timer!=NULL){
        lv_timer_del(g_ctx.timer);
        g_ctx.timer=NULL;
    }
    if(g_ctx.screen!=NULL){
        lv_obj_del(g_ctx.screen);
        g_ctx.screen=NULL;
    }
}
