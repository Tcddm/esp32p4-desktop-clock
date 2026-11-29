#include "lyrics_render.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "misc/lv_txt.h"

static const char *TAG = "LYRICS_RENDER";

typedef struct {
    lv_img_dsc_t img;
    uint8_t *data;
    lv_coord_t w;
    lv_coord_t h;
    uint16_t char_count;
    uint16_t *char_x;
} line_bitmap_t;

typedef struct {
    line_bitmap_t main;
    line_bitmap_t translation;
} lyric_bitmap_t;

struct lyrics_renderer {
    lv_font_t *font;
    lv_font_t *font_fallback;
    lv_font_t *font_translation;
    bool owns_fonts;
    lyrics_style_t style;
    lyric_bitmap_t *lines;
    size_t count;
};

static int32_t clamp_i32(int32_t v, int32_t lo, int32_t hi)
{
    if(v < lo) {
        return lo;
    }
    if(v > hi) {
        return hi;
    }
    return v;
}

static void *alloc_mask(size_t size)
{
    void *p = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if(p == NULL) {
        p = heap_caps_malloc(size, MALLOC_CAP_8BIT);
    }
    if(p == NULL) {
        p = malloc(size);
    }
    return p;
}

void lyrics_style_init(lyrics_style_t *style)
{
    if(style == NULL) {
        return;
    }
    style->font_size = 34;
    style->fallback_font_size = 26;
    style->translation_font_size = 22;
    style->max_width = 456;
    style->letter_space = 2;
    style->line_space = 8;
    style->translation_gap = 4;
    style->glyph_cache_size = 96 * 1024;
    style->color_dim = lv_color_hex(0x4a5568);
    style->color_normal = lv_color_hex(0xd8e2ea);
    style->color_highlight = lv_color_hex(0xffd166);
}

static uint32_t text_advance(const lv_font_t *font, const char *text,
                             lv_coord_t letter_space, uint16_t *char_count)
{
    uint32_t i = 0;
    uint32_t n = 0;
    int32_t pen = 0;

    while(text[i] != '\0') {
        uint32_t letter = _lv_txt_encoded_next(text, &i);
        lv_font_glyph_dsc_t g;
        if(lv_font_get_glyph_dsc(font, &g, letter, 0)) {
            pen += (int32_t)g.adv_w + letter_space;
        }
        else {
            pen += letter_space;
        }
        n++;
    }

    if(char_count != NULL) {
        *char_count = (n > 0xFFFFu) ? 0xFFFFu : (uint16_t)n;
    }
    return (pen > 0) ? (uint32_t)pen : 0;
}

