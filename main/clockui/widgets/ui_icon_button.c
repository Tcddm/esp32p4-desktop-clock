#include "ui_icon_button.h"

#include "clockui/theme/ui_theme.h"

lv_obj_t *ui_icon_button_create(lv_obj_t *parent,ui_icon_id_t icon,
                                lv_coord_t w,lv_coord_t h,lv_coord_t radius,
                                lv_event_cb_t cb,void *user){
    lv_obj_t *btn=lv_btn_create(parent);
    lv_obj_clear_flag(btn,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(btn,w,h);
    lv_obj_set_style_bg_color(btn,
                              ui_theme_color(UI_COLOR_SURFACE_HIGH),0);
    lv_obj_set_style_radius(btn,radius,0);
    lv_obj_set_style_shadow_width(btn,0,0);

    const lv_img_dsc_t *src=ui_icon_get(icon);
    if(src!=NULL){
        lv_obj_t *img=lv_img_create(btn);
        lv_img_set_src(img,src);
        lv_obj_center(img);
        lv_obj_set_style_img_recolor(img,
                                     ui_theme_color(UI_COLOR_TEXT_DIM),0);
        lv_obj_set_style_img_recolor_opa(img,LV_OPA_COVER,0);
    }

    if(cb!=NULL){
        lv_obj_add_event_cb(btn,cb,LV_EVENT_CLICKED,user);
    }
    return btn;
}

lv_obj_t *ui_back_button_create(lv_obj_t *parent,lv_event_cb_t cb,void *user){
    lv_obj_t *btn=ui_icon_button_create(parent,UI_ICON_LEFT,32,32,10,cb,user);
    lv_obj_align(btn,LV_ALIGN_TOP_LEFT,8,6);
    return btn;
}
