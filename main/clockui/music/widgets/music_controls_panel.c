#include "music_controls_panel.h"

#include <stdlib.h>
#include <string.h>

#include "clockui/icon/ui_icons.h"
#include "clockui/theme/ui_theme.h"

#define PANEL_H 112
#define PANEL_ANIM_MS 200

struct music_controls_panel{
    music_ctrl_t *ctrl;

    lv_obj_t *panel;
    lv_obj_t *prev_btn;
    lv_obj_t *prev_icon;
    lv_obj_t *play_btn;
    lv_obj_t *play_icon;
    lv_obj_t *next_btn;
    lv_obj_t *next_icon;
    lv_obj_t *seek;
    lv_obj_t *time_label;

    lv_coord_t scr_w;
    lv_coord_t scr_h;

    bool shown;
    bool seeking;
    uint32_t duration_ms;
};

static lv_obj_t *create_icon_button(lv_obj_t *parent,lv_coord_t w,lv_coord_t h,
                                    lv_coord_t radius,const lv_img_dsc_t *icon,
                                    lv_obj_t **out_img){
    lv_obj_t *btn=lv_btn_create(parent);
    lv_obj_set_size(btn,w,h);
    lv_obj_set_style_bg_color(btn,
                              ui_theme_color(UI_COLOR_SURFACE_HIGH),0);
    lv_obj_set_style_radius(btn,radius,0);
    lv_obj_set_style_shadow_width(btn,0,0);

    lv_obj_t *img=lv_img_create(btn);
    lv_img_set_src(img,icon);
    lv_obj_center(img);
    lv_obj_set_style_img_recolor(img,
                                 ui_theme_color(UI_COLOR_TEXT_DIM),0);
    lv_obj_set_style_img_recolor_opa(img,LV_OPA_COVER,0);

    if(out_img!=NULL){
        *out_img=img;
    }
    return btn;
}

static void set_disabled(lv_obj_t *obj,bool disabled){
    if(obj==NULL){
        return;
    }
    if(disabled){
        lv_obj_add_state(obj,LV_STATE_DISABLED);
    }else{
        lv_obj_clear_state(obj,LV_STATE_DISABLED);
    }
}

static void play_clicked_cb(lv_event_t *event){
    music_controls_panel_t *panel=(music_controls_panel_t *)lv_event_get_user_data(event);
    if(panel!=NULL){
        music_ctrl_toggle_play(panel->ctrl);
    }
}

static void prev_clicked_cb(lv_event_t *event){
    music_controls_panel_t *panel=(music_controls_panel_t *)lv_event_get_user_data(event);
    if(panel!=NULL){
        music_ctrl_prev(panel->ctrl);
    }
}

static void next_clicked_cb(lv_event_t *event){
    music_controls_panel_t *panel=(music_controls_panel_t *)lv_event_get_user_data(event);
    if(panel!=NULL){
        music_ctrl_next(panel->ctrl);
    }
}

static void seek_pressed_cb(lv_event_t *event){
    music_controls_panel_t *panel=(music_controls_panel_t *)lv_event_get_user_data(event);
    if(panel==NULL){
        return;
    }
    panel->seeking=true;
    music_ctrl_set_seeking(panel->ctrl,true);
}

static void seek_released_cb(lv_event_t *event){
    music_controls_panel_t *panel=(music_controls_panel_t *)lv_event_get_user_data(event);
    if(panel==NULL){
        return;
    }

    uint32_t ms=0;
    if(panel->duration_ms>0 && panel->seek!=NULL){
        ms=(uint32_t)(((uint64_t)lv_slider_get_value(panel->seek)*
                       panel->duration_ms)/1000u);
    }

    panel->seeking=false;
    music_ctrl_set_seeking(panel->ctrl,false);
    if(ms>0){
        music_ctrl_seek(panel->ctrl,ms);
    }
}

