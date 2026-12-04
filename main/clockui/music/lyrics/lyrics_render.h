#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "lvgl.h"
#include "lyrics_engine.h"

#ifdef __cplusplus
extern "C"{
#endif

typedef struct{
    lv_coord_t font_size;
    lv_coord_t translation_font_size;
    lv_coord_t max_render_width;
    lv_coord_t letter_space;
    lv_coord_t line_space;
    lv_coord_t translation_gap;
    size_t glyph_cache_size;
    lv_color_t color_dim;
    lv_color_t color_normal;
    lv_color_t color_highlight;
} lyrics_style_t;

void lyrics_style_init(lyrics_style_t *style);

typedef struct lyrics_renderer lyrics_renderer_t;

lyrics_renderer_t *lyrics_renderer_create(const void *ttf_data,size_t ttf_size,
                                          const lyrics_style_t *style);

void lyrics_renderer_clean(lyrics_renderer_t *renderer);
void lyrics_renderer_destroy(lyrics_renderer_t *renderer);


esp_err_t lyrics_renderer_prepare(lyrics_renderer_t *renderer,const lyrics_doc_t *doc);

esp_err_t lyrics_renderer_prepare_begin(lyrics_renderer_t *renderer,const lyrics_doc_t *doc);
esp_err_t lyrics_renderer_prepare_step(lyrics_renderer_t *renderer,int focus_index,int max_lines);
bool lyrics_renderer_prepare_done(const lyrics_renderer_t *renderer);
bool lyrics_renderer_line_attempted(const lyrics_renderer_t *renderer,int index);
bool lyrics_renderer_line_rendered(const lyrics_renderer_t *renderer,int index);

esp_err_t lyrics_render_worker_init(void);
void lyrics_renderer_start_job(lyrics_renderer_t *renderer,int focus_index);
void lyrics_renderer_set_focus(lyrics_renderer_t *renderer,int focus_index);
void lyrics_renderer_stop_job(lyrics_renderer_t *renderer);

int lyrics_renderer_line_count(const lyrics_renderer_t *renderer);

const lv_img_dsc_t *lyrics_renderer_line_img(const lyrics_renderer_t *renderer,int index,
                                             bool translation);
lv_coord_t lyrics_renderer_line_width(const lyrics_renderer_t *renderer,int index,
                                      bool translation);
lv_coord_t lyrics_renderer_line_height(const lyrics_renderer_t *renderer,int index,
                                       bool translation);
lv_coord_t lyrics_renderer_line_offset_x(const lyrics_renderer_t *renderer,int index,
                                         bool translation,uint32_t progress_permille);
bool lyrics_renderer_line_has_translation(const lyrics_renderer_t *renderer,int index);
lv_coord_t lyrics_renderer_translation_gap(const lyrics_renderer_t *renderer);
const lyrics_style_t *lyrics_renderer_style(const lyrics_renderer_t *renderer);

lv_coord_t lyrics_renderer_main_line_height(const lyrics_renderer_t *renderer);
lv_coord_t lyrics_renderer_translation_line_height(const lyrics_renderer_t *renderer);
lv_coord_t lyrics_renderer_estimate_width(const lyrics_renderer_t *renderer,
                                          const char *text,bool translation);

#ifdef __cplusplus
}
#endif