static esp_err_t render_text(const lv_font_t *font, const char *text,
                             const lyrics_style_t *style, line_bitmap_t *out)
{
    uint16_t char_count = 0;
    text_advance(font, text, style->letter_space, &char_count);

    const lv_coord_t line_height = font->line_height;
    const lv_coord_t base_line = font->base_line;

    int32_t min_x = INT32_MAX;
    int32_t min_y = INT32_MAX;
    int32_t max_x = INT32_MIN;
    int32_t max_y = INT32_MIN;
    int32_t pen = 0;
    uint32_t i = 0;

    while(text[i] != '\0') {
        uint32_t letter = _lv_txt_encoded_next(text, &i);
        lv_font_glyph_dsc_t g;
        if(lv_font_get_glyph_dsc(font, &g, letter, 0)) {
            if(g.box_w > 0 && g.box_h > 0) {
                int32_t gx = pen + g.ofs_x;
                int32_t gy = (line_height - base_line) - g.box_h - g.ofs_y;
                if(gx < min_x) min_x = gx;
                if(gx + g.box_w > max_x) max_x = gx + g.box_w;
                if(gy < min_y) min_y = gy;
                if(gy + g.box_h > max_y) max_y = gy + g.box_h;
            }
            pen += (int32_t)g.adv_w + style->letter_space;
        }
        else {
            pen += style->letter_space;
        }
    }

    int32_t w = (max_x > min_x) ? (max_x - min_x) : 1;
    int32_t h = (max_y > min_y) ? (max_y - min_y) : 1;
    if(max_x <= min_x) {
        min_x = 0;
    }
    if(max_y <= min_y) {
        min_y = 0;
    }
    if(w > style->max_width) {
        w = style->max_width;
    }

    uint8_t *pixels = (uint8_t *)alloc_mask((size_t)w * (size_t)h);
    if(pixels == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memset(pixels, 0, (size_t)w * (size_t)h);

    uint16_t *char_x = (uint16_t *)malloc(((size_t)char_count + 1) * sizeof(uint16_t));
    if(char_x == NULL) {
        free(pixels);
        return ESP_ERR_NO_MEM;
    }

    i = 0;
    pen = 0;
    uint16_t ci = 0;

    while(text[i] != '\0') {
        if(ci < char_count) {
            char_x[ci] = (uint16_t)clamp_i32(pen - min_x, 0, w);
        }

        uint32_t letter = _lv_txt_encoded_next(text, &i);
        lv_font_glyph_dsc_t g;
        if(lv_font_get_glyph_dsc(font, &g, letter, 0)) {
            if(g.box_w > 0 && g.box_h > 0) {
                const lv_font_t *resolved = (g.resolved_font != NULL) ? g.resolved_font : font;
                const uint8_t *map = lv_font_get_glyph_bitmap(resolved, letter);
                if(map != NULL) {
                    int32_t gx = pen + g.ofs_x - min_x;
                    int32_t gy = (line_height - base_line) - g.box_h - g.ofs_y - min_y;
                    for(int32_t row = 0; row < g.box_h; row++) {
                        int32_t dy = gy + row;
                        if(dy < 0 || dy >= h) {
                            continue;
                        }
                        uint8_t *dst = pixels + (size_t)dy * w;
                        const uint8_t *src = map + (size_t)row * g.box_w;
                        int32_t x0 = (gx < 0) ? 0 : gx;
                        int32_t x1 = gx + g.box_w;
                        if(x1 > w) {
                            x1 = w;
                        }
                        for(int32_t x = x0; x < x1; x++) {
                            uint8_t v = src[x - gx];
                            if(v > dst[x]) {
                                dst[x] = v;
                            }
                        }
                    }
                }
            }
            pen += (int32_t)g.adv_w + style->letter_space;
        }
        else {
            pen += style->letter_space;
        }
        ci++;
    }

    if(char_count > 0) {
        char_x[char_count] = (uint16_t)clamp_i32(pen - min_x, 0, w);
    }

    out->data = pixels;
    out->w = (lv_coord_t)w;
    out->h = (lv_coord_t)h;
    out->char_count = char_count;
    out->char_x = char_x;

    lv_img_dsc_t *img = &out->img;
    memset(img, 0, sizeof(*img));
    img->header.cf = LV_IMG_CF_ALPHA_8BIT;
    img->header.always_zero = 0;
    img->header.reserved = 0;
    img->header.w = (uint32_t)w;
    img->header.h = (uint32_t)h;
    img->data_size = (uint32_t)((size_t)w * (size_t)h);
    img->data = pixels;
    return ESP_OK;
}

static lyrics_renderer_t *renderer_alloc(void)
{
    lyrics_renderer_t *r = (lyrics_renderer_t *)calloc(1, sizeof(*r));
    return r;
}

static const lv_font_t *pick_main_font(const lyrics_renderer_t *renderer, const char *text)
{
    const lv_font_t *font = (renderer->font != NULL) ? renderer->font : renderer->font_fallback;
    if(font == NULL) {
        return NULL;
    }
    if(renderer->font_fallback != NULL && renderer->font_fallback != font) {
        uint32_t width = text_advance(font, text, renderer->style.letter_space, NULL);
        if(width > (uint32_t)renderer->style.max_width) {
            return renderer->font_fallback;
        }
    }
    return font;
}

static const lv_font_t *pick_translation_font(const lyrics_renderer_t *renderer)
{
    if(renderer->font_translation != NULL) {
        return renderer->font_translation;
    }
    if(renderer->font_fallback != NULL) {
        return renderer->font_fallback;
    }
    return renderer->font;
}

lyrics_renderer_t *lyrics_renderer_create_from_ttf(const void *ttf_data, size_t ttf_size,
                                                   const lyrics_style_t *style)
{
    if(ttf_data == NULL || ttf_size == 0 || style == NULL) {
        return NULL;
    }

    lyrics_renderer_t *r = renderer_alloc();
    if(r == NULL) {
        return NULL;
    }
    r->style = *style;

    r->font = lv_tiny_ttf_create_data_ex(ttf_data, ttf_size, style->font_size,
                                         style->glyph_cache_size);
    if(r->font == NULL) {
        ESP_LOGE(TAG, "create primary ttf font failed");
        free(r);
        return NULL;
    }
    r->owns_fonts = true;

    if(style->fallback_font_size > 0 && style->fallback_font_size != style->font_size) {
        r->font_fallback = lv_tiny_ttf_create_data_ex(ttf_data, ttf_size,
                                                      style->fallback_font_size,
                                                      style->glyph_cache_size / 2);
        if(r->font_fallback == NULL) {
            ESP_LOGW(TAG, "create fallback ttf font failed");
        }
    }

    if(style->translation_font_size > 0 &&
       style->translation_font_size != style->font_size &&
       style->translation_font_size != style->fallback_font_size) {
        r->font_translation = lv_tiny_ttf_create_data_ex(ttf_data, ttf_size,
                                                         style->translation_font_size,
                                                         style->glyph_cache_size / 2);
        if(r->font_translation == NULL) {
            ESP_LOGW(TAG, "create translation ttf font failed");
        }
    }
    return r;
}

lyrics_renderer_t *lyrics_renderer_create(lv_font_t *font, lv_font_t *fallback_font,
                                          lv_font_t *translation_font,
                                          const lyrics_style_t *style)
{
    if(font == NULL || style == NULL) {
        return NULL;
    }
    lyrics_renderer_t *r = renderer_alloc();
    if(r == NULL) {
        return NULL;
    }
    r->font = font;
    r->font_fallback = fallback_font;
    r->font_translation = translation_font;
    r->owns_fonts = false;
    r->style = *style;
    return r;
}

void lyrics_renderer_destroy(lyrics_renderer_t *renderer)
{
    if(renderer == NULL) {
        return;
    }
    for(size_t i = 0; i < renderer->count; i++) {
        free(renderer->lines[i].main.data);
        free(renderer->lines[i].main.char_x);
        free(renderer->lines[i].translation.data);
        free(renderer->lines[i].translation.char_x);
    }
    free(renderer->lines);

    if(renderer->owns_fonts) {
        if(renderer->font_translation != NULL) {
            lv_tiny_ttf_destroy(renderer->font_translation);
        }
        if(renderer->font_fallback != NULL) {
            lv_tiny_ttf_destroy(renderer->font_fallback);
        }
        if(renderer->font != NULL) {
            lv_tiny_ttf_destroy(renderer->font);
        }
    }
    free(renderer);
}

esp_err_t lyrics_renderer_prepare(lyrics_renderer_t *renderer, const lyrics_doc_t *doc)
{
    if(renderer == NULL || doc == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    for(size_t i = 0; i < renderer->count; i++) {
        free(renderer->lines[i].main.data);
        free(renderer->lines[i].main.char_x);
        free(renderer->lines[i].translation.data);
        free(renderer->lines[i].translation.char_x);
    }
    free(renderer->lines);
    renderer->lines = NULL;
    renderer->count = 0;

    if(doc->count == 0) {
        return ESP_OK;
    }

    renderer->lines = (lyric_bitmap_t *)calloc(doc->count, sizeof(lyric_bitmap_t));
    if(renderer->lines == NULL) {
        return ESP_ERR_NO_MEM;
    }
    renderer->count = doc->count;

    int64_t t0 = esp_timer_get_time();
    size_t ok_count = 0;
    size_t translation_count = 0;

    for(size_t i = 0; i < doc->count; i++) {
        const lv_font_t *font = pick_main_font(renderer, doc->lines[i].text);
        if(font == NULL) {
            continue;
        }

        esp_err_t err = render_text(font, doc->lines[i].text, &renderer->style,
                                    &renderer->lines[i].main);
        if(err != ESP_OK) {
            ESP_LOGW(TAG, "render line %u failed: %s", (unsigned)i, esp_err_to_name(err));
            continue;
        }
        ok_count++;

        if(doc->lines[i].translation != NULL && doc->lines[i].translation[0] != '\0') {
            const lv_font_t *translation_font = pick_translation_font(renderer);
            if(translation_font != NULL) {
                err = render_text(translation_font, doc->lines[i].translation,
                                  &renderer->style, &renderer->lines[i].translation);
                if(err == ESP_OK) {
                    translation_count++;
                }
                else {
                    ESP_LOGW(TAG, "render translation %u failed: %s",
                             (unsigned)i, esp_err_to_name(err));
                }
            }
        }
    }

    int64_t elapsed_ms = (esp_timer_get_time() - t0) / 1000;
    ESP_LOGI(TAG, "prepared %u/%u lyric lines (%u translations) in %d ms",
             (unsigned)ok_count, (unsigned)doc->count,
             (unsigned)translation_count, (int)elapsed_ms);
    return (ok_count > 0) ? ESP_OK : ESP_FAIL;
}

int lyrics_renderer_line_count(const lyrics_renderer_t *renderer)
{
    return (renderer == NULL) ? 0 : (int)renderer->count;
}

static const line_bitmap_t *line_at(const lyrics_renderer_t *renderer, int index,
                                    bool translation)
{
    if(renderer == NULL || index < 0 || (size_t)index >= renderer->count) {
        return NULL;
    }
    return translation ? &renderer->lines[index].translation : &renderer->lines[index].main;
}

const lv_img_dsc_t *lyrics_renderer_line_img(const lyrics_renderer_t *renderer, int index,
                                             bool translation)
{
    const line_bitmap_t *line = line_at(renderer, index, translation);
    return (line == NULL) ? NULL : &line->img;
}

lv_coord_t lyrics_renderer_line_width(const lyrics_renderer_t *renderer, int index,
                                      bool translation)
{
    const line_bitmap_t *line = line_at(renderer, index, translation);
    return (line == NULL) ? 0 : line->w;
}

lv_coord_t lyrics_renderer_line_height(const lyrics_renderer_t *renderer, int index,
                                       bool translation)
{
    const line_bitmap_t *line = line_at(renderer, index, translation);
    return (line == NULL) ? 0 : line->h;
}

lv_coord_t lyrics_renderer_line_offset_x(const lyrics_renderer_t *renderer, int index,
                                         bool translation, uint32_t progress_permille)
{
    const line_bitmap_t *line = line_at(renderer, index, translation);
    if(line == NULL || line->char_count == 0 || line->char_x == NULL || line->w <= 0) {
        return 0;
    }

    uint32_t p = (progress_permille > 1000) ? 1000 : progress_permille;
    if(p == 0) {
        return 0;
    }
    if(p >= 1000) {
        return line->w;
    }

    uint32_t scaled = p * (uint32_t)line->char_count;
    uint32_t idx = scaled / 1000u;
    uint32_t frac = scaled % 1000u;
    if(idx >= line->char_count) {
        return line->w;
    }

    int32_t x0 = line->char_x[idx];
    int32_t x1 = line->char_x[idx + 1];
    int32_t x = x0 + (int32_t)(((int64_t)(x1 - x0) * frac) / 1000);
    return (lv_coord_t)clamp_i32(x, 0, line->w);
}

bool lyrics_renderer_line_has_translation(const lyrics_renderer_t *renderer, int index)
{
    const line_bitmap_t *line = line_at(renderer, index, true);
    return (line != NULL && line->img.data != NULL && line->w > 0 && line->h > 0);
}

lv_coord_t lyrics_renderer_translation_gap(const lyrics_renderer_t *renderer)
{
    return (renderer == NULL) ? 0 : renderer->style.translation_gap;
}

const lyrics_style_t *lyrics_renderer_style(const lyrics_renderer_t *renderer)
{
    return (renderer == NULL) ? NULL : &renderer->style;
}
