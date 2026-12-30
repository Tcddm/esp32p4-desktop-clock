#include "update_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clockui/font/ui_fonts.h"
#include "clockui/theme/ui_theme.h"
#include "update/ota_config.h"
#include "update/ota_service.h"

#define UPDATE_UI_TICK_MS 200

typedef struct{
    lv_obj_t *root;
    lv_obj_t *current_label;
    lv_obj_t *url_label;
    lv_obj_t *sd_btn;
    lv_obj_t *net_btn;
    lv_obj_t *pkg_label;
    lv_obj_t *status_label;
    lv_obj_t *progress;
    lv_obj_t *progress_label;
    lv_obj_t *check_btn;
    lv_obj_t *start_btn;
    lv_obj_t *force_btn;
    lv_obj_t *cancel_btn;
    lv_obj_t *reboot_btn;
    lv_obj_t *modal;
    lv_timer_t *timer;
    ota_check_t check;
    bool has_check;
    bool use_http;
    bool pending_force;
    bool pending_use_http;
    ota_state_t last_state;
    int last_progress;
} update_ui_ctx_t;

static lv_obj_t *update_ui_label_create(lv_obj_t *parent,const char *text,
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

static lv_obj_t *update_ui_button_create(lv_obj_t *parent,const char *text,
                                         lv_event_cb_t cb,void *user){
    lv_obj_t *btn=lv_btn_create(parent);
    lv_obj_set_size(btn,60,30);
    lv_obj_set_style_bg_color(btn,
                              ui_theme_color(UI_COLOR_SURFACE_HIGH),0);
    lv_obj_set_style_radius(btn,8,0);
    lv_obj_set_style_shadow_width(btn,0,0);

    lv_obj_t *label=update_ui_label_create(btn,text,UI_FONT_SMALL,
                                           ui_theme_color(UI_COLOR_TEXT_DIM));
    lv_obj_center(label);

    if(cb!=NULL){
        lv_obj_add_event_cb(btn,cb,LV_EVENT_CLICKED,user);
    }
    return btn;
}

static void update_ui_set_button_enabled(lv_obj_t *btn,bool enabled){
    if(btn==NULL){
        return;
    }
    if(enabled){
        lv_obj_clear_state(btn,LV_STATE_DISABLED);
    }else{
        lv_obj_add_state(btn,LV_STATE_DISABLED);
    }
}

static void update_ui_source_style(update_ui_ctx_t *ctx){
    if(ctx==NULL){
        return;
    }

    lv_obj_t *btns[2]={ctx->sd_btn,ctx->net_btn};
    bool selected[2]={!ctx->use_http,ctx->use_http};

    for(int i=0;i<2;i++){
        if(btns[i]==NULL){
            continue;
        }
        lv_obj_set_style_bg_color(btns[i],
                                  ui_theme_color(selected[i] ?
                                                 UI_COLOR_ACCENT :
                                                 UI_COLOR_SURFACE_HIGH),0);
        lv_obj_t *label=lv_obj_get_child(btns[i],0);
        if(label!=NULL){
            lv_obj_set_style_text_color(label,
                                        ui_theme_color(selected[i] ?
                                                       UI_COLOR_ACCENT_TEXT :
                                                       UI_COLOR_TEXT_DIM),0);
        }
    }
}

static void update_ui_apply_buttons(update_ui_ctx_t *ctx,ota_state_t state){
    bool busy=(state==OTA_STATE_CHECKING || state==OTA_STATE_WRITING);
    bool done=(state==OTA_STATE_DONE);

    update_ui_set_button_enabled(ctx->sd_btn,!busy && !done);
    update_ui_set_button_enabled(ctx->net_btn,!busy && !done);
    update_ui_set_button_enabled(ctx->check_btn,!busy && !done);
    update_ui_set_button_enabled(ctx->start_btn,
                                 !busy && !done && ctx->has_check &&
                                 ctx->check.version_cmp>0);
    update_ui_set_button_enabled(ctx->force_btn,
                                 !busy && !done && ctx->has_check);
    update_ui_set_button_enabled(ctx->cancel_btn,busy);
    update_ui_set_button_enabled(ctx->reboot_btn,done);
}

static void update_ui_modal_close(update_ui_ctx_t *ctx){
    if(ctx!=NULL && ctx->modal!=NULL){
        lv_obj_del(ctx->modal);
        ctx->modal=NULL;
    }
}

static void update_ui_confirm_cancel_cb(lv_event_t *e){
    update_ui_modal_close((update_ui_ctx_t *)lv_event_get_user_data(e));
}

static void update_ui_confirm_ok_cb(lv_event_t *e){
    update_ui_ctx_t *ctx=(update_ui_ctx_t *)lv_event_get_user_data(e);
    if(ctx==NULL){
        return;
    }
    update_ui_modal_close(ctx);

    esp_err_t err=ctx->pending_use_http ?
                  ota_service_start_http(ctx->pending_force) :
                  ota_service_start_sd(ctx->pending_force);
    if(err!=ESP_OK){
        lv_label_set_text(ctx->status_label,"启动升级失败");
    }else{
        lv_label_set_text(ctx->status_label,"正在启动升级...");
    }

    ota_status_t st;
    ota_service_status(&st);
    update_ui_apply_buttons(ctx,st.state);
}

static void update_ui_open_confirm(update_ui_ctx_t *ctx,bool force){
    if(ctx==NULL || !ctx->has_check){
        return;
    }

    update_ui_modal_close(ctx);
    ctx->pending_force=force;
    ctx->pending_use_http=ctx->use_http;

    lv_obj_t *m=lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(m);
    lv_obj_add_flag(m,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(m,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(m,LV_PCT(100),LV_PCT(100));
    lv_obj_set_style_bg_color(m,ui_theme_color(UI_COLOR_SCRIM),0);
    lv_obj_set_style_bg_opa(m,LV_OPA_60,0);
    ctx->modal=m;

    lv_obj_t *card=lv_obj_create(m);
    lv_obj_remove_style_all(card);
    lv_obj_clear_flag(card,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(card,300,160);
    lv_obj_center(card);
    lv_obj_set_style_bg_color(card,ui_theme_color(UI_COLOR_SURFACE_ALT),0);
    lv_obj_set_style_bg_opa(card,LV_OPA_COVER,0);
    lv_obj_set_style_radius(card,12,0);
    lv_obj_set_style_shadow_width(card,0,0);

    char title_text[64];
    snprintf(title_text,sizeof(title_text),force ? "确认%s强制升级？" :
                                                "确认%s升级？",
             ctx->pending_use_http ? "网络" : "SD卡");
    lv_obj_t *title=update_ui_label_create(card,title_text,UI_FONT_SMALL,
                                           ui_theme_color(UI_COLOR_TEXT));
    lv_obj_align(title,LV_ALIGN_TOP_MID,0,14);

    char text[192];
    snprintf(text,sizeof(text),"当前固件 %s -> %s\nClockUI %s -> %s",
             ctx->check.current_firmware,ctx->check.firmware_version,
             ctx->check.current_clockui,ctx->check.clockui_version);
    lv_obj_t *msg=update_ui_label_create(card,text,UI_FONT_SMALL,
                                         ui_theme_color(UI_COLOR_TEXT_DIM));
    lv_obj_set_width(msg,260);
    lv_label_set_long_mode(msg,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(msg,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_align(msg,LV_ALIGN_TOP_MID,0,44);

    lv_obj_t *ok=update_ui_button_create(card,"确认",
                                         update_ui_confirm_ok_cb,ctx);
    lv_obj_align(ok,LV_ALIGN_BOTTOM_MID,-40,-14);
    lv_obj_t *cancel=update_ui_button_create(card,"取消",
                                             update_ui_confirm_cancel_cb,ctx);
    lv_obj_align(cancel,LV_ALIGN_BOTTOM_MID,40,-14);
}

static void update_ui_select_source(update_ui_ctx_t *ctx,bool use_http){
    if(ctx==NULL || ota_service_is_busy()){
        return;
    }

    ctx->use_http=use_http;
    ctx->has_check=false;
    lv_label_set_text(ctx->pkg_label,"升级包: 未检测");
    lv_label_set_text(ctx->status_label,
                      use_http ? "请先检测网络升级包" : "请先检测SD卡升级包");

    char url[OTA_URL_MAX];
    ota_config_get_url(url,sizeof(url));
    char url_text[OTA_URL_MAX+24];
    snprintf(url_text,sizeof(url_text),"网络: %s",url[0]!='\0'?url:"(未配置)");
    lv_label_set_text(ctx->url_label,url_text);

    update_ui_source_style(ctx);
    ota_status_t st;
    ota_service_status(&st);
    update_ui_apply_buttons(ctx,st.state);
}

static void update_ui_sd_cb(lv_event_t *e){
    update_ui_select_source((update_ui_ctx_t *)lv_event_get_user_data(e),false);
}

static void update_ui_net_cb(lv_event_t *e){
    update_ui_select_source((update_ui_ctx_t *)lv_event_get_user_data(e),true);
}

static void update_ui_check_cb(lv_event_t *e){
    update_ui_ctx_t *ctx=(update_ui_ctx_t *)lv_event_get_user_data(e);
    if(ctx==NULL || ota_service_is_busy()){
        return;
    }

    ota_check_t check;
    esp_err_t err=ctx->use_http ?
                  ota_service_check_http(&check) :
                  ota_service_check_sd(&check);
    ctx->has_check=false;

    if(err==ESP_OK){
        ctx->check=check;
        ctx->has_check=true;

        char buf[128];
        snprintf(buf,sizeof(buf),"升级包: FW %s / ClockUI %s",
                 check.firmware_version,check.clockui_version);
        lv_label_set_text(ctx->pkg_label,buf);
        lv_label_set_text(ctx->status_label,check.message);
    }else{
        lv_label_set_text(ctx->pkg_label,"升级包: 检测失败");
        lv_label_set_text(ctx->status_label,
                          check.message[0]!='\0' ? check.message
                                                 : esp_err_to_name(err));
    }

    ota_status_t st;
    ota_service_status(&st);
    update_ui_apply_buttons(ctx,st.state);
}

static void update_ui_start_cb(lv_event_t *e){
    update_ui_ctx_t *ctx=(update_ui_ctx_t *)lv_event_get_user_data(e);
    if(ctx==NULL){
        return;
    }
    if(!ctx->has_check){
        lv_label_set_text(ctx->status_label,"请先检测升级包");
        return;
    }
    if(ctx->check.version_cmp<=0){
        lv_label_set_text(ctx->status_label,"当前版本不满足升级条件，请使用强制升级");
        return;
    }
    update_ui_open_confirm(ctx,false);
}

static void update_ui_force_cb(lv_event_t *e){
    update_ui_ctx_t *ctx=(update_ui_ctx_t *)lv_event_get_user_data(e);
    if(ctx==NULL){
        return;
    }
    if(!ctx->has_check){
        lv_label_set_text(ctx->status_label,"请先检测升级包");
        return;
    }
    update_ui_open_confirm(ctx,true);
}

static void update_ui_cancel_cb(lv_event_t *e){
    update_ui_ctx_t *ctx=(update_ui_ctx_t *)lv_event_get_user_data(e);
    if(ctx==NULL){
        return;
    }
    ota_service_cancel();
    lv_label_set_text(ctx->status_label,"正在取消升级...");
}

static void update_ui_reboot_cb(lv_event_t *e){
    (void)e;
    ota_service_restart();
}

static void update_ui_refresh(update_ui_ctx_t *ctx){
    if(ctx==NULL){
        return;
    }

    ota_status_t st;
    ota_service_status(&st);

    if(st.state!=ctx->last_state){
        ctx->last_state=st.state;

        if(st.state==OTA_STATE_CHECKING){
            lv_label_set_text(ctx->status_label,st.message);
            lv_obj_add_flag(ctx->progress,LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text(ctx->progress_label,"");
        }else if(st.state==OTA_STATE_WRITING){
            lv_label_set_text(ctx->status_label,st.message);
            lv_obj_clear_flag(ctx->progress,LV_OBJ_FLAG_HIDDEN);
            ctx->last_progress=-1;
        }else if(st.state==OTA_STATE_DONE){
            lv_label_set_text(ctx->status_label,st.message);
            lv_obj_clear_flag(ctx->progress,LV_OBJ_FLAG_HIDDEN);
            lv_bar_set_value(ctx->progress,100,LV_ANIM_OFF);
            lv_label_set_text(ctx->progress_label,"100%");
        }else if(st.state==OTA_STATE_ERROR){
            lv_label_set_text(ctx->status_label,
                              st.message[0]!='\0' ? st.message : "升级失败");
            lv_obj_add_flag(ctx->progress,LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text(ctx->progress_label,"");
        }

        update_ui_apply_buttons(ctx,st.state);
    }

    if(st.state==OTA_STATE_WRITING && st.progress!=ctx->last_progress){
        ctx->last_progress=st.progress;
        lv_bar_set_value(ctx->progress,st.progress,LV_ANIM_OFF);
        char buf[16];
        snprintf(buf,sizeof(buf),"%d%%",st.progress);
        lv_label_set_text(ctx->progress_label,buf);
    }
}

static void update_ui_timer_cb(lv_timer_t *timer){
    update_ui_refresh((update_ui_ctx_t *)timer->user_data);
}

static void update_ui_delete_cb(lv_event_t *e){
    update_ui_ctx_t *ctx=(update_ui_ctx_t *)lv_event_get_user_data(e);
    if(ctx==NULL){
        return;
    }

    if(ctx->timer!=NULL){
        lv_timer_del(ctx->timer);
        ctx->timer=NULL;
    }
    update_ui_modal_close(ctx);
    free(ctx);
}

void update_ui_build(lv_obj_t *parent){
    if(parent==NULL){
        return;
    }

    update_ui_ctx_t *ctx=(update_ui_ctx_t *)calloc(1,sizeof(*ctx));
    if(ctx==NULL){
        return;
    }

    ctx->root=lv_obj_create(parent);
    lv_obj_remove_style_all(ctx->root);
    lv_obj_clear_flag(ctx->root,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_width(ctx->root,LV_PCT(100));
    lv_obj_set_height(ctx->root,LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(ctx->root,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(ctx->root,8,0);
    lv_obj_add_event_cb(ctx->root,update_ui_delete_cb,LV_EVENT_DELETE,ctx);

    char firmware[32]="--";
    char clockui[32]="--";
    ota_service_get_versions(firmware,sizeof(firmware),clockui,sizeof(clockui));

    char current[96];
    snprintf(current,sizeof(current),"当前版本: FW %s / ClockUI %s",
             firmware,clockui);
    ctx->current_label=update_ui_label_create(ctx->root,current,UI_FONT_SMALL,
                                             ui_theme_color(UI_COLOR_TEXT_DIM));

    char url[OTA_URL_MAX];
    ota_config_get_url(url,sizeof(url));
    char url_text[OTA_URL_MAX+24];
    snprintf(url_text,sizeof(url_text),"网络: %s",url[0]!='\0'?url:"(未配置)");
    ctx->url_label=update_ui_label_create(ctx->root,url_text,UI_FONT_SMALL,
                                          ui_theme_color(UI_COLOR_TEXT_MUTED));
    lv_obj_set_width(ctx->url_label,LV_PCT(100));
    lv_label_set_long_mode(ctx->url_label,LV_LABEL_LONG_DOT);

    lv_obj_t *source_row=lv_obj_create(ctx->root);
    lv_obj_remove_style_all(source_row);
    lv_obj_clear_flag(source_row,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(source_row,LV_PCT(100),30);
    lv_obj_set_flex_flow(source_row,LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(source_row,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(source_row,8,0);

    ctx->sd_btn=update_ui_button_create(source_row,"SD卡",
                                        update_ui_sd_cb,ctx);
    ctx->net_btn=update_ui_button_create(source_row,"网络",
                                         update_ui_net_cb,ctx);
    ctx->use_http=false;

    ctx->pkg_label=update_ui_label_create(ctx->root,"升级包: 未检测",UI_FONT_SMALL,
                                          ui_theme_color(UI_COLOR_TEXT_MUTED));

    ctx->status_label=update_ui_label_create(ctx->root,"请先检测SD卡升级包",
                                             UI_FONT_SMALL,
                                             ui_theme_color(UI_COLOR_TEXT_DIM));
    lv_obj_set_width(ctx->status_label,LV_PCT(100));
    lv_label_set_long_mode(ctx->status_label,LV_LABEL_LONG_WRAP);

    ctx->progress=lv_bar_create(ctx->root);
    lv_obj_set_width(ctx->progress,LV_PCT(100));
    lv_obj_set_height(ctx->progress,6);
    lv_bar_set_range(ctx->progress,0,100);
    lv_bar_set_value(ctx->progress,0,LV_ANIM_OFF);
    lv_obj_set_style_bg_color(ctx->progress,ui_theme_color(UI_COLOR_TRACK),0);
    lv_obj_set_style_bg_color(ctx->progress,ui_theme_color(UI_COLOR_ACCENT),
                              LV_PART_INDICATOR);
    lv_obj_add_flag(ctx->progress,LV_OBJ_FLAG_HIDDEN);

    ctx->progress_label=update_ui_label_create(ctx->root,"",UI_FONT_SMALL,
                                               ui_theme_color(UI_COLOR_TEXT_MUTED));

    lv_obj_t *btns=lv_obj_create(ctx->root);
    lv_obj_remove_style_all(btns);
    lv_obj_clear_flag(btns,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(btns,LV_PCT(100),30);
    lv_obj_set_flex_flow(btns,LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(btns,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(btns,6,0);

    ctx->check_btn=update_ui_button_create(btns,"检测",
                                           update_ui_check_cb,ctx);
    ctx->start_btn=update_ui_button_create(btns,"升级",
                                           update_ui_start_cb,ctx);
    ctx->force_btn=update_ui_button_create(btns,"强制",
                                           update_ui_force_cb,ctx);
    ctx->cancel_btn=update_ui_button_create(btns,"取消",
                                            update_ui_cancel_cb,ctx);
    ctx->reboot_btn=update_ui_button_create(btns,"重启",
                                            update_ui_reboot_cb,ctx);

    ui_fonts_prewarm(UI_FONT_SMALL,
                     "当前版本网络地址未配置升级包未检测请先检测SD卡升级包"
                     "请先检测网络升级包发现新固件升级强制取消重启确认固件"
                     "版本相同可强制重刷较低确认强制升级启动写入完成请重启设备失败已取消");

    update_ui_source_style(ctx);
    ctx->last_state=OTA_STATE_IDLE;
    ctx->last_progress=-1;

    update_ui_refresh(ctx);

    ota_status_t st;
    ota_service_status(&st);
    update_ui_apply_buttons(ctx,st.state);

    ctx->timer=lv_timer_create(update_ui_timer_cb,UPDATE_UI_TICK_MS,ctx);
}
