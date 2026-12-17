#include "music_page.h"

#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"

#include "music_app.h"
#include "library/music_library.h"
#include "lyrics/lyrics_render.h"
#include "lyrics/lyrics_widget.h"
#include "cover/cover_decode.h"
#include "widgets/music_controls_panel.h"
#include "clockui/font/ui_fonts.h"
#include "clockui/theme/ui_theme.h"

static const char *TAG="LYRICS_PAGE";

#define PAGE_W 480
#define PAGE_H 320
#define VIEW_Y 34
#define VIEW_H 190
#define CTRL_Y 236
#define SLIDER_Y 286
#define PAGE_TICK_MS 33
#define LYRICS_STEP_LINES 2
#define LYRICS_FIRST_SCREEN_K 4

typedef struct{
    music_ctrl_t *ctrl;
    lv_obj_t *screen;
    lv_obj_t *back_screen;
    lv_obj_t *title;
    lv_obj_t *content;
    lv_obj_t *tap_layer;

    lv_obj_t *load_bar;
    lv_obj_t *load_label;

    lv_obj_t *lyrics_widget;
    lyrics_renderer_t *renderer;
    lyrics_style_t style;
    cover_image_t cover;

    lv_obj_t *group_btn;
    music_controls_panel_t *controls;

    const lv_font_t *ui_font;

    const void *ttf_data;
    size_t ttf_size;

    lv_timer_t *timer;
    lv_obj_t *popup;

    music_ctrl_mode_t render_mode;
    uint32_t render_gen;
    bool rendered;

    const music_info_t *pending_info;
    bool lyrics_preparing;
    bool audio_requested;
    bool widget_built;
    int64_t prep_t0;

    bool last_tap_valid;
    uint32_t last_tap_ms;
    lv_point_t last_tap_pt;
} page_ctx_t;

static lv_obj_t *create_root_screen(void){
    lv_obj_t *scr=lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr,ui_theme_color(UI_COLOR_BG),0);
    lv_obj_set_style_bg_opa(scr,LV_OPA_COVER,0);
    lv_obj_clear_flag(scr,LV_OBJ_FLAG_SCROLLABLE);
    return scr;
}

