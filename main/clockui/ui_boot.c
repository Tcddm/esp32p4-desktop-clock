#include "ui_boot.h"

#include "lvgl.h"

static lv_obj_t *g_boot_screen;
static lv_obj_t *g_boot_title;
static lv_obj_t *g_boot_status;
static lv_obj_t *g_boot_bar;

void ui_boot_show(void){
    g_boot_screen=lv_obj_create(NULL);
    lv_obj_set_style_bg_color(g_boot_screen,lv_color_hex(0x0b1020),0);
    lv_obj_set_style_bg_opa(g_boot_screen,LV_OPA_COVER,0);

    g_boot_title=lv_label_create(g_boot_screen);
    lv_label_set_text(g_boot_title,"Clock UI");
    lv_obj_set_style_text_font(g_boot_title,&lv_font_montserrat_48,0);
    lv_obj_set_style_text_color(g_boot_title,lv_color_white(),0);
    lv_obj_align(g_boot_title,LV_ALIGN_CENTER,0,-80);

    g_boot_bar=lv_bar_create(g_boot_screen);
    lv_obj_set_size(g_boot_bar,320,20);
    lv_bar_set_range(g_boot_bar,0,100);
    lv_bar_set_value(g_boot_bar,0,LV_ANIM_OFF);
    lv_obj_align(g_boot_bar,LV_ALIGN_CENTER,0,20);

    g_boot_status=lv_label_create(g_boot_screen);
    lv_label_set_text(g_boot_status,"Waiting SD...");
    lv_obj_set_style_text_font(g_boot_status,&lv_font_montserrat_16,0);
    lv_obj_set_style_text_color(g_boot_status,lv_color_hex(0x90a4ae),0);
    lv_obj_align(g_boot_status,LV_ALIGN_CENTER,0,70);

    lv_scr_load(g_boot_screen);
}

void ui_boot_set_progress(int value,const char *text){
    if(g_boot_bar==NULL){
        return;
    }
    if(value<0) value=0;
    if(value>100) value=100;
    lv_bar_set_value(g_boot_bar,value,LV_ANIM_OFF);
    if(g_boot_status){
        lv_label_set_text_fmt(g_boot_status,"%s %d%%",text,value);
    }
}

void ui_boot_destroy(void){
    if(g_boot_screen){
        lv_obj_del(g_boot_screen);
    }
    g_boot_screen=NULL;
    g_boot_title=NULL;
    g_boot_status=NULL;
    g_boot_bar=NULL;
}
