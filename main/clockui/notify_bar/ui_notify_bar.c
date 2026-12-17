#include "ui_notify_bar.h"
#include "lvgl.h"
#include "core/lv_event.h"
#include "esp_err.h"
#include "esp_log.h"

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#include "clockui/font/ui_fonts.h"
#include "clockui/settings/settings_page.h"
#include "clockui/theme/ui_theme.h"
#include "notify/notify.h"

static const char *TAG="NOTIFY_BAR";

#define PANEL_H 200
#define PANEL_RADIUS 12
#define PANEL_FULL_H (PANEL_H+PANEL_RADIUS)
#define PANEL_OPEN_Y (-PANEL_RADIUS)
#define PANEL_CLOSED_Y (-PANEL_FULL_H)
#define PANEL_OVERSCROLL_MAX 80
#define NOTIFY_TEXT "通知栏 这是一条很长很长的通知文本，用来测试超长文本的来回滚动效果"
#define NOTIFY_LIST_MAX 16
#define NOTIFY_CARD_PAD 8
#define NOTIFY_CARD_GAP 6
#define NOTIFY_TICK_MS 500

typedef struct{
    lv_obj_t *scrim; //全屏遮罩
    lv_obj_t *edge; //顶部手势捕获条
    lv_obj_t *top_fill; //下拉过界时填补顶部空隙
    lv_obj_t *panel; //通知面板容器
    lv_obj_t *pages_wrap; //左右分页容器
    lv_obj_t *notify_page; //通知页
    lv_obj_t *action_page; //操作页
    lv_obj_t *handle; //面板底部拖动条
    lv_obj_t *list; //通知列表
    lv_obj_t *dot_notify; //通知页指示点
    lv_obj_t *dot_action; //操作页指示点
    lv_obj_t *volume_fill; //音量条填充
    lv_timer_t *timer; //刷新/过期定时器
    uint32_t last_ver; //上次通知版本

    bool is_open;
    bool is_init;
    bool is_dragging;
    int page; //当前页 0=通知 1=操作

    lv_coord_t panel_h;
    lv_coord_t panel_open_y;
    lv_coord_t panel_closed_y;
    lv_point_t drag_start;
    lv_coord_t drag_start_y;
} bar_ctx_t;

static bar_ctx_t g_ctx;

static void notify_bar_drag_event_cb(lv_event_t *e);
static void scrim_click_cb(lv_event_t *e);
static void settings_clicked_cb(lv_event_t *e);
static lv_obj_t *create_panel(void);

static void pages_scroll_event_cb(lv_event_t *e);
static void pages_dots_set(int page);
static void pages_update_dots(void);
static void pages_set_page(int page);
static void notify_bar_theme_cb(void *user_data);

static void notify_row_click_cb(lv_event_t *e);
static void notify_clear_clicked_cb(lv_event_t *e);
static void notify_bar_timer_cb(lv_timer_t *timer);
static void notify_refresh_async_cb(void *user);
static void notify_list_rebuild(void);

static void clear_default_style(lv_obj_t *obj){
    lv_obj_set_style_radius(obj,0,0);
    lv_obj_set_style_border_width(obj,0,0);
    lv_obj_set_style_shadow_width(obj,0,0);
}

