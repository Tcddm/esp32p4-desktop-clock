#pragma once

#include <stdbool.h>

#include "lvgl.h"

#include "../controller/music_ctrl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct music_controls_panel music_controls_panel_t;

music_controls_panel_t *music_controls_panel_create(lv_obj_t *parent,music_ctrl_t *ctrl,
                                                     const lv_font_t *font);
void music_controls_panel_destroy(music_controls_panel_t *panel);

lv_obj_t *music_controls_panel_obj(music_controls_panel_t *panel);

bool music_controls_panel_is_shown(const music_controls_panel_t *panel);
void music_controls_panel_show(music_controls_panel_t *panel);
void music_controls_panel_hide(music_controls_panel_t *panel);
void music_controls_panel_toggle(music_controls_panel_t *panel);

void music_controls_panel_update(music_controls_panel_t *panel,const music_ctrl_view_t *view);
void music_controls_panel_set_theme(music_controls_panel_t *panel,const music_theme_t *theme);

#ifdef __cplusplus
}
#endif