static lv_obj_t *create_plain_obj(lv_obj_t *parent){
    lv_obj_t *obj=lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_clear_flag(obj,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(obj,LV_OPA_TRANSP,0);
    return obj;
}

static const lv_font_t *music_page_font(void){
    const lv_font_t *font=ui_fonts_lv_font(UI_FONT_SMALL);
    return (font!=NULL) ? font : &lv_font_montserrat_16;
}

static lv_obj_t *create_button(lv_obj_t *parent,lv_coord_t w,lv_coord_t h,const char *text){
    lv_obj_t *btn=lv_btn_create(parent);
    lv_obj_set_size(btn,w,h);
    lv_obj_set_style_bg_color(btn,
                              ui_theme_color(UI_COLOR_SURFACE_HIGH),0);
    lv_obj_set_style_radius(btn,8,0);

    lv_obj_t *label=lv_label_create(btn);
    lv_label_set_text(label,text);
    lv_obj_set_style_text_color(label,
                                ui_theme_color(UI_COLOR_TEXT_DIM),0);
    lv_obj_set_style_text_font(label,music_page_font(),0);
    lv_obj_center(label);
    return btn;
}

static void content_label(page_ctx_t *ctx,const char *text){
    lv_obj_t *label=lv_label_create(ctx->content);
    lv_label_set_text(label,text);
    lv_obj_set_style_text_color(label,
                                ui_theme_color(UI_COLOR_TEXT_MUTED),0);
    lv_obj_set_style_text_font(label,music_page_font(),0);
    lv_obj_center(label);
}

static void build_loading(page_ctx_t *ctx,const char *text){
    lv_obj_t *label=lv_label_create(ctx->content);
    lv_label_set_text(label,text);
    lv_obj_set_style_text_color(label,
                                ui_theme_color(UI_COLOR_TEXT_MUTED),0);
    lv_obj_set_style_text_font(label,music_page_font(),0);
    lv_obj_align(label,LV_ALIGN_CENTER,0,-16);

    lv_obj_t *bar=lv_bar_create(ctx->content);
    lv_obj_set_size(bar,280,14);
    lv_bar_set_range(bar,0,100);
    lv_bar_set_value(bar,0,LV_ANIM_OFF);
    lv_obj_align(bar,LV_ALIGN_CENTER,0,24);
    lv_obj_set_style_bg_color(bar,ui_theme_color(UI_COLOR_TRACK),LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar,ctx->style.color_highlight,LV_PART_INDICATOR);

    ctx->load_label=label;
    ctx->load_bar=bar;
}

static void build_lyrics_widget(page_ctx_t *ctx,const music_info_t *info){
    lv_obj_clean(ctx->content);
    lv_obj_set_height(ctx->content,PAGE_H-VIEW_Y);

    ctx->lyrics_widget=lyrics_widget_create(ctx->content);
    lv_obj_set_pos(ctx->lyrics_widget,20,0);
    lv_obj_set_size(ctx->lyrics_widget,PAGE_W-40,PAGE_H-VIEW_Y);
    lv_obj_update_layout(ctx->lyrics_widget);
    lyrics_widget_set_colors(ctx->lyrics_widget,
                             ctx->style.color_dim,
                             ctx->style.color_normal,
                             ctx->style.color_highlight);
    lyrics_widget_set_source(ctx->lyrics_widget,&info->lyrics,ctx->renderer);
}

static bool lyrics_first_screen_ready(page_ctx_t *ctx,int cur){
    if(ctx->renderer==NULL){
        return true;
    }
    int count=lyrics_renderer_line_count(ctx->renderer);
    if(count<=0){
        return true;
    }

    int lo=cur-LYRICS_FIRST_SCREEN_K;
    int hi=cur+LYRICS_FIRST_SCREEN_K;
    if(lo<0){
        lo=0;
    }
    if(hi>=count){
        hi=count-1;
    }

    for(int i=lo;i<=hi;i++){
        if(!lyrics_renderer_line_attempted(ctx->renderer,i)){
            return false;
        }
    }
    return true;
}

static void lyrics_begin_prepare(page_ctx_t *ctx,const music_info_t *info,
                                 uint32_t position_ms){
    ctx->pending_info=info;
    ctx->lyrics_preparing=true;
    ctx->audio_requested=false;
    ctx->widget_built=false;
    ctx->prep_t0=esp_timer_get_time();

    if(ctx->renderer==NULL){
        ctx->renderer=lyrics_renderer_create(ctx->ttf_data,ctx->ttf_size,&ctx->style);
    }
    if(ctx->renderer==NULL){
        content_label(ctx,"Font error");
        ctx->lyrics_preparing=false;
        ctx->audio_requested=true;
        music_ctrl_ui_ready(ctx->ctrl);
        return;
    }
    int64_t t0=esp_timer_get_time();
    if(lyrics_renderer_prepare_begin(ctx->renderer,&info->lyrics)!=ESP_OK){
        content_label(ctx,"Render error");
        ctx->lyrics_preparing=false;
        ctx->audio_requested=true;
        music_ctrl_ui_ready(ctx->ctrl);
        return;
    }
    ESP_LOGI(TAG,"[性能]歌词准备分配耗时=%d ms 行数=%d",
             (int)((esp_timer_get_time()-t0)/1000),
             lyrics_renderer_line_count(ctx->renderer));

    int64_t t_build=esp_timer_get_time();
    build_lyrics_widget(ctx,info);
    ctx->widget_built=true;
    ESP_LOGI(TAG,"[性能]控件构建耗时=%d ms",
             (int)((esp_timer_get_time()-t_build)/1000));

    int focus=lyrics_line_at(&info->lyrics,position_ms);
    if(focus<0){
        focus=0;
    }
    lyrics_renderer_start_job(ctx->renderer,focus);
}

static void build_info(page_ctx_t *ctx,const music_info_t *info){
    if(info->cover.data!=NULL && info->cover.size > 0 &&
       cover_decode_image(info->cover.data,info->cover.size,&ctx->cover)==ESP_OK &&
       ctx->cover.width > 0){
        lv_obj_t *clip=create_plain_obj(ctx->content);
        lv_obj_set_size(clip,150,150);
        lv_obj_set_pos(clip,8,20);
        lv_obj_set_style_radius(clip,12,0);
        lv_obj_set_style_clip_corner(clip,true,0);

        uint32_t sw=ctx->cover.width;
        uint32_t sh=ctx->cover.height;
        uint32_t zw=(uint32_t)150*256u/sw;
        uint32_t zh=(uint32_t)150*256u/sh;
        uint16_t zoom=(zw<zh) ? (uint16_t)zw : (uint16_t)zh;

        lv_obj_t *img=lv_img_create(clip);
        lv_img_set_src(img,&ctx->cover.img);
        lv_obj_set_size(img,sw,sh);
        lv_img_set_zoom(img,zoom);
        lv_img_set_pivot(img,0,0);

        lv_coord_t dw=(lv_coord_t)(((uint32_t)sw*zoom)>>8);
        lv_coord_t dh=(lv_coord_t)(((uint32_t)sh*zoom)>>8);
        lv_obj_set_pos(img,(lv_coord_t)((150-dw)/2),(lv_coord_t)((150-dh)/2));
    }else{
        lv_obj_t *ph=create_plain_obj(ctx->content);
        lv_obj_set_size(ph,150,150);
        lv_obj_set_pos(ph,8,20);
        lv_obj_set_style_radius(ph,12,0);
        lv_obj_set_style_bg_color(ph,ui_theme_color(UI_COLOR_SURFACE),0);
        lv_obj_set_style_bg_opa(ph,LV_OPA_COVER,0);
    }

    lv_obj_t *title=lv_label_create(ctx->content);
    lv_label_set_text(title,(info->title!=NULL) ? info->title : "Unknown");
    lv_label_set_long_mode(title,LV_LABEL_LONG_DOT);
    lv_obj_set_width(title,290);
    lv_obj_set_pos(title,176,20);
    lv_obj_set_style_text_color(title,ui_theme_color(UI_COLOR_TEXT),0);
    lv_obj_set_style_text_font(title,ctx->ui_font,0);

    lv_obj_t *artist=lv_label_create(ctx->content);
    lv_label_set_text(artist,(info->artist!=NULL) ? info->artist : "");
    lv_label_set_long_mode(artist,LV_LABEL_LONG_DOT);
    lv_obj_set_width(artist,290);
    lv_obj_set_pos(artist,176,52);
    lv_obj_set_style_text_color(artist,ui_theme_color(UI_COLOR_TEXT_DIM),0);
    lv_obj_set_style_text_font(artist,ctx->ui_font,0);

    lv_obj_t *album=lv_label_create(ctx->content);
    lv_label_set_text(album,(info->album!=NULL) ? info->album : "");
    lv_label_set_long_mode(album,LV_LABEL_LONG_DOT);
    lv_obj_set_width(album,290);
    lv_obj_set_pos(album,176,84);
    lv_obj_set_style_text_color(album,ui_theme_color(UI_COLOR_TEXT_MUTED),0);
    lv_obj_set_style_text_font(album,ctx->ui_font,0);

    uint32_t duration_s=info->duration_ms / 1000u;
    lv_obj_t *duration=lv_label_create(ctx->content);
    lv_label_set_text_fmt(duration,"%u:%02u",(unsigned)(duration_s / 60u),
                          (unsigned)(duration_s % 60u));
    lv_obj_set_pos(duration,176,112);
    lv_obj_set_style_text_color(duration,ui_theme_color(UI_COLOR_TEXT_MUTED),0);
    lv_obj_set_style_text_font(duration,ctx->ui_font,0);
}

static void page_clear_content(page_ctx_t *ctx){
    if(ctx->lyrics_widget!=NULL){
        lyrics_widget_clear_source(ctx->lyrics_widget);
        lv_obj_del(ctx->lyrics_widget);
        ctx->lyrics_widget=NULL;
    }
    
    lyrics_renderer_stop_job(ctx->renderer);
    lyrics_renderer_clean(ctx->renderer);

    ctx->pending_info=NULL;
    ctx->lyrics_preparing=false;
    ctx->audio_requested=false;
    ctx->widget_built=false;
    ctx->load_bar=NULL;
    ctx->load_label=NULL;

    cover_image_free(&ctx->cover);
    if(ctx->content!=NULL){
        lv_obj_clean(ctx->content);
    }
}

static void page_apply_theme(page_ctx_t *ctx,const music_theme_t *theme){
    if(theme==NULL){
        return;
    }
    if(ctx->screen!=NULL){
        lv_obj_set_style_bg_color(ctx->screen,lv_color_hex(theme->bg),0);
    }
    if(ctx->title!=NULL){
        lv_obj_set_style_text_color(ctx->title,lv_color_hex(theme->accent),0);
    }

    ctx->style.color_dim=lv_color_hex(theme->dim);
    ctx->style.color_normal=lv_color_hex(theme->normal);
    ctx->style.color_highlight=lv_color_hex(theme->highlight);

    music_controls_panel_set_theme(ctx->controls,theme);
}

static void page_render(page_ctx_t *ctx,const music_ctrl_view_t *v){
    page_clear_content(ctx);

    ctx->render_mode=v->mode;
    ctx->render_gen=v->generation;
    ctx->rendered=true;

    page_apply_theme(ctx,v->theme);

    const music_info_t *info=v->info;

    if(ctx->title!=NULL){
        lv_label_set_text(ctx->title,(info!=NULL && info->title!=NULL) ? info->title : "");
    }

    if(v->mode==MUSIC_CTRL_LOADING){
        build_loading(ctx,"Loading...");
        return;
    }
    if(v->mode==MUSIC_CTRL_ERROR){
        content_label(ctx,"Playback error");
        return;
    }
    if(v->mode==MUSIC_CTRL_LYRICS && info!=NULL){
        lyrics_begin_prepare(ctx,info,v->position_ms);
        return;
    }
    if(v->mode==MUSIC_CTRL_INFO && info!=NULL){
        build_info(ctx,info);
        return;
    }

    content_label(ctx,"No music");
}

static void set_disabled(lv_obj_t *obj,bool disabled){
    if(obj==NULL){
        return;
    }
    if(disabled){
        lv_obj_add_state(obj,LV_STATE_DISABLED);
    }
    else{
        lv_obj_clear_state(obj,LV_STATE_DISABLED);
    }
}

static void page_timer_cb(lv_timer_t *timer){
    page_ctx_t *ctx=(page_ctx_t *)timer->user_data;
    if(ctx==NULL || ctx->ctrl==NULL){
        return;
    }

    music_ctrl_view_t v;
    memset(&v,0,sizeof(v));
    music_ctrl_snapshot(ctx->ctrl,&v);

    if(!ctx->rendered || v.mode!=ctx->render_mode || v.generation!=ctx->render_gen){
        page_render(ctx,&v);
    }

    if(v.mode==MUSIC_CTRL_LOADING && ctx->load_bar!=NULL){
        int pct=(int)music_player_preload_percent();
        if(pct<0){
            pct=0;
        }
        if(pct>100){
            pct=100;
        }
        lv_bar_set_value(ctx->load_bar,pct,LV_ANIM_OFF);
        if(ctx->load_label!=NULL){
            lv_label_set_text_fmt(ctx->load_label,"Loading... %d%%",pct);
        }
    }

    if(ctx->lyrics_preparing){
        const music_info_t *info=ctx->pending_info;
        if(info!=NULL){
            int cur=lyrics_line_at(&info->lyrics,(uint32_t)v.position_ms);
            if(cur<0){
                cur=0;
            }

            lyrics_renderer_set_focus(ctx->renderer,cur);

            if(ctx->widget_built){
                lyrics_widget_sync_sources(ctx->lyrics_widget);
            }

            if(!ctx->audio_requested && lyrics_first_screen_ready(ctx,cur)){
                ctx->audio_requested=true;
                music_ctrl_ui_ready(ctx->ctrl);
                music_ctrl_set_lyrics_ready(ctx->ctrl,true);
                ESP_LOGI(TAG,"[性能]首屏就绪耗时=%d ms",
                         (int)((esp_timer_get_time()-ctx->prep_t0)/1000));
            }

            if(lyrics_renderer_prepare_done(ctx->renderer)){
                ctx->lyrics_preparing=false;
                if(ctx->widget_built){
                    lyrics_widget_sync_sources(ctx->lyrics_widget);
                }
                ESP_LOGI(TAG,"[性能]歌词全部就绪耗时=%d ms",
                         (int)((esp_timer_get_time()-ctx->prep_t0)/1000));
            }
        }
    }
    else if(ctx->rendered && v.generation==ctx->render_gen && v.mode==MUSIC_CTRL_INFO){
        if(!ctx->audio_requested){
            ctx->audio_requested=true;
            music_ctrl_ui_ready(ctx->ctrl);
        }
    }

    if(ctx->lyrics_widget!=NULL && lyrics_widget_is_ready(ctx->lyrics_widget)){
        lyrics_widget_set_position(ctx->lyrics_widget,v.position_ms);
    }

    music_controls_panel_update(ctx->controls,&v);
    set_disabled(ctx->group_btn,v.mode==MUSIC_CTRL_LOADING);
}

#define DOUBLE_TAP_MS 300
#define DOUBLE_TAP_DIST 40

static void tap_cb(lv_event_t *event){
    page_ctx_t *ctx=(page_ctx_t *)lv_event_get_user_data(event);
    if(ctx==NULL){
        return;
    }

    uint32_t now=lv_tick_get();
    lv_point_t pt={ 0,0 };
    lv_indev_t *indev=lv_indev_get_act();
    if(indev!=NULL){
        lv_indev_get_point(indev,&pt);
    }

    bool near=true;
    if(ctx->last_tap_valid){
        lv_coord_t dx=pt.x - ctx->last_tap_pt.x;
        lv_coord_t dy=pt.y - ctx->last_tap_pt.y;
        if(dx < 0) dx=-dx;
        if(dy < 0) dy=-dy;
        near=(dx <= DOUBLE_TAP_DIST && dy <= DOUBLE_TAP_DIST);
    }

    if(ctx->last_tap_valid && (now - ctx->last_tap_ms) <= DOUBLE_TAP_MS && near){
        ctx->last_tap_valid=false;
        music_controls_panel_toggle(ctx->controls);
    }
    else{
        ctx->last_tap_valid=true;
        ctx->last_tap_ms=now;
        ctx->last_tap_pt=pt;
    }
}

static void group_item_cb(lv_event_t *event){
    page_ctx_t *ctx=(page_ctx_t *)lv_event_get_user_data(event);
    if(ctx==NULL){
        return;
    }
    lv_obj_t *btn=lv_event_get_target(event);
    size_t index=(size_t)lv_obj_get_user_data(btn);

    music_app_play_group(index);

    if(ctx->popup!=NULL){
        lv_obj_del(ctx->popup);
        ctx->popup=NULL;
    }
}

static void group_clicked_cb(lv_event_t *event){
    page_ctx_t *ctx=(page_ctx_t *)lv_event_get_user_data(event);
    if(ctx==NULL || ctx->popup!=NULL){
        return;
    }

    lv_obj_t *overlay=lv_obj_create(ctx->screen);
    lv_obj_remove_style_all(overlay);
    lv_obj_clear_flag(overlay,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(overlay,PAGE_W,PAGE_H);
    lv_obj_set_pos(overlay,0,0);
    lv_obj_set_style_bg_color(overlay,ui_theme_color(UI_COLOR_SCRIM),0);
    lv_obj_set_style_bg_opa(overlay,LV_OPA_60,0);
    ctx->popup=overlay;

    lv_obj_t *panel=lv_obj_create(overlay);
    lv_obj_set_size(panel,300,260);
    lv_obj_center(panel);
    lv_obj_set_style_bg_color(panel,ui_theme_color(UI_COLOR_SURFACE_ALT),0);
    lv_obj_set_style_radius(panel,12,0);

    size_t count=music_library_group_count();
    for(size_t i=0; i < count; i++){
        const music_group_t *group=music_library_group(i);
        if(group==NULL){
            continue;
        }
        lv_obj_t *btn=create_button(panel,260,36,group->name);
        lv_obj_set_pos(btn,20,10 + (lv_coord_t)i * 44);
        lv_obj_set_user_data(btn,(void *)i);
        lv_obj_add_event_cb(btn,group_item_cb,LV_EVENT_CLICKED,ctx);
    }
}

static void back_clicked_cb(lv_event_t *event){
    page_ctx_t *ctx=(page_ctx_t *)lv_event_get_user_data(event);
    if(ctx==NULL){
        return;
    }
    lv_scr_load_anim(ctx->back_screen,LV_SCR_LOAD_ANIM_MOVE_RIGHT,260,0,true);
}

static void page_delete_cb(lv_event_t *event){
    page_ctx_t *ctx=(page_ctx_t *)lv_event_get_user_data(event);
    if(ctx==NULL){
        return;
    }

    music_ctrl_set_ui_attached(ctx->ctrl,false);

    if(ctx->timer!=NULL){
        lv_timer_del(ctx->timer);
        ctx->timer=NULL;
    }
    if(ctx->controls!=NULL){
        music_controls_panel_destroy(ctx->controls);
        ctx->controls=NULL;
    }
    if(ctx->lyrics_widget!=NULL){
        lyrics_widget_clear_source(ctx->lyrics_widget);
        ctx->lyrics_widget=NULL;
    }
    if(ctx->renderer!=NULL){
        lyrics_renderer_destroy(ctx->renderer);
        ctx->renderer=NULL;
    }
    cover_image_free(&ctx->cover);

    free(ctx);
}

void music_page_show(music_ctrl_t *ctrl,const void *ttf_data,size_t ttf_size,
                     lv_obj_t *back_screen){
    if(ctrl==NULL){
        return;
    }

    page_ctx_t *ctx=(page_ctx_t *)calloc(1,sizeof(*ctx));
    if(ctx==NULL){
        return;
    }

    ctx->ctrl=ctrl;
    music_ctrl_set_ui_attached(ctrl,true);
    lyrics_render_worker_init();
    ctx->back_screen=back_screen;
    ctx->ttf_data=ttf_data;
    ctx->ttf_size=ttf_size;
    lyrics_style_init(&ctx->style);

    ctx->ui_font=music_page_font();

    ctx->screen=create_root_screen();

    ctx->content=create_plain_obj(ctx->screen);
    lv_obj_set_pos(ctx->content,0,VIEW_Y);
    lv_obj_set_size(ctx->content,PAGE_W,PAGE_H - VIEW_Y);

    ctx->tap_layer=create_plain_obj(ctx->screen);
    lv_obj_set_pos(ctx->tap_layer,0,0);
    lv_obj_set_size(ctx->tap_layer,PAGE_W,PAGE_H);
    lv_obj_add_event_cb(ctx->tap_layer,tap_cb,LV_EVENT_CLICKED,ctx);

    ctx->group_btn=create_button(ctx->screen,64,26,"List");
    lv_obj_align(ctx->group_btn,LV_ALIGN_TOP_RIGHT,-8,6);
    lv_obj_add_event_cb(ctx->group_btn,group_clicked_cb,LV_EVENT_CLICKED,ctx);

    lv_obj_t *back_btn=create_button(ctx->screen,64,26,"Back");
    lv_obj_align(back_btn,LV_ALIGN_TOP_LEFT,8,6);
    lv_obj_add_event_cb(back_btn,back_clicked_cb,LV_EVENT_CLICKED,ctx);

    ctx->title=lv_label_create(ctx->screen);
    lv_label_set_text(ctx->title,"");
    lv_label_set_long_mode(ctx->title,LV_LABEL_LONG_DOT);
    lv_obj_set_width(ctx->title,280);
    lv_obj_set_style_text_align(ctx->title,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_set_style_text_color(ctx->title,
                                ui_theme_color(UI_COLOR_TEXT_MUTED),0);
    lv_obj_set_style_text_font(ctx->title,ctx->ui_font,0);
    lv_obj_align(ctx->title,LV_ALIGN_TOP_MID,0,8);

    ctx->controls=music_controls_panel_create(ctx->screen,ctrl,ctx->ui_font);
    if(ctx->controls!=NULL){
        lv_obj_add_event_cb(music_controls_panel_obj(ctx->controls),tap_cb,
                            LV_EVENT_CLICKED,ctx);
    }

    lv_obj_add_event_cb(ctx->screen,page_delete_cb,LV_EVENT_DELETE,ctx);
    lv_scr_load_anim(ctx->screen,LV_SCR_LOAD_ANIM_MOVE_LEFT,300,0,false);

    music_ctrl_view_t v;
    memset(&v,0,sizeof(v));
    music_ctrl_snapshot(ctrl,&v);
    if(v.mode==MUSIC_CTRL_IDLE || v.mode==MUSIC_CTRL_ERROR){
        music_app_play_group(music_app_group());
    }

    ctx->timer=lv_timer_create(page_timer_cb,PAGE_TICK_MS,ctx);
    if(ctx->timer==NULL){
        ESP_LOGW(TAG,"创建定时器失败");
    }
}