music_controls_panel_t *music_controls_panel_create(lv_obj_t *parent,music_ctrl_t *ctrl,
                                                     const lv_font_t *font){
    if(parent==NULL || ctrl==NULL){
        return NULL;
    }

    music_controls_panel_t *panel=(music_controls_panel_t *)calloc(1,sizeof(*panel));
    if(panel==NULL){
        return NULL;
    }

    panel->ctrl=ctrl;
    panel->scr_w=lv_obj_get_width(parent);
    panel->scr_h=lv_obj_get_height(parent);

    panel->panel=lv_obj_create(parent);
    lv_obj_remove_style_all(panel->panel);
    lv_obj_clear_flag(panel->panel,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(panel->panel,panel->scr_w,PANEL_H);
    lv_obj_set_pos(panel->panel,0,panel->scr_h);
    lv_obj_set_style_bg_color(panel->panel,ui_theme_color(UI_COLOR_BG),0);
    lv_obj_set_style_bg_opa(panel->panel,LV_OPA_90,0);
    lv_obj_set_flex_flow(panel->panel,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(panel->panel,LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(panel->panel,8,0);
    lv_obj_set_style_pad_left(panel->panel,20,0);
    lv_obj_set_style_pad_right(panel->panel,20,0);
    lv_obj_set_style_pad_row(panel->panel,8,0);

    lv_obj_t *btn_wrap=lv_obj_create(panel->panel);
    lv_obj_remove_style_all(btn_wrap);
    lv_obj_clear_flag(btn_wrap,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(btn_wrap,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(btn_wrap,LV_PCT(100),LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(btn_wrap,LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(btn_wrap,LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(btn_wrap,16,0);

    panel->prev_btn=create_icon_button(btn_wrap,48,48,12,
                                       ui_icon_get(UI_ICON_PREV),&panel->prev_icon);
    panel->play_btn=create_icon_button(btn_wrap,64,64,16,
                                       ui_icon_get(UI_ICON_PLAY),&panel->play_icon);
    panel->next_btn=create_icon_button(btn_wrap,48,48,12,
                                       ui_icon_get(UI_ICON_NEXT),&panel->next_icon);

    lv_obj_add_event_cb(panel->prev_btn,prev_clicked_cb,LV_EVENT_CLICKED,panel);
    lv_obj_add_event_cb(panel->play_btn,play_clicked_cb,LV_EVENT_CLICKED,panel);
    lv_obj_add_event_cb(panel->next_btn,next_clicked_cb,LV_EVENT_CLICKED,panel);

    lv_obj_t *seek_row=lv_obj_create(panel->panel);
    lv_obj_remove_style_all(seek_row);
    lv_obj_clear_flag(seek_row,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(seek_row,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(seek_row,LV_PCT(100),24);
    lv_obj_set_flex_flow(seek_row,LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(seek_row,LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(seek_row,8,0);

    panel->seek=lv_slider_create(seek_row);
    lv_obj_set_width(panel->seek,0);
    lv_obj_set_flex_grow(panel->seek,1);
    lv_obj_set_height(panel->seek,8);
    lv_slider_set_range(panel->seek,0,1000);
    lv_slider_set_value(panel->seek,0,LV_ANIM_OFF);
    lv_obj_set_style_bg_color(panel->seek,ui_theme_color(UI_COLOR_TRACK),
                              LV_PART_MAIN);
    lv_obj_set_style_bg_color(panel->seek,ui_theme_color(UI_COLOR_ACCENT),
                              LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(panel->seek,ui_theme_color(UI_COLOR_ACCENT),
                              LV_PART_KNOB);
    lv_obj_set_style_pad_left(panel->seek,10,LV_PART_MAIN);
    lv_obj_set_style_pad_right(panel->seek,10,LV_PART_MAIN);
    lv_obj_add_event_cb(panel->seek,seek_pressed_cb,LV_EVENT_PRESSED,panel);
    lv_obj_add_event_cb(panel->seek,seek_released_cb,LV_EVENT_RELEASED,panel);
    lv_obj_add_event_cb(panel->seek,seek_released_cb,LV_EVENT_PRESS_LOST,panel);

    panel->time_label=lv_label_create(seek_row);
    lv_label_set_text(panel->time_label,"0:00 / 0:00");
    lv_obj_set_style_text_font(panel->time_label,font,0);
    lv_obj_set_style_text_color(panel->time_label,
                                ui_theme_color(UI_COLOR_TEXT_MUTED),0);
    lv_obj_set_style_text_align(panel->time_label,LV_TEXT_ALIGN_RIGHT,0);
    lv_obj_set_width(panel->time_label,LV_SIZE_CONTENT);

    panel->shown=false;
    return panel;
}

void music_controls_panel_destroy(music_controls_panel_t *panel){
    if(panel==NULL){
        return;
    }
    if(panel->panel!=NULL){
        lv_anim_del(panel->panel,NULL);
        lv_obj_del(panel->panel);
        panel->panel=NULL;
    }
    free(panel);
}

lv_obj_t *music_controls_panel_obj(music_controls_panel_t *panel){
    return (panel==NULL) ? NULL : panel->panel;
}

bool music_controls_panel_is_shown(const music_controls_panel_t *panel){
    return (panel!=NULL && panel->shown);
}

static void panel_anim_y(void *var,int32_t value){
    lv_obj_set_y((lv_obj_t *)var,(lv_coord_t)value);
}

static void panel_move(music_controls_panel_t *panel,bool show){
    if(panel==NULL || panel->panel==NULL || panel->shown==show){
        return;
    }

    panel->shown=show;

    lv_anim_del(panel->panel,NULL);

    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim,panel->panel);
    lv_anim_set_values(&anim,lv_obj_get_y(panel->panel),
                       show ? (panel->scr_h-PANEL_H) : panel->scr_h);
    lv_anim_set_time(&anim,PANEL_ANIM_MS);
    lv_anim_set_path_cb(&anim,lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&anim,panel_anim_y);
    lv_anim_start(&anim);
}

void music_controls_panel_show(music_controls_panel_t *panel){
    panel_move(panel,true);
}

void music_controls_panel_hide(music_controls_panel_t *panel){
    panel_move(panel,false);
}

void music_controls_panel_toggle(music_controls_panel_t *panel){
    if(panel==NULL){
        return;
    }
    panel_move(panel,!panel->shown);
}

static uint8_t theme_luma(uint32_t rgb){
    uint8_t r=(rgb >> 16) & 0xFF;
    uint8_t g=(rgb >> 8) & 0xFF;
    uint8_t b=rgb & 0xFF;
    return (uint8_t)(0.299f*r+0.587f*g+0.114f*b);
}

static lv_color_t theme_contrast(uint32_t rgb){
    return (theme_luma(rgb)>140) ? lv_color_hex(0x101014) : lv_color_hex(0xffffff);
}

void music_controls_panel_set_theme(music_controls_panel_t *panel,const music_theme_t *theme){
    if(panel==NULL || theme==NULL){
        return;
    }

    lv_color_t accent=lv_color_hex(theme->accent);
    lv_color_t on_accent=theme_contrast(theme->accent);
    lv_color_t on_bg=theme_contrast(theme->bg);

    if(panel->panel!=NULL){
        lv_obj_set_style_bg_color(panel->panel,lv_color_hex(theme->bg),0);
    }
    if(panel->prev_btn!=NULL){
        lv_obj_set_style_bg_color(panel->prev_btn,accent,0);
    }
    if(panel->play_btn!=NULL){
        lv_obj_set_style_bg_color(panel->play_btn,accent,0);
    }
    if(panel->next_btn!=NULL){
        lv_obj_set_style_bg_color(panel->next_btn,accent,0);
    }

    if(panel->seek!=NULL){
        lv_obj_set_style_bg_color(panel->seek,accent,LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(panel->seek,accent,LV_PART_KNOB);
    }
    if(panel->prev_icon!=NULL){
        lv_obj_set_style_img_recolor(panel->prev_icon,on_accent,0);
    }
    if(panel->next_icon!=NULL){
        lv_obj_set_style_img_recolor(panel->next_icon,on_accent,0);
    }
    if(panel->play_icon!=NULL){
        lv_obj_set_style_img_recolor(panel->play_icon,on_accent,0);
    }
    if(panel->time_label!=NULL){
        lv_obj_set_style_text_color(panel->time_label,on_bg,0);
    }
}

void music_controls_panel_update(music_controls_panel_t *panel,const music_ctrl_view_t *view){
    if(panel==NULL || view==NULL){
        return;
    }

    panel->duration_ms=view->duration_ms;

    bool active=(view->mode==MUSIC_CTRL_LYRICS || view->mode==MUSIC_CTRL_INFO);
    bool can_skip=active && view->has_player && view->track_count>1;

    set_disabled(panel->prev_btn,!can_skip);
    set_disabled(panel->next_btn,!can_skip);
    set_disabled(panel->play_btn,!active || !view->has_player);
    set_disabled(panel->seek,!active || !view->has_player || !view->seek_ready);

    if(panel->play_icon!=NULL){
        const void *icon=(view->has_player && view->playback==MUSIC_PLAYER_PLAYING)
                         ? (const void *)ui_icon_get(UI_ICON_PAUSE)
                         : (const void *)ui_icon_get(UI_ICON_PLAY);
        if(lv_img_get_src(panel->play_icon)!=icon){
            lv_img_set_src(panel->play_icon,icon);
        }
    }

    if(panel->seek!=NULL && !panel->seeking){
        uint32_t permille=0;
        if(view->duration_ms>0){
            permille=(uint32_t)(((uint64_t)view->position_ms*1000u)/view->duration_ms);
            if(permille>1000){
                permille=1000;
            }
        }
        lv_slider_set_value(panel->seek,(int32_t)permille,LV_ANIM_OFF);
    }

    if(panel->time_label!=NULL){
        uint32_t cur_s=view->position_ms/1000u;
        uint32_t tot_s=view->duration_ms/1000u;
        lv_label_set_text_fmt(panel->time_label,"%u:%02u / %u:%02u",
                              (unsigned)(cur_s/60u),(unsigned)(cur_s%60u),
                              (unsigned)(tot_s/60u),(unsigned)(tot_s%60u));
    }
}
