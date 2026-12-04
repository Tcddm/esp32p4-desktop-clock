#include "ui_notify_bar.h"
#include "lvgl.h"
#include "core/lv_event.h"
#include "esp_err.h"
#include "esp_log.h"

static const char *TAG="NOTIFY_BAR";

#define FONT_TIME_SIZE 24
#define FONT_TIME_CACHE (24*1024)
#define PANEL_H 200

typedef struct{
    lv_obj_t *scrim; //全屏遮罩
    lv_obj_t *edge; //顶部手势捕获条
    lv_obj_t *panel; //通知面板容器
    lv_obj_t *handle; //面板顶部拖动条

    lv_font_t *font_time;

    bool is_open;
    bool is_init;
    bool is_dragging;

    lv_coord_t panel_h;
    lv_point_t drag_start;
    lv_coord_t drag_start_y;
} bar_ctx_t;

static bar_ctx_t g_ctx;

static esp_err_t create_fonts(const uint8_t *ttf_data,size_t ttf_size){
    g_ctx.font_time=lv_tiny_ttf_create_data_ex(ttf_data,ttf_size,FONT_TIME_SIZE,FONT_TIME_CACHE);
    if(g_ctx.font_time==NULL){
        return ESP_FAIL;
    }
    return ESP_OK;
}

static void notify_bar_drag_event_cb(lv_event_t *e);
static void scrim_click_cb(lv_event_t *e);
static lv_obj_t *create_panel(void);

static void clear_default_style(lv_obj_t *obj){
    lv_obj_set_style_radius(obj,0,0);
    lv_obj_set_style_border_width(obj,0,0);
    lv_obj_set_style_shadow_width(obj,0,0);
}


void ui_notify_bar_init(const uint8_t *ttf_data,size_t ttf_size){
    if(g_ctx.is_init){
        ESP_LOGW(TAG,"状态栏已初始化");
        return;
    }
    if(create_fonts(ttf_data,ttf_size)!=ESP_OK){
        ESP_LOGE(TAG,"字体创建失败");
        return;
    }

    g_ctx.is_open=false;
    g_ctx.panel_h=PANEL_H;
    g_ctx.is_init=true;

    lv_obj_t *root=lv_layer_top();

    g_ctx.scrim=lv_obj_create(root);
    clear_default_style(g_ctx.scrim);
    lv_obj_set_size(g_ctx.scrim,LV_PCT(100),LV_PCT(100));
    lv_obj_set_style_bg_color(g_ctx.scrim,lv_color_black(),0);
    lv_obj_set_style_bg_opa(g_ctx.scrim,LV_OPA_50,0);
    lv_obj_add_event_cb(g_ctx.scrim,scrim_click_cb,LV_EVENT_CLICKED,NULL);
    lv_obj_add_flag(g_ctx.scrim,LV_OBJ_FLAG_HIDDEN);

    g_ctx.edge=lv_obj_create(root);
    clear_default_style(g_ctx.edge);
    lv_obj_set_size(g_ctx.edge,LV_PCT(100),12);
    lv_obj_align(g_ctx.edge,LV_ALIGN_TOP_MID,0,0);
    lv_obj_set_style_bg_opa(g_ctx.edge,LV_OPA_0,0);
    lv_obj_add_event_cb(g_ctx.edge,notify_bar_drag_event_cb,LV_EVENT_ALL,NULL);

    g_ctx.panel=create_panel();

    g_ctx.handle=lv_obj_create(g_ctx.panel);
    lv_obj_set_size(g_ctx.handle,40,6);
    lv_obj_align(g_ctx.handle,LV_ALIGN_BOTTOM_MID,0,8);
    lv_obj_set_style_radius(g_ctx.handle,3,0);
    lv_obj_set_style_bg_color(g_ctx.handle,lv_palette_main(LV_PALETTE_GREY),0);
    lv_obj_add_event_cb(g_ctx.handle,notify_bar_drag_event_cb,LV_EVENT_ALL,NULL);

    ESP_LOGI(TAG,"状态栏初始化完成");
}

static void scrim_click_cb(lv_event_t *e){
    (void)e;
    ui_notify_bar_close();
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

static void anim_panel_cb(void *var,int32_t v){
    lv_obj_set_y((lv_obj_t *)var,v);
}

static void panel_anim_ready_cb(lv_anim_t *a){
    (void)a;
    if(!g_ctx.is_open){
        scrim_hide();
    }
}

static void snap_to(bool open){
    if(!g_ctx.is_init || g_ctx.panel==NULL){
        return;
    }

    lv_coord_t current=lv_obj_get_y(g_ctx.panel);
    lv_coord_t target=open?0:-g_ctx.panel_h;

    if(current==target){
        g_ctx.is_open=open;
        if(open){
            scrim_show();
        }else{
            scrim_hide();
        }
        return;
    }

    if(open){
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

        if(target_y<=-g_ctx.panel_h){
            //往上超界，阻尼
            lv_coord_t extra=-g_ctx.panel_h-target_y;
            panel_y=-g_ctx.panel_h-extra*3/10;
        }else if(target_y>=0){
            //往下超过全开位置，阻尼
            lv_coord_t extra=target_y;
            panel_y=extra*3/10;
        }else{
            panel_y=target_y;
        }

        lv_obj_set_y(g_ctx.panel,panel_y);

        //遮罩同步，只在首次露出时显示，避免每帧全屏重绘
        if(panel_y>-g_ctx.panel_h){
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

        if(panel_y>0){
            panel_y=0;
        }else if(panel_y<-g_ctx.panel_h){
            panel_y=-g_ctx.panel_h;
        }

        lv_coord_t show_h=g_ctx.panel_h+panel_y;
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
    lv_obj_set_y(panel,-PANEL_H);
    lv_obj_set_size(panel,LV_PCT(100),PANEL_H);
    lv_obj_align(panel,LV_ALIGN_TOP_MID,0,-PANEL_H);

    lv_obj_set_style_bg_color(panel,lv_color_white(),0);
    lv_obj_set_style_bg_opa(panel,LV_OPA_COVER,0);
    lv_obj_clear_flag(panel,LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *label=lv_label_create(panel);
    lv_label_set_text(label,"通知栏");
    lv_obj_set_style_text_font(label,g_ctx.font_time,0);
    lv_obj_set_style_text_color(label,lv_color_black(),0);
    lv_obj_align(label,LV_ALIGN_CENTER,0,0);

    return panel;
}