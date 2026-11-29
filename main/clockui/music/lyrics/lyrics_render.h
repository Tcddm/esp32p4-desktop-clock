#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "lvgl.h"
#include "lyrics_engine.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    lv_coord_t font_size;
    lv_coord_t fallback_font_size;
    lv_coord_t translation_font_size;
    lv_coord_t max_width;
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

lyrics_renderer_t *lyrics_renderer_create_from_ttf(const void *ttf_data, size_t ttf_size,
                                                   const lyrics_style_t *style);
lyrics_renderer_t *lyrics_renderer_create(lv_font_t *font, lv_font_t *fallback_font,
                                          lv_font_t *translation_font,
                                          const lyrics_style_t *style);
void lyrics_renderer_destroy(lyrics_renderer_t *renderer);

esp_err_t lyrics_renderer_prepare(lyrics_renderer_t *renderer, const lyrics_doc_t *doc);
int lyrics_renderer_line_count(const lyrics_renderer_t *renderer);

const lv_img_dsc_t *lyrics_renderer_line_img(const lyrics_renderer_t *renderer, int index,
                                             bool translation);
lv_coord_t lyrics_renderer_line_width(const lyrics_renderer_t *renderer, int index,
                                      bool translation);
lv_coord_t lyrics_renderer_line_height(const lyrics_renderer_t *renderer, int index,
                                       bool translation);
lv_coord_t lyrics_renderer_line_offset_x(const lyrics_renderer_t *renderer, int index,
                                         bool translation, uint32_t progress_permille);
bool lyrics_renderer_line_has_translation(const lyrics_renderer_t *renderer, int index);
lv_coord_t lyrics_renderer_translation_gap(const lyrics_renderer_t *renderer);
const lyrics_style_t *lyrics_renderer_style(const lyrics_renderer_t *renderer);

#ifdef __cplusplus
}
#endif