static lv_obj_t *bar_button_create(lv_obj_t *parent,const char *text,
                                   lv_event_cb_t cb,void *user,
                                   lv_coord_t w,lv_coord_t h){
    lv_obj_t *btn=lv_btn_create(parent);
    lv_obj_clear_flag(btn,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(btn,w,h);
    lv_obj_set_style_bg_color(btn,
                              ui_theme_color(UI_COLOR_SURFACE_HIGH),0);
    lv_obj_set_style_radius(btn,8,0);
    lv_obj_set_style_shadow_width(btn,0,0);
    lv_obj_t *label=lv_label_create(btn);
    lv_label_set_text(label,text);
    lv_obj_set_style_text_color(label,
                                ui_theme_color(UI_COLOR_TEXT_DIM),0);
    const lv_font_t *small=ui_fonts_lv_font(UI_FONT_SMALL);
    if(small!=NULL){
        lv_obj_set_style_text_font(label,small,0);
    }
    lv_obj_center(label);
    if(cb!=NULL){
        lv_obj_add_event_cb(btn,cb,LV_EVENT_CLICKED,user);
    }
    return btn;
}

typedef void (*vfill_bar_cb_t)(uint8_t percent,void *user);

typedef struct{
    vfill_bar_cb_t cb;
    void *user;
    lv_obj_t *fill;
    uint8_t percent;
} vfill_bar_ctx_t;

static void vfill_bar_event_cb(lv_event_t *e){
    lv_event_code_t code=lv_event_get_code(e);
    lv_obj_t *bg=lv_event_get_target(e);
    vfill_bar_ctx_t *ctx=lv_event_get_user_data(e);
    if(!ctx){
        return;
    }
    if(code==LV_EVENT_PRESSING){
        lv_point_t point;
        lv_indev_get_point(lv_indev_get_act(),&point);

        lv_coord_t total_h=lv_obj_get_height(bg);
        int pct=100-((point.y-bg->coords.y1)*100)/total_h;
        if(pct<0){
            pct=0;
        }
        if(pct>100){
            pct=100;
        }

        ctx->percent=(uint8_t)pct;

        lv_coord_t fill_h=(total_h*ctx->percent)/100;

        lv_obj_set_size(ctx->fill,lv_obj_get_width(bg),fill_h);
        lv_obj_align(ctx->fill,LV_ALIGN_BOTTOM_MID,0,0);

        if(ctx->cb){
            ctx->cb(ctx->percent,ctx->user);
        }
    }
}

static lv_obj_t *vfill_bar_create(lv_obj_t *parent,const char *text,
                                          vfill_bar_cb_t cb,void *user,
                                          uint8_t percent,
                                          lv_coord_t w,lv_coord_t h){
    vfill_bar_ctx_t *ctx=lv_mem_alloc(sizeof(vfill_bar_ctx_t));
    ctx->cb=cb;
    ctx->user=user;
    ctx->percent=percent;

    //背景
    lv_obj_t *bg=lv_obj_create(parent);
    lv_obj_remove_style_all(bg);
    lv_obj_set_style_bg_opa(bg,LV_OPA_COVER,0);
    lv_obj_set_size(bg,w,h);
    lv_obj_set_style_bg_color(bg,ui_theme_color(UI_COLOR_TRACK),0);
    lv_obj_set_style_radius(bg,w/2,0);
    lv_obj_add_flag(bg,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(bg,vfill_bar_event_cb,LV_EVENT_PRESSING,ctx);
    lv_obj_set_style_clip_corner(bg,true,0);
    lv_obj_clear_flag(bg,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(bg,LV_OBJ_FLAG_SCROLL_CHAIN);

    ctx->fill=lv_obj_create(bg);
    lv_obj_remove_style_all(ctx->fill);
    lv_obj_set_style_bg_opa(ctx->fill,LV_OPA_COVER,0);
    lv_obj_set_style_bg_color(ctx->fill,ui_theme_color(UI_COLOR_ACCENT),0);
    lv_obj_clear_flag(ctx->fill,LV_OBJ_FLAG_CLICKABLE);
    g_ctx.volume_fill=ctx->fill;

    lv_coord_t fill_h=(h*ctx->percent)/100;
    lv_obj_set_size(ctx->fill,w,fill_h);
    lv_obj_align(ctx->fill,LV_ALIGN_BOTTOM_MID,0,0);

    return bg;
}

static void pages_dots_set(int page){
    if(page<0){
        page=0;
    }
    if(page>1){
        page=1;
    }
    g_ctx.page=page;
    if(g_ctx.dot_notify!=NULL){
        lv_obj_set_style_bg_color(g_ctx.dot_notify,
                                  ui_theme_color(page==0 ? UI_COLOR_ACCENT
                                                         : UI_COLOR_TEXT_MUTED),0);
    }
    if(g_ctx.dot_action!=NULL){
        lv_obj_set_style_bg_color(g_ctx.dot_action,
                                  ui_theme_color(page==1 ? UI_COLOR_ACCENT
                                                         : UI_COLOR_TEXT_MUTED),0);
    }
}

static void notify_bar_theme_cb(void *user_data){
    (void)user_data;

    if(g_ctx.volume_fill!=NULL){
        lv_obj_set_style_bg_color(g_ctx.volume_fill,
                                  ui_theme_color(UI_COLOR_ACCENT),0);
    }
    pages_dots_set(g_ctx.page);
    notify_list_rebuild();
}

static void pages_update_dots(void){
    if(g_ctx.pages_wrap==NULL){
        return;
    }
    int page=g_ctx.page;
    lv_coord_t w=lv_obj_get_width(g_ctx.pages_wrap);
    if(w>0){
        lv_coord_t sx=lv_obj_get_scroll_x(g_ctx.pages_wrap);
        page=(int)((sx+w/2)/w);
        if(page<0) page=0;
        if(page>1) page=1;
    }
    if(page!=g_ctx.page){
        pages_dots_set(page);
    }
}

static void pages_scroll_event_cb(lv_event_t *e){
    lv_event_code_t code=lv_event_get_code(e);
    if(code==LV_EVENT_SCROLL || code==LV_EVENT_SCROLL_END){
        pages_update_dots();
    }
}

static void pages_set_page(int page){
    if(g_ctx.pages_wrap==NULL){
        return;
    }
    if(page<0) page=0;
    if(page>1) page=1;
    lv_obj_update_layout(g_ctx.pages_wrap);
    lv_coord_t w=lv_obj_get_width(g_ctx.pages_wrap);
    if(w>0){
        lv_obj_scroll_to_x(g_ctx.pages_wrap,(lv_coord_t)page*w,LV_ANIM_OFF);
    }
    pages_dots_set(page);
}

static void notify_page_build(lv_obj_t *parent){
    const lv_font_t *small=ui_fonts_lv_font(UI_FONT_SMALL);

    g_ctx.notify_page=lv_obj_create(parent);
    lv_obj_remove_style_all(g_ctx.notify_page);
    lv_obj_clear_flag(g_ctx.notify_page,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_ctx.notify_page,LV_OBJ_FLAG_SNAPPABLE);
    lv_obj_set_width(g_ctx.notify_page,LV_PCT(100));
    lv_obj_set_height(g_ctx.notify_page,LV_PCT(100));
    lv_obj_set_flex_flow(g_ctx.notify_page,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(g_ctx.notify_page,6,0);

    lv_obj_t *notify_header=lv_obj_create(g_ctx.notify_page);
    lv_obj_remove_style_all(notify_header);
    lv_obj_clear_flag(notify_header,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_width(notify_header,LV_PCT(100));
    lv_obj_set_height(notify_header,28);
    lv_obj_set_flex_flow(notify_header,LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(notify_header,LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(notify_header,6,0);

    lv_obj_t *notify_title=lv_label_create(notify_header);
    lv_obj_clear_flag(notify_title,LV_OBJ_FLAG_CLICKABLE);
    lv_label_set_text(notify_title,"通知");
    lv_obj_set_flex_grow(notify_title,1);
    lv_obj_set_style_text_color(notify_title,
                                ui_theme_color(UI_COLOR_TEXT),0);
    if(small!=NULL){
        lv_obj_set_style_text_font(notify_title,small,0);
    }

    bar_button_create(notify_header,"清空",notify_clear_clicked_cb,NULL,64,28);

    g_ctx.list=lv_obj_create(g_ctx.notify_page);
    lv_obj_remove_style_all(g_ctx.list);
    lv_obj_add_flag(g_ctx.list,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_width(g_ctx.list,LV_PCT(100));
    lv_obj_set_flex_grow(g_ctx.list,1);
    lv_obj_set_flex_flow(g_ctx.list,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(g_ctx.list,NOTIFY_CARD_GAP,0);
    lv_obj_set_scroll_dir(g_ctx.list,LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_ctx.list,LV_SCROLLBAR_MODE_OFF);
}

static void volume_bar_cb(uint8_t percent,void *user){
    ESP_LOGI(TAG,"%d",percent);
}

static void action_page_build(lv_obj_t *parent){
    const lv_font_t *small=ui_fonts_lv_font(UI_FONT_SMALL);

    g_ctx.action_page=lv_obj_create(parent);
    lv_obj_remove_style_all(g_ctx.action_page);
    lv_obj_clear_flag(g_ctx.action_page,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_ctx.action_page,LV_OBJ_FLAG_SNAPPABLE);
    lv_obj_set_width(g_ctx.action_page,LV_PCT(100));
    lv_obj_set_height(g_ctx.action_page,LV_PCT(100));
    lv_obj_set_flex_flow(g_ctx.action_page,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(g_ctx.action_page,6,0);

    lv_obj_t *action_header=lv_obj_create(g_ctx.action_page);
    lv_obj_remove_style_all(action_header);
    lv_obj_clear_flag(action_header,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_width(action_header,LV_PCT(100));
    lv_obj_set_height(action_header,28);
    lv_obj_set_flex_flow(action_header,LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(action_header,LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);

    lv_obj_t *action_title=lv_label_create(action_header);
    lv_obj_clear_flag(action_title,LV_OBJ_FLAG_CLICKABLE);
    lv_label_set_text(action_title,"操作");
    lv_obj_set_style_text_color(action_title,
                                ui_theme_color(UI_COLOR_TEXT),0);
    if(small!=NULL){
        lv_obj_set_style_text_font(action_title,small,0);
    }

    lv_obj_t *actions_body=lv_obj_create(g_ctx.action_page);
    lv_obj_remove_style_all(actions_body);
    lv_obj_clear_flag(actions_body,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_width(actions_body,LV_PCT(100));
    lv_obj_set_flex_grow(actions_body,1);
    lv_obj_set_flex_flow(actions_body,LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(actions_body,8,0);
    lv_obj_set_style_pad_column(actions_body,8,0);

    bar_button_create(actions_body,"设置",settings_clicked_cb,NULL,64,64);   
    vfill_bar_create(actions_body,"声音",volume_bar_cb,NULL,60,32,64);                                 
}

void ui_notify_bar_init(void){
    if(g_ctx.is_init){
        ESP_LOGW(TAG,"状态栏已初始化");
        return;
    }

    ui_fonts_prewarm(UI_FONT_DATE,NOTIFY_TEXT);
    ui_fonts_prewarm(UI_FONT_SMALL,"通知操作进入设置");

    g_ctx.is_open=false;
    g_ctx.page=0;
    g_ctx.panel_h=PANEL_H;
    g_ctx.panel_open_y=PANEL_OPEN_Y;
    g_ctx.panel_closed_y=PANEL_CLOSED_Y;
    g_ctx.is_init=true;

    lv_obj_t *root=lv_layer_top();
    lv_obj_clear_flag(root,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(root,LV_SCROLLBAR_MODE_OFF);

    g_ctx.scrim=lv_obj_create(root);
    clear_default_style(g_ctx.scrim);
    lv_obj_clear_flag(g_ctx.scrim,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(g_ctx.scrim,LV_PCT(100),LV_PCT(100));
    lv_obj_set_style_bg_color(g_ctx.scrim,ui_theme_color(UI_COLOR_SCRIM),0);
    lv_obj_set_style_bg_opa(g_ctx.scrim,LV_OPA_50,0);
    lv_obj_add_event_cb(g_ctx.scrim,scrim_click_cb,LV_EVENT_CLICKED,NULL);
    lv_obj_add_flag(g_ctx.scrim,LV_OBJ_FLAG_HIDDEN);

    g_ctx.edge=lv_obj_create(root);
    clear_default_style(g_ctx.edge);
    lv_obj_clear_flag(g_ctx.edge,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(g_ctx.edge,LV_PCT(100),12);
    lv_obj_align(g_ctx.edge,LV_ALIGN_TOP_MID,0,0);
    lv_obj_set_style_bg_opa(g_ctx.edge,LV_OPA_0,0);
    lv_obj_add_event_cb(g_ctx.edge,notify_bar_drag_event_cb,LV_EVENT_ALL,NULL);

    g_ctx.top_fill=lv_obj_create(root);
    lv_obj_remove_style_all(g_ctx.top_fill);
    lv_obj_clear_flag(g_ctx.top_fill,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_ctx.top_fill,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(g_ctx.top_fill,LV_PCT(100),PANEL_H);
    lv_obj_set_pos(g_ctx.top_fill,0,0);
    lv_obj_set_style_bg_color(g_ctx.top_fill,
                              ui_theme_color(UI_COLOR_SURFACE_ALT),0);
    lv_obj_set_style_bg_opa(g_ctx.top_fill,LV_OPA_COVER,0);
    lv_obj_add_flag(g_ctx.top_fill,LV_OBJ_FLAG_HIDDEN);

    g_ctx.panel=create_panel();
    lv_obj_add_flag(g_ctx.panel,LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_pad_all(g_ctx.panel,8,0);
    lv_obj_set_style_pad_top(g_ctx.panel,PANEL_RADIUS,0);
    lv_obj_set_flex_flow(g_ctx.panel,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_ctx.panel,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(g_ctx.panel,6,0);

    g_ctx.pages_wrap=lv_obj_create(g_ctx.panel);
    lv_obj_remove_style_all(g_ctx.pages_wrap);
    lv_obj_add_flag(g_ctx.pages_wrap,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_width(g_ctx.pages_wrap,LV_PCT(100));
    lv_obj_set_flex_grow(g_ctx.pages_wrap,1);
    lv_obj_set_flex_flow(g_ctx.pages_wrap,LV_FLEX_FLOW_ROW);
    lv_obj_set_scroll_dir(g_ctx.pages_wrap,LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(g_ctx.pages_wrap,LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_snap_x(g_ctx.pages_wrap,LV_SCROLL_SNAP_START);
    lv_obj_add_event_cb(g_ctx.pages_wrap,pages_scroll_event_cb,
                        LV_EVENT_SCROLL,NULL);
    lv_obj_add_event_cb(g_ctx.pages_wrap,pages_scroll_event_cb,
                        LV_EVENT_SCROLL_END,NULL);

    notify_page_build(g_ctx.pages_wrap);
    action_page_build(g_ctx.pages_wrap);

    lv_obj_t *dots=lv_obj_create(g_ctx.panel);
    lv_obj_remove_style_all(dots);
    lv_obj_clear_flag(dots,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(dots,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_width(dots,LV_PCT(100));
    lv_obj_set_height(dots,5);
    lv_obj_set_flex_flow(dots,LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dots,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(dots,6,0);

    g_ctx.dot_notify=lv_obj_create(dots);
    lv_obj_remove_style_all(g_ctx.dot_notify);
    lv_obj_clear_flag(g_ctx.dot_notify,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_ctx.dot_notify,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(g_ctx.dot_notify,5,5);
    lv_obj_set_style_radius(g_ctx.dot_notify,3,0);
    lv_obj_set_style_bg_opa(g_ctx.dot_notify,LV_OPA_COVER,0);

    g_ctx.dot_action=lv_obj_create(dots);
    lv_obj_remove_style_all(g_ctx.dot_action);
    lv_obj_clear_flag(g_ctx.dot_action,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_ctx.dot_action,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(g_ctx.dot_action,5,5);
    lv_obj_set_style_radius(g_ctx.dot_action,3,0);
    lv_obj_set_style_bg_opa(g_ctx.dot_action,LV_OPA_COVER,0);
    pages_dots_set(0);

    g_ctx.handle=lv_obj_create(g_ctx.panel);
    lv_obj_clear_flag(g_ctx.handle,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(g_ctx.handle,40,6);
    lv_obj_set_style_radius(g_ctx.handle,3,0);
    lv_obj_set_style_bg_color(g_ctx.handle,
                              ui_theme_color(UI_COLOR_TEXT_MUTED),0);
    lv_obj_add_event_cb(g_ctx.handle,notify_bar_drag_event_cb,LV_EVENT_ALL,NULL);

    g_ctx.last_ver=0xFFFFFFFF;
    ui_theme_add_listener(notify_bar_theme_cb,NULL);
    g_ctx.timer=lv_timer_create(notify_bar_timer_cb,NOTIFY_TICK_MS,NULL);
    notify_list_rebuild();

    ESP_LOGI(TAG,"状态栏初始化完成");
}

static void scrim_click_cb(lv_event_t *e){
    (void)e;
    ui_notify_bar_close();
}

static void settings_clicked_cb(lv_event_t *e){
    (void)e;
    ui_notify_bar_close();
    settings_page_show(lv_scr_act());
}

static void notify_refresh_async_cb(void *user){
    (void)user;
    ui_notify_bar_refresh();
}

static void notify_row_click_cb(lv_event_t *e){
    uint32_t id=(uint32_t)(uintptr_t)lv_event_get_user_data(e);
    if(notify_mark_read(id)){
        lv_async_call(notify_refresh_async_cb,NULL);
    }
}

static void notify_clear_clicked_cb(lv_event_t *e){
    (void)e;
    notify_clear();
    ui_notify_bar_refresh();
}

static void notify_bar_timer_cb(lv_timer_t *timer){
    (void)timer;
    notify_tick();
    if(g_ctx.is_open){
        ui_notify_bar_refresh();
    }
}

static void notify_list_rebuild(void){
    if(g_ctx.list==NULL){
        return;
    }
    lv_obj_clean(g_ctx.list);
    g_ctx.last_ver=notify_version();

    notify_msg_t msgs[NOTIFY_LIST_MAX];
    size_t n=notify_snapshot(msgs,NOTIFY_LIST_MAX);
    const lv_font_t *small=ui_fonts_lv_font(UI_FONT_SMALL);

    if(n==0){
        lv_obj_t *empty=lv_label_create(g_ctx.list);
        lv_label_set_text(empty,"暂无通知");
        lv_obj_set_style_text_color(empty,
                                    ui_theme_color(UI_COLOR_TEXT_MUTED),0);
        if(small!=NULL){
            lv_obj_set_style_text_font(empty,small,0);
        }
        return;
    }

    for(size_t i=0;i<n;i++){
        notify_msg_t *m=&msgs[i];
        lv_obj_t *row=lv_obj_create(g_ctx.list);
        lv_obj_remove_style_all(row);
        lv_obj_set_width(row,LV_PCT(100));
        lv_obj_set_height(row,LV_SIZE_CONTENT);
        lv_obj_clear_flag(row,LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(row,8,0);
        lv_obj_set_style_bg_color(row,ui_theme_color(UI_COLOR_SURFACE),0);
        lv_obj_set_style_bg_opa(row,LV_OPA_COVER,0);
        lv_obj_set_style_pad_all(row,NOTIFY_CARD_PAD,0);
        lv_obj_set_flex_flow(row,LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(row,2,0);

        lv_obj_t *header=lv_obj_create(row);
        lv_obj_remove_style_all(header);
        lv_obj_clear_flag(header,LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(header,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_width(header,LV_PCT(100));
        lv_obj_set_height(header,LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(header,LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(header,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(header,6,0);

        lv_obj_t *dot=lv_obj_create(header);
        lv_obj_remove_style_all(dot);
        lv_obj_clear_flag(dot,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(dot,6,6);
        lv_obj_set_style_radius(dot,3,0);
        lv_obj_set_style_bg_color(dot,ui_theme_color(UI_COLOR_ACCENT),0);
        lv_obj_set_style_bg_opa(dot,LV_OPA_COVER,0);
        if(m->flags&NOTIFY_FLAG_READ){
            lv_obj_add_flag(dot,LV_OBJ_FLAG_HIDDEN);
        }

        lv_obj_t *title=lv_label_create(header);
        lv_obj_clear_flag(title,LV_OBJ_FLAG_CLICKABLE);
        lv_label_set_text(title,m->title);
        lv_label_set_long_mode(title,LV_LABEL_LONG_WRAP);
        lv_obj_set_height(title,LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(title,1);
        lv_obj_set_style_text_color(title,ui_theme_color(UI_COLOR_TEXT),0);
        if(small!=NULL){
            lv_obj_set_style_text_font(title,small,0);
        }

        char tbuf[8];
        if(m->ts>0){
            time_t t=(time_t)m->ts;
            struct tm tm_now;
            localtime_r(&t,&tm_now);
            snprintf(tbuf,sizeof(tbuf),"%02d:%02d",tm_now.tm_hour,tm_now.tm_min);
        }else{
            strcpy(tbuf,"--:--");
        }
        lv_obj_t *time_label=lv_label_create(header);
        lv_obj_clear_flag(time_label,LV_OBJ_FLAG_CLICKABLE);
        lv_label_set_text(time_label,tbuf);
        lv_obj_set_style_text_color(time_label,
                                    ui_theme_color(UI_COLOR_TEXT_MUTED),0);
        if(small!=NULL){
            lv_obj_set_style_text_font(time_label,small,0);
        }

        lv_obj_t *body=lv_label_create(row);
        lv_obj_clear_flag(body,LV_OBJ_FLAG_CLICKABLE);
        lv_label_set_text(body,m->body);
        lv_label_set_long_mode(body,LV_LABEL_LONG_WRAP);
        lv_obj_set_width(body,LV_PCT(100));
        lv_obj_set_height(body,LV_SIZE_CONTENT);
        lv_obj_set_style_text_color(body,
                                    ui_theme_color(UI_COLOR_TEXT_DIM),0);
        if(small!=NULL){
            lv_obj_set_style_text_font(body,small,0);
        }

        lv_obj_add_event_cb(row,notify_row_click_cb,LV_EVENT_CLICKED,
                            (void *)(uintptr_t)m->id);
    }
}

static void scrim_show(void){
    if(lv_obj_has_flag(g_ctx.scrim,LV_OBJ_FLAG_HIDDEN)){
        lv_obj_clear_flag(g_ctx.scrim,LV_OBJ_FLAG_HIDDEN);
    }
}

static void scrim_hide(void){
    if(!lv_obj_has_flag(g_ctx.scrim,LV_OBJ_FLAG_HIDDEN)){
        lv_obj_add_flag(g_ctx.scrim,LV_OBJ_FLAG_HIDDEN);
    }
}

static void panel_fill_update(lv_coord_t y){
    if(g_ctx.top_fill==NULL){
        return;
    }

    if(y>g_ctx.panel_open_y){
        lv_obj_clear_flag(g_ctx.top_fill,LV_OBJ_FLAG_HIDDEN);
    }else{
        lv_obj_add_flag(g_ctx.top_fill,LV_OBJ_FLAG_HIDDEN);
    }
}

static void panel_set_y(lv_coord_t y){
    lv_obj_set_y(g_ctx.panel,y);
    lv_obj_move_to(g_ctx.panel,0,y);
    panel_fill_update(y);
}

static void anim_panel_cb(void *var,int32_t v){
    (void)var;
    panel_set_y((lv_coord_t)v);
}

static void panel_anim_ready_cb(lv_anim_t *a){
    (void)a;
    if(!g_ctx.is_open){
        scrim_hide();
        lv_obj_add_flag(g_ctx.panel,LV_OBJ_FLAG_HIDDEN);
    }
}

static void snap_to(bool open){
    if(!g_ctx.is_init || g_ctx.panel==NULL){
        return;
    }

    lv_coord_t current=lv_obj_get_y(g_ctx.panel);
    lv_coord_t target=open?g_ctx.panel_open_y:g_ctx.panel_closed_y;

    if(current==target){
        g_ctx.is_open=open;
        panel_fill_update(current);
        if(open){
            lv_obj_clear_flag(g_ctx.panel,LV_OBJ_FLAG_HIDDEN);
            scrim_show();
        }else{
            scrim_hide();
            lv_obj_add_flag(g_ctx.panel,LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }

    if(open){
        lv_obj_clear_flag(g_ctx.panel,LV_OBJ_FLAG_HIDDEN);
        scrim_show();
    }
    g_ctx.is_open=open;

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a,g_ctx.panel);
    lv_anim_set_exec_cb(&a,anim_panel_cb);
    lv_anim_set_time(&a,180);
    lv_anim_set_values(&a,current,target);
    lv_anim_set_path_cb(&a,lv_anim_path_ease_out);
    lv_anim_set_ready_cb(&a,panel_anim_ready_cb);
    lv_anim_start(&a);
}

void ui_notify_bar_open(void){
    pages_set_page(0);
    ui_notify_bar_refresh();
    snap_to(true);
}

void ui_notify_bar_close(void){
    snap_to(false);
}

static void notify_bar_drag_event_cb(lv_event_t *e){
    lv_event_code_t code=lv_event_get_code(e);
    lv_indev_t *indev=lv_indev_get_act();
    lv_point_t point;
    lv_coord_t panel_y;
    lv_coord_t dy;

    if(!g_ctx.is_init || !indev){
        return;
    }
    if(code==LV_EVENT_PRESSED){
        lv_anim_del(g_ctx.panel,anim_panel_cb);
        lv_indev_get_point(indev,&g_ctx.drag_start);
        if(!g_ctx.is_open && lv_event_get_target(e)==g_ctx.edge){
            lv_coord_t w=lv_obj_get_width(lv_layer_top());
            pages_set_page(g_ctx.drag_start.x>=w/2 ? 1 : 0);
        }
        g_ctx.drag_start_y=lv_obj_get_y(g_ctx.panel);
        g_ctx.is_dragging=true;
    }else if(code==LV_EVENT_PRESSING && g_ctx.is_dragging){
        lv_indev_get_point(indev,&point);
        dy=point.y-g_ctx.drag_start.y;

        lv_coord_t target_y=g_ctx.drag_start_y+dy;
        lv_coord_t open_y=g_ctx.panel_open_y;
        lv_coord_t closed_y=g_ctx.panel_closed_y;

        if(target_y<=closed_y){
            //往上超界，阻尼
            lv_coord_t extra=closed_y-target_y;
            panel_y=closed_y-extra*3/10;
        }else if(target_y>=open_y){
            //往下超界，阻尼并用白条填补顶部空隙
            lv_coord_t extra=target_y-open_y;
            panel_y=open_y+extra*3/10;
            if(panel_y>open_y+PANEL_OVERSCROLL_MAX){
                panel_y=open_y+PANEL_OVERSCROLL_MAX;
            }
        }else{
            panel_y=target_y;
        }

        lv_obj_clear_flag(g_ctx.panel,LV_OBJ_FLAG_HIDDEN);
        panel_set_y(panel_y);

        //遮罩同步，只在首次露出时显示，避免每帧全屏重绘
        if(panel_y>closed_y){
            scrim_show();
        }
    }else if(code==LV_EVENT_RELEASED || code==LV_EVENT_PRESS_LOST){
        if(!g_ctx.is_dragging){
            return;
        }
        g_ctx.is_dragging=false;

        lv_coord_t panel_y=lv_obj_get_y(g_ctx.panel);
        const lv_coord_t threshold=g_ctx.panel_h*35/100;
        bool target_open;

        if(panel_y<g_ctx.panel_closed_y){
            panel_y=g_ctx.panel_closed_y;
        }else if(panel_y>g_ctx.panel_open_y){
            panel_y=g_ctx.panel_open_y;
        }

        lv_coord_t show_h=panel_y-g_ctx.panel_closed_y;
        if(!g_ctx.is_open){
            target_open=show_h>threshold;
        }else{
            target_open=show_h>(g_ctx.panel_h-threshold);
        }

        snap_to(target_open);
    }
}

void ui_notify_bar_refresh(void){
    if(!g_ctx.is_init || g_ctx.list==NULL){
        return;
    }
    if(notify_version()!=g_ctx.last_ver){
        notify_list_rebuild();
    }
}
bool ui_notify_bar_is_open(void){
    return g_ctx.is_open;
}
void ui_notify_bar_deinit(void){
    if(g_ctx.timer!=NULL){
        lv_timer_del(g_ctx.timer);
        g_ctx.timer=NULL;
    }
    g_ctx.is_init=false;
}

static lv_obj_t *create_panel(void){
    lv_obj_t *panel=lv_obj_create(lv_layer_top());
    lv_obj_set_size(panel,LV_PCT(100),PANEL_FULL_H);
    lv_obj_set_pos(panel,0,PANEL_CLOSED_Y);

    lv_obj_set_style_radius(panel,PANEL_RADIUS,0);
    lv_obj_set_style_border_width(panel,0,0);
    lv_obj_set_style_shadow_width(panel,0,0);
    lv_obj_set_style_bg_color(panel,
                              ui_theme_color(UI_COLOR_SURFACE_ALT),0);
    lv_obj_set_style_bg_opa(panel,LV_OPA_COVER,0);
    lv_obj_clear_flag(panel,LV_OBJ_FLAG_SCROLLABLE);

    return panel;
}