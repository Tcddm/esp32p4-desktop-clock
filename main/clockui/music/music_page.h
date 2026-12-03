#pragma once

#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"

#include "controller/music_ctrl.h"

#ifdef __cplusplus
extern "C" {
#endif

void music_page_show(music_ctrl_t *ctrl,const void *ttf_data,size_t ttf_size,
                     lv_obj_t *back_screen);

#ifdef __cplusplus
}
#endif
