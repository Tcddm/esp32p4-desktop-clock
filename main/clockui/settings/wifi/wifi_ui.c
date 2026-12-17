#include "wifi_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clockui/font/ui_fonts.h"
#include "clockui/settings/settings.h"
#include "clockui/theme/ui_theme.h"
#include "settings_wifi.h"

#define WIFI_UI_AP_MAX 15
#define WIFI_UI_TICK_MS 100

typedef struct{
    lv_obj_t *root;
    lv_obj_t *bar;
    lv_obj_t *bar_seg1;
    lv_obj_t *bar_seg2;
    lv_obj_t *status;
    lv_obj_t *sub;
    lv_obj_t *scan_btn;
    lv_obj_t *list;
    lv_obj_t *modal;
    lv_obj_t *modal_ta;
    char pending_ssid[33];
    lv_timer_t *timer;
    bool anim_running;
    bool scan_taken;
    net_conn_state_t last_conn;
    net_scan_state_t last_scan;
    settings_wifi_ap_t aps[WIFI_UI_AP_MAX];
    size_t ap_n;
} wifi_ui_ctx_t;

typedef struct{
    wifi_ui_ctx_t *ui;
    size_t idx;
} wifi_ui_row_t;

static void wifi_ui_scan_start(wifi_ui_ctx_t *ctx);
static void wifi_ui_build_list(wifi_ui_ctx_t *ctx);
static void wifi_ui_update_status(wifi_ui_ctx_t *ctx);
static void wifi_ui_open_password(wifi_ui_ctx_t *ctx,const char *ssid);
static void wifi_ui_open_forget(wifi_ui_ctx_t *ctx);
static void wifi_ui_modal_close(wifi_ui_ctx_t *ctx);
static void wifi_ui_settings_cb(settings_key_t key,uint16_t value,void *user_data);
static void wifi_ui_theme_cb(void *user_data);

