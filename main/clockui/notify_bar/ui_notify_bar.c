#include "ui_notify_bar.h"
#include "lvgl.h"
#include "core/lv_event.h"
#include "esp_err.h"
#include "esp_log.h"

#include "clockui/font/ui_fonts.h"
#include "clockui/settings/settings_page.h"

static const char *TAG="NOTIFY_BAR";

#define PANEL_H 200
#define PANEL_RADIUS 12
#define PANEL_FULL_H (PANEL_H+PANEL_RADIUS)
#define PANEL_OPEN_Y (-PANEL_RADIUS)
#define PANEL_CLOSED_Y (-PANEL_FULL_H)
#define PANEL_OVERSCROLL_MAX 80
#define PANEL_W 480
#define NOTIFY_TEXT "通知栏 这是一条很长很长的通知文本，用来测试超长文本的来回滚动效果"

typedef struct{
    lv_obj_t *scrim; //全屏遮罩
    lv_obj_t *edge; //顶部手势捕获条
    lv_obj_t *top_fill; //下拉过界时填补顶部空隙
    lv_obj_t *panel; //通知面板容器
    lv_obj_t *handle; //面板顶部拖动条
    lv_obj_t *settings_btn; //设置按钮

    bool is_open;
    bool is_init;
    bool is_dragging;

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

static void clear_default_style(lv_obj_t *obj){
    lv_obj_set_style_radius(obj,0,0);
    lv_obj_set_style_border_width(obj,0,0);
    lv_obj_set_style_shadow_width(obj,0,0);
}


void ui_notify_bar_init(void){
    if(g_ctx.is_init){
        ESP_LOGW(TAG,"状态栏已初始化");
        return;
    }

    ui_fonts_prewarm(UI_FONT_DATE,NOTIFY_TEXT);
    ui_fonts_prewarm(UI_FONT_SMALL,"设置");

    g_ctx.is_open=false;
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
    lv_obj_set_style_bg_color(g_ctx.scrim,lv_color_black(),0);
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
    lv_obj_set_style_bg_color(g_ctx.top_fill,lv_color_white(),0);
    lv_obj_set_style_bg_opa(g_ctx.top_fill,LV_OPA_COVER,0);
    lv_obj_add_flag(g_ctx.top_fill,LV_OBJ_FLAG_HIDDEN);

    g_ctx.panel=create_panel();
    lv_obj_add_flag(g_ctx.panel,LV_OBJ_FLAG_HIDDEN);

    g_ctx.handle=lv_obj_create(g_ctx.panel);
    lv_obj_clear_flag(g_ctx.handle,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(g_ctx.handle,40,6);
    lv_obj_align(g_ctx.handle,LV_ALIGN_BOTTOM_MID,0,8);
    lv_obj_set_style_radius(g_ctx.handle,3,0);
    lv_obj_set_style_bg_color(g_ctx.handle,lv_palette_main(LV_PALETTE_GREY),0);
    lv_obj_add_event_cb(g_ctx.handle,notify_bar_drag_event_cb,LV_EVENT_ALL,NULL);
    lv_obj_add_flag(g_ctx.handle,LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *settings_btn=lv_btn_create(g_ctx.panel);
    g_ctx.settings_btn=settings_btn;
    lv_obj_clear_flag(settings_btn,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(settings_btn,64,28);
    lv_obj_align(settings_btn,LV_ALIGN_BOTTOM_RIGHT,-8,-8);
    lv_obj_set_style_bg_color(settings_btn,lv_color_hex(0x22314a),0);
    lv_obj_set_style_radius(settings_btn,8,0);
    lv_obj_set_style_shadow_width(settings_btn,0,0);
    lv_obj_t *settings_label=lv_label_create(settings_btn);
    lv_label_set_text(settings_label,"设置");
    lv_obj_set_style_text_color(settings_label,lv_color_hex(0xd8e2ea),0);
    const lv_font_t *small=ui_fonts_lv_font(UI_FONT_SMALL);
    if(small!=NULL){
        lv_obj_set_style_text_font(settings_label,small,0);
    }
    lv_obj_center(settings_label);
    lv_obj_add_event_cb(settings_btn,settings_clicked_cb,LV_EVENT_CLICKED,NULL);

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
    lv_obj_move_to(g_ctx.panel,0,y);
    panel_fill_update(y);
}

static void anim_panel_cb(void *var,int32_t v){
    (void)var;
    panel_set_y((lv_coord_t)v);
}

static void panel_tools_show(bool show){
    if(g_ctx.handle==NULL){
        return;
    }

    if(show){
        lv_obj_clear_flag(g_ctx.handle,LV_OBJ_FLAG_HIDDEN);
    }else{
        lv_obj_add_flag(g_ctx.handle,LV_OBJ_FLAG_HIDDEN);
    }
}

static void panel_anim_ready_cb(lv_anim_t *a){
    (void)a;
    if(g_ctx.is_open){
        panel_tools_show(true);
    }else{
        panel_tools_show(false);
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
            panel_tools_show(true);
            scrim_show();
        }else{
            panel_tools_show(false);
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

}
bool ui_notify_bar_is_open(void){
    return g_ctx.is_open;
}
void ui_notify_bar_deinit(void){

}

static lv_obj_t *create_panel(void){
    lv_obj_t *panel=lv_obj_create(lv_layer_top());
    lv_obj_set_size(panel,LV_PCT(100),PANEL_FULL_H);
    lv_obj_align(panel,LV_ALIGN_TOP_MID,0,PANEL_CLOSED_Y);

    lv_obj_set_style_radius(panel,PANEL_RADIUS,0);
    lv_obj_set_style_border_width(panel,0,0);
    lv_obj_set_style_shadow_width(panel,0,0);
    lv_obj_set_style_bg_color(panel,lv_color_white(),0);
    lv_obj_set_style_bg_opa(panel,LV_OPA_COVER,0);
    lv_obj_clear_flag(panel,LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *label=lv_label_create(panel);
    lv_obj_set_width(label,PANEL_W-60);
    lv_label_set_long_mode(label,LV_LABEL_LONG_SCROLL);
    lv_obj_set_style_anim_speed(label,80,0);
    lv_label_set_text(label,NOTIFY_TEXT);
    const lv_font_t *font=ui_fonts_lv_font(UI_FONT_DATE);
    if(font!=NULL){
        lv_obj_set_style_text_font(label,font,0);
    }
    lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_LEFT,0);
    lv_obj_set_style_text_color(label,lv_color_black(),0);
    lv_obj_align(label,LV_ALIGN_CENTER,0,0);

    return panel;
}