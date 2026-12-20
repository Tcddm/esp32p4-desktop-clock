#pragma once

#include "lvgl.h"

#include "clockui/icon/ui_icons.h"

lv_obj_t *ui_icon_button_create(lv_obj_t *parent,ui_icon_id_t icon,
                                lv_coord_t w,lv_coord_t h,lv_coord_t radius,
                                lv_event_cb_t cb,void *user);
lv_obj_t *ui_back_button_create(lv_obj_t *parent,lv_event_cb_t cb,void *user);