static lv_obj_t *wifi_label_create(lv_obj_t *parent,const char *text,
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

static lv_obj_t *wifi_button_create(lv_obj_t *parent,const char *text,
                                    lv_event_cb_t cb,void *user){
    lv_obj_t *btn=lv_btn_create(parent);
    lv_obj_set_size(btn,72,32);
    lv_obj_set_style_bg_color(btn,
                              ui_theme_color(UI_COLOR_SURFACE_HIGH),0);
    lv_obj_set_style_radius(btn,8,0);
    lv_obj_set_style_shadow_width(btn,0,0);

    lv_obj_t *label=wifi_label_create(btn,text,UI_FONT_SMALL,
                                      ui_theme_color(UI_COLOR_TEXT_DIM));
    lv_obj_center(label);

    if(cb!=NULL){
        lv_obj_add_event_cb(btn,cb,LV_EVENT_CLICKED,user);
    }
    return btn;
}

static void wifi_ui_bar_anim(void *var,int32_t value){
    wifi_ui_ctx_t *ctx=(wifi_ui_ctx_t *)var;
    if(ctx->bar==NULL || ctx->bar_seg1==NULL || ctx->bar_seg2==NULL){
        return;
    }
    lv_coord_t tw=lv_obj_get_width(ctx->bar);
    if(tw<=0){
        return;
    }
    lv_coord_t sw=tw*30/100;
    if(sw<20){
        sw=20;
    }
    lv_coord_t span=tw+sw;
    int32_t v=value%span;
    if(v<0){
        v+=span;
    }
    lv_obj_set_x(ctx->bar_seg1,v-sw);
    int32_t v2=(v+span/2)%span;
    lv_obj_set_x(ctx->bar_seg2,v2-sw);
}

static void wifi_ui_progress_start(wifi_ui_ctx_t *ctx){
    if(ctx->bar==NULL){
        return;
    }

    lv_obj_clear_flag(ctx->bar,LV_OBJ_FLAG_HIDDEN);
    if(ctx->anim_running){
        return;
    }

    lv_coord_t tw=lv_obj_get_width(ctx->bar);
    if(tw<24){
        return;
    }
    lv_coord_t sw=tw*30/100;
    if(sw<20){
        sw=20;
    }
    lv_obj_set_width(ctx->bar_seg1,sw);
    lv_obj_set_width(ctx->bar_seg2,sw);

    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim,ctx);
    lv_anim_set_values(&anim,0,tw+sw);
    lv_anim_set_time(&anim,1200);
    lv_anim_set_repeat_count(&anim,LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_exec_cb(&anim,wifi_ui_bar_anim);
    lv_anim_start(&anim);

    ctx->anim_running=true;
}

static void wifi_ui_progress_stop(wifi_ui_ctx_t *ctx){
    if(ctx->bar==NULL){
        return;
    }

    if(ctx->anim_running){
        lv_anim_del(ctx,NULL);
        ctx->anim_running=false;
    }
    lv_obj_add_flag(ctx->bar,LV_OBJ_FLAG_HIDDEN);
}

static void wifi_ui_update_status(wifi_ui_ctx_t *ctx){
    if(ctx->status==NULL){
        return;
    }

    net_conn_state_t state=settings_wifi_conn_state();
    const char *text="未连接";
    if(state==NET_CONN_CONNECTING){
        text="连接中…";
    }else if(state==NET_CONN_WAIT_IP){
        text="获取IP…";
    }else if(state==NET_CONN_CONNECTED){
        text="已连接";
    }else if(state==NET_CONN_FAILED){
        text="连接失败";
    }
    lv_label_set_text(ctx->status,text);

    char ssid[33]="";
    char ip[32]="";
    settings_wifi_current_ssid(ssid,sizeof(ssid));
    settings_wifi_ip(ip,sizeof(ip));

    if(state==NET_CONN_CONNECTED && ip[0]!='\0'){
        lv_label_set_text_fmt(ctx->sub,"%s  %s",ssid,ip);
    }else{
        lv_label_set_text(ctx->sub,ssid);
    }
}

static void wifi_ui_row_free_cb(lv_event_t *e){
    free(lv_event_get_user_data(e));
}

static void wifi_ui_row_cb(lv_event_t *e){
    wifi_ui_row_t *rc=(wifi_ui_row_t *)lv_event_get_user_data(e);
    if(rc==NULL || rc->idx>=rc->ui->ap_n){
        return;
    }

    const settings_wifi_ap_t *ap=&rc->ui->aps[rc->idx];
    if(ap->secure){
        wifi_ui_open_password(rc->ui,ap->ssid);
    }else{
        settings_wifi_connect(ap->ssid,"");
        wifi_ui_update_status(rc->ui);
    }
}

static void wifi_ui_add_row(wifi_ui_ctx_t *ctx,size_t idx,const char *cur){
    const settings_wifi_ap_t *ap=&ctx->aps[idx];

    lv_obj_t *row=lv_obj_create(ctx->list);
    lv_obj_remove_style_all(row);
    lv_obj_add_flag(row,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(row,LV_PCT(100),40);
    lv_obj_set_flex_flow(row,LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row,8,0);
    lv_obj_set_style_bg_opa(row,LV_OPA_TRANSP,0);

    lv_obj_t *ssid=wifi_label_create(row,ap->ssid,UI_FONT_SMALL,
                                     ui_theme_color(UI_COLOR_TEXT_DIM));
    lv_label_set_long_mode(ssid,LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(ssid,1);

    if(cur[0]!='\0' && strcmp(cur,ap->ssid)==0){
        wifi_label_create(row,"已连接",UI_FONT_SMALL,
                          ui_theme_color(UI_COLOR_ACCENT));
    }

    char info[32];
    snprintf(info,sizeof(info),"%s %ddBm",ap->secure ? "加密" : "开放",(int)ap->rssi);
    wifi_label_create(row,info,UI_FONT_SMALL,
                      ui_theme_color(UI_COLOR_TEXT_MUTED));

    wifi_ui_row_t *rc=(wifi_ui_row_t *)malloc(sizeof(*rc));
    if(rc!=NULL){
        rc->ui=ctx;
        rc->idx=idx;
        lv_obj_add_event_cb(row,wifi_ui_row_cb,LV_EVENT_CLICKED,rc);
        lv_obj_add_event_cb(row,wifi_ui_row_free_cb,LV_EVENT_DELETE,rc);
    }
}

static void wifi_ui_build_list(wifi_ui_ctx_t *ctx){
    if(ctx->list==NULL){
        return;
    }

    lv_obj_clean(ctx->list);

    for(size_t i=0;i<ctx->ap_n;i++){
        for(size_t j=i+1;j<ctx->ap_n;j++){
            if(ctx->aps[j].rssi>ctx->aps[i].rssi){
                settings_wifi_ap_t tmp=ctx->aps[i];
                ctx->aps[i]=ctx->aps[j];
                ctx->aps[j]=tmp;
            }
        }
    }

    char cur[33]="";
    settings_wifi_current_ssid(cur,sizeof(cur));

    size_t shown=0;
    for(size_t i=0;i<ctx->ap_n;i++){
        if(ctx->aps[i].ssid[0]=='\0'){
            continue;
        }
        wifi_ui_add_row(ctx,i,cur);
        shown++;
    }

    if(shown==0){
        wifi_label_create(ctx->list,"未发现网络",UI_FONT_SMALL,
                          ui_theme_color(UI_COLOR_TEXT_MUTED));
    }
}

static void wifi_ui_modal_close(wifi_ui_ctx_t *ctx){
    if(ctx->modal!=NULL){
        lv_obj_del(ctx->modal);
        ctx->modal=NULL;
        ctx->modal_ta=NULL;
    }
}

static lv_obj_t *wifi_ui_modal_create(wifi_ui_ctx_t *ctx){
    wifi_ui_modal_close(ctx);

    lv_obj_t *m=lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(m);
    lv_obj_add_flag(m,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(m,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(m,LV_PCT(100),LV_PCT(100));
    lv_obj_set_style_bg_color(m,ui_theme_color(UI_COLOR_SCRIM),0);
    lv_obj_set_style_bg_opa(m,LV_OPA_60,0);

    ctx->modal=m;
    return m;
}

static void wifi_ui_pwd_connect(wifi_ui_ctx_t *ctx){
    if(ctx==NULL || ctx->modal_ta==NULL){
        return;
    }

    const char *pwd=lv_textarea_get_text(ctx->modal_ta);
    settings_wifi_connect(ctx->pending_ssid,pwd ? pwd : "");
    wifi_ui_modal_close(ctx);
    wifi_ui_update_status(ctx);
}

static void wifi_ui_pwd_ok_cb(lv_event_t *e){
    wifi_ui_pwd_connect((wifi_ui_ctx_t *)lv_event_get_user_data(e));
}

static void wifi_ui_pwd_cancel_cb(lv_event_t *e){
    wifi_ui_modal_close((wifi_ui_ctx_t *)lv_event_get_user_data(e));
}

static void wifi_ui_pwd_kb_cb(lv_event_t *e){
    wifi_ui_ctx_t *ctx=(wifi_ui_ctx_t *)lv_event_get_user_data(e);
    lv_event_code_t code=lv_event_get_code(e);
    if(code==LV_EVENT_READY){
        wifi_ui_pwd_connect(ctx);
    }else if(code==LV_EVENT_CANCEL){
        wifi_ui_modal_close(ctx);
    }
}

static void wifi_ui_open_password(wifi_ui_ctx_t *ctx,const char *ssid){
    strlcpy(ctx->pending_ssid,ssid,sizeof(ctx->pending_ssid));

    lv_obj_t *m=wifi_ui_modal_create(ctx);

    lv_obj_t *title=wifi_label_create(m,"输入WiFi密码",UI_FONT_SMALL,
                                      ui_theme_color(UI_COLOR_TEXT));
    lv_obj_align(title,LV_ALIGN_TOP_MID,0,10);

    lv_obj_t *ta=lv_textarea_create(m);
    ctx->modal_ta=ta;
    lv_textarea_set_one_line(ta,true);
    lv_textarea_set_password_mode(ta,true);
    lv_obj_set_size(ta,300,40);
    lv_obj_align(ta,LV_ALIGN_TOP_MID,0,38);

    lv_obj_t *ok=wifi_button_create(m,"连接",wifi_ui_pwd_ok_cb,ctx);
    lv_obj_align(ok,LV_ALIGN_TOP_RIGHT,-12,84);
    lv_obj_t *cancel=wifi_button_create(m,"取消",wifi_ui_pwd_cancel_cb,ctx);
    lv_obj_align(cancel,LV_ALIGN_TOP_RIGHT,-92,84);

    lv_obj_t *kb=lv_keyboard_create(m);
    lv_obj_set_size(kb,LV_PCT(100),170);
    lv_obj_align(kb,LV_ALIGN_BOTTOM_MID,0,0);
    lv_keyboard_set_textarea(kb,ta);
    lv_obj_add_event_cb(kb,wifi_ui_pwd_kb_cb,LV_EVENT_READY,ctx);
    lv_obj_add_event_cb(kb,wifi_ui_pwd_kb_cb,LV_EVENT_CANCEL,ctx);
}

static void wifi_ui_forget_ok_cb(lv_event_t *e){
    wifi_ui_ctx_t *ctx=(wifi_ui_ctx_t *)lv_event_get_user_data(e);
    settings_wifi_forget();
    wifi_ui_modal_close(ctx);
    wifi_ui_update_status(ctx);
    wifi_ui_build_list(ctx);
}

static void wifi_ui_forget_cancel_cb(lv_event_t *e){
    wifi_ui_modal_close((wifi_ui_ctx_t *)lv_event_get_user_data(e));
}

static void wifi_ui_open_forget(wifi_ui_ctx_t *ctx){
    lv_obj_t *m=wifi_ui_modal_create(ctx);

    lv_obj_t *title=wifi_label_create(m,"忘记该网络？",UI_FONT_SMALL,
                                      ui_theme_color(UI_COLOR_TEXT));
    lv_obj_align(title,LV_ALIGN_CENTER,0,-24);

    lv_obj_t *ok=wifi_button_create(m,"忘记",wifi_ui_forget_ok_cb,ctx);
    lv_obj_align(ok,LV_ALIGN_CENTER,-44,24);
    lv_obj_t *cancel=wifi_button_create(m,"取消",wifi_ui_forget_cancel_cb,ctx);
    lv_obj_align(cancel,LV_ALIGN_CENTER,44,24);
}

static void wifi_ui_scan_start(wifi_ui_ctx_t *ctx){
    if(ctx==NULL){
        return;
    }

    if(settings_wifi_scan_state()!=NET_SCAN_RUNNING){
        ctx->scan_taken=false;
        if(settings_wifi_scan_start()!=ESP_OK){
            if(ctx->status!=NULL){
                lv_label_set_text(ctx->status,"网络未就绪");
            }
            return;
        }
    }

    if(ctx->scan_btn!=NULL){
        lv_obj_add_state(ctx->scan_btn,LV_STATE_DISABLED);
    }
    wifi_ui_progress_start(ctx);
}

static void wifi_ui_scan_cb(lv_event_t *e){
    wifi_ui_scan_start((wifi_ui_ctx_t *)lv_event_get_user_data(e));
}

static void wifi_ui_disconnect_cb(lv_event_t *e){
    wifi_ui_ctx_t *ctx=(wifi_ui_ctx_t *)lv_event_get_user_data(e);
    settings_wifi_disconnect();
    wifi_ui_update_status(ctx);
    wifi_ui_build_list(ctx);
}

static void wifi_ui_forget_cb(lv_event_t *e){
    wifi_ui_open_forget((wifi_ui_ctx_t *)lv_event_get_user_data(e));
}

static void wifi_ui_timer_cb(lv_timer_t *timer){
    wifi_ui_ctx_t *ctx=(wifi_ui_ctx_t *)timer->user_data;
    if(ctx==NULL){
        return;
    }

    net_scan_state_t scan=settings_wifi_scan_state();
    if(scan!=ctx->last_scan){
        if(scan==NET_SCAN_DONE){
            ctx->scan_taken=false;
        }
        ctx->last_scan=scan;
    }

    if(scan==NET_SCAN_RUNNING){
        wifi_ui_progress_start(ctx);
        if(ctx->scan_btn!=NULL){
            lv_obj_add_state(ctx->scan_btn,LV_STATE_DISABLED);
        }
    }else if(scan==NET_SCAN_DONE){
        if(!ctx->scan_taken){
            ctx->scan_taken=true;
            size_t count=0;
            if(settings_wifi_scan_take(ctx->aps,WIFI_UI_AP_MAX,&count)){
                ctx->ap_n=count;
                wifi_ui_build_list(ctx);
            }
        }
        wifi_ui_progress_stop(ctx);
        if(ctx->scan_btn!=NULL){
            lv_obj_clear_state(ctx->scan_btn,LV_STATE_DISABLED);
        }
    }else if(scan==NET_SCAN_FAILED){
        wifi_ui_progress_stop(ctx);
        if(ctx->scan_btn!=NULL){
            lv_obj_clear_state(ctx->scan_btn,LV_STATE_DISABLED);
        }
    }

    net_conn_state_t conn=settings_wifi_conn_state();
    if(conn!=ctx->last_conn){
        ctx->last_conn=conn;
        wifi_ui_update_status(ctx);
        if(ctx->ap_n>0){
            wifi_ui_build_list(ctx);
        }
    }
}

static void wifi_ui_settings_cb(settings_key_t key,uint16_t value,void *user_data){
    (void)user_data;
    if(key!=SET_KEY_WIFI_AUTO || value==0){
        return;
    }
    if(settings_wifi_conn_state()==NET_CONN_CONNECTED){
        return;
    }
    settings_wifi_boot();
}

static void wifi_ui_theme_cb(void *user_data){
    wifi_ui_ctx_t *ctx=(wifi_ui_ctx_t *)user_data;
    if(ctx==NULL){
        return;
    }

    if(ctx->bar_seg1!=NULL){
        lv_obj_set_style_bg_color(ctx->bar_seg1,
                                  ui_theme_color(UI_COLOR_ACCENT),0);
    }
    if(ctx->bar_seg2!=NULL){
        lv_obj_set_style_bg_color(ctx->bar_seg2,
                                  ui_theme_color(UI_COLOR_ACCENT),0);
    }
    if(ctx->list!=NULL && ctx->ap_n>0){
        wifi_ui_build_list(ctx);
    }
}

static void wifi_ui_delete_cb(lv_event_t *e){
    wifi_ui_ctx_t *ctx=(wifi_ui_ctx_t *)lv_event_get_user_data(e);
    if(ctx==NULL){
        return;
    }

    ui_theme_remove_listener(wifi_ui_theme_cb,ctx);
    settings_remove_listener(wifi_ui_settings_cb,ctx);

    if(ctx->timer!=NULL){
        lv_timer_del(ctx->timer);
        ctx->timer=NULL;
    }
    if(ctx->anim_running){
        lv_anim_del(ctx,NULL);
        ctx->anim_running=false;
    }
    wifi_ui_modal_close(ctx);

    free(ctx);
}

void wifi_ui_build(lv_obj_t *parent){
    if(parent==NULL){
        return;
    }

    wifi_ui_ctx_t *ctx=(wifi_ui_ctx_t *)calloc(1,sizeof(*ctx));
    if(ctx==NULL){
        return;
    }
    ctx->last_conn=NET_CONN_OFF;
    ctx->last_scan=NET_SCAN_IDLE;

    ctx->root=lv_obj_create(parent);
    lv_obj_remove_style_all(ctx->root);
    lv_obj_clear_flag(ctx->root,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_width(ctx->root,LV_PCT(100));
    lv_obj_set_height(ctx->root,LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(ctx->root,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(ctx->root,8,0);
    lv_obj_add_event_cb(ctx->root,wifi_ui_delete_cb,LV_EVENT_DELETE,ctx);

    ctx->bar=lv_obj_create(ctx->root);
    lv_obj_remove_style_all(ctx->bar);
    lv_obj_clear_flag(ctx->bar,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_width(ctx->bar,LV_PCT(100));
    lv_obj_set_height(ctx->bar,3);
    lv_obj_set_style_bg_color(ctx->bar,ui_theme_color(UI_COLOR_TRACK),0);
    lv_obj_set_style_bg_opa(ctx->bar,LV_OPA_COVER,0);
    lv_obj_set_style_radius(ctx->bar,2,0);

    ctx->bar_seg1=lv_obj_create(ctx->bar);
    lv_obj_remove_style_all(ctx->bar_seg1);
    lv_obj_set_height(ctx->bar_seg1,3);
    lv_obj_set_style_bg_color(ctx->bar_seg1,
                              ui_theme_color(UI_COLOR_ACCENT),0);
    lv_obj_set_style_bg_opa(ctx->bar_seg1,LV_OPA_COVER,0);
    lv_obj_set_style_radius(ctx->bar_seg1,2,0);

    ctx->bar_seg2=lv_obj_create(ctx->bar);
    lv_obj_remove_style_all(ctx->bar_seg2);
    lv_obj_set_height(ctx->bar_seg2,3);
    lv_obj_set_style_bg_color(ctx->bar_seg2,
                              ui_theme_color(UI_COLOR_ACCENT),0);
    lv_obj_set_style_bg_opa(ctx->bar_seg2,LV_OPA_COVER,0);
    lv_obj_set_style_radius(ctx->bar_seg2,2,0);

    lv_obj_add_flag(ctx->bar,LV_OBJ_FLAG_HIDDEN);

    ctx->status=wifi_label_create(ctx->root,"未连接",UI_FONT_SMALL,
                                  ui_theme_color(UI_COLOR_TEXT_DIM));
    ctx->sub=wifi_label_create(ctx->root,"",UI_FONT_SMALL,
                               ui_theme_color(UI_COLOR_TEXT_MUTED));

    lv_obj_t *btns=lv_obj_create(ctx->root);
    lv_obj_remove_style_all(btns);
    lv_obj_clear_flag(btns,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(btns,LV_PCT(100),34);
    lv_obj_set_flex_flow(btns,LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(btns,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(btns,8,0);

    ctx->scan_btn=wifi_button_create(btns,"扫描",wifi_ui_scan_cb,ctx);
    wifi_button_create(btns,"断开",wifi_ui_disconnect_cb,ctx);
    wifi_button_create(btns,"忘记",wifi_ui_forget_cb,ctx);

    ctx->list=lv_obj_create(ctx->root);
    lv_obj_remove_style_all(ctx->list);
    lv_obj_clear_flag(ctx->list,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_width(ctx->list,LV_PCT(100));
    lv_obj_set_height(ctx->list,LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(ctx->list,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(ctx->list,4,0);

    ui_fonts_prewarm(UI_FONT_SMALL,"扫描断开忘记连接取消输入密码已连接未发现网络加密开放");
    ui_fonts_prewarm(UI_FONT_SMALL,"连接中获取IP连接失败未连接忘记该网络网络未就绪");

    settings_add_listener(wifi_ui_settings_cb,ctx);
    ui_theme_add_listener(wifi_ui_theme_cb,ctx);

    wifi_ui_update_status(ctx);
    ctx->timer=lv_timer_create(wifi_ui_timer_cb,WIFI_UI_TICK_MS,ctx);

    wifi_ui_scan_start(ctx);
}
