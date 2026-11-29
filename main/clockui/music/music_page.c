#include "music_page.h"

#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "controller/music_ctrl.h"
#include "lyrics/lyrics_engine.h"
#include "lyrics/lyrics_render.h"
#include "sd/bsp_sd.h"

static const char *TAG = "LYRICS_PAGE";

#define PAGE_W 480
#define PAGE_H 320
#define VIEW_Y 34
#define VIEW_H 216
#define BAR_Y 278
#define MIN_SCROLL_STEP 1

#define DEMO_MP3_PATH "/sdcard/music/demo.mp3"
#define DEMO_LRC_PATH "/sdcard/lyrics/demo.lrc"

static volatile uint32_t g_external_position_ms;
static volatile bool g_external_position_valid;

static const char *DEMO_LRC =
    "[ti:P4 Lyrics Engine]\n"
    "[ar:Clock UI Demo]\n"
    "[00:00.00]夜色温柔 星光落在窗台\n"
    "[00:04.00]风把心事 轻轻吹开\n"
    "[00:08.00]耳机里的旋律 慢慢流淌\n"
    "[00:12.00]把这一刻 写成诗行\n"
    "[00:16.00]就让时间 停在这画面\n"
    "[00:20.00]陪你直到 天亮以前\n";

typedef struct {
    lv_timer_t *timer;
    lv_obj_t *screen;
    lv_obj_t *back_screen;
    lv_obj_t *viewport;
    lv_obj_t *content;
    lv_obj_t *focus;
    lv_obj_t *bar;
    lv_obj_t *time_label;
    lv_font_t *ui_font;
    bool owns_ui_font;
    music_info_t *info;
    lyrics_renderer_t *renderer;
    lyrics_style_t style;
    int count;
    int cur_line;
    lv_obj_t **line_obj;
    lv_obj_t **base_main;
    lv_obj_t **base_trans;
    lv_obj_t **hl_main;
    lv_obj_t **hl_trans;
    lv_coord_t *center_y;
    lv_coord_t *line_h;
    uint8_t *factor;
    lv_coord_t content_y;
    lv_coord_t content_y_target;
    lv_coord_t content_h;
    uint32_t start_us;
    uint32_t duration_ms;
    bool loop;
} demo_ctx_t;

static lv_coord_t clamp_scroll(lv_coord_t y, lv_coord_t content_h)
{
    lv_coord_t min_y = VIEW_H - content_h;
    if(min_y > 0) {
        min_y = 0;
    }
    if(y > 0) {
        y = 0;
    }
    if(y < min_y) {
        y = min_y;
    }
    return y;
}

static lv_obj_t *create_root_screen(void)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0b1020), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    return scr;
}

static lv_obj_t *create_plain_obj(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    return obj;
}

static void add_back_button(lv_obj_t *scr, lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *btn = lv_btn_create(scr);
    lv_obj_set_size(btn, 64, 26);
    lv_obj_align(btn, LV_ALIGN_TOP_LEFT, 8, 6);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x22314a), 0);
    lv_obj_set_style_radius(btn, 8, 0);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user_data);

    lv_obj_t *label = lv_label_create(btn);
    lv_label_set_text(label, "Back");
    lv_obj_set_style_text_font(label, &lv_font_montserrat_14, 0);
    lv_obj_center(label);
}

static void simple_back_cb(lv_event_t *event)
{
    lv_obj_t *back = (lv_obj_t *)lv_event_get_user_data(event);
    lv_scr_load_anim(back, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 250, 0, true);
}

static void show_error_screen(lv_obj_t *back_screen, const char *message)
{
    lv_obj_t *scr = create_root_screen();
    add_back_button(scr, simple_back_cb, back_screen);

    lv_obj_t *label = lv_label_create(scr);
    lv_label_set_text(label, message);
    lv_obj_set_style_text_color(label, lv_color_hex(0xd8e2ea), 0);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(label, PAGE_W - 40);
    lv_obj_center(label);

    lv_scr_load_anim(scr, LV_SCR_LOAD_ANIM_FADE_ON, 250, 0, false);
}

static void demo_back_cb(lv_event_t *event)
{
    demo_ctx_t *ctx = (demo_ctx_t *)lv_event_get_user_data(event);
    if(ctx == NULL) {
        return;
    }
    if(ctx->timer != NULL) {
        lv_timer_del(ctx->timer);
        ctx->timer = NULL;
    }
    lv_scr_load_anim(ctx->back_screen, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 260, 0, true);
}

static void demo_delete_cb(lv_event_t *event)
{
    demo_ctx_t *ctx = (demo_ctx_t *)lv_event_get_user_data(event);
    if(ctx == NULL) {
        return;
    }

    if(ctx->timer != NULL) {
        lv_timer_del(ctx->timer);
        ctx->timer = NULL;
    }

    lyrics_renderer_destroy(ctx->renderer);
    if(ctx->info != NULL) {
        music_info_free(ctx->info);
        free(ctx->info);
    }

    if(ctx->owns_ui_font && ctx->ui_font != NULL) {
        lv_tiny_ttf_destroy(ctx->ui_font);
    }

    free(ctx->line_obj);
    free(ctx->base_main);
    free(ctx->base_trans);
    free(ctx->hl_main);
    free(ctx->hl_trans);
    free(ctx->center_y);
    free(ctx->line_h);
    free(ctx->factor);
    free(ctx);
}

static void create_row(lv_obj_t *line, const lv_img_dsc_t *img,
                       lv_coord_t x, lv_coord_t y, lv_color_t color,
                       lv_color_t highlight_color,
                       lv_obj_t **base_out, lv_obj_t **clip_out)
{
    if(img == NULL || img->data == NULL) {
        return;
    }

    lv_coord_t w = (lv_coord_t)img->header.w;
    lv_coord_t h = (lv_coord_t)img->header.h;
    if(w <= 0 || h <= 0) {
        return;
    }

    lv_obj_t *base = lv_img_create(line);
    lv_img_set_src(base, img);
    lv_obj_set_pos(base, x, y);
    lv_obj_set_size(base, w, h);
    lv_obj_set_style_img_recolor(base, color, 0);
    lv_obj_set_style_img_recolor_opa(base, LV_OPA_COVER, 0);

    lv_obj_t *clip = create_plain_obj(line);
    lv_obj_set_size(clip, 0, h);
    lv_obj_set_pos(clip, x, y);

    lv_obj_t *hi = lv_img_create(clip);
    lv_img_set_src(hi, img);
    lv_obj_set_pos(hi, 0, 0);
    lv_obj_set_size(hi, w, h);
    lv_obj_set_style_img_recolor(hi, highlight_color, 0);
    lv_obj_set_style_img_recolor_opa(hi, LV_OPA_COVER, 0);

    *base_out = base;
    *clip_out = clip;
}

static lv_coord_t line_total_height(const lyrics_renderer_t *renderer, int index)
{
    lv_coord_t h = lyrics_renderer_line_height(renderer, index, false);
    if(h <= 0) {
        h = 1;
    }
    if(lyrics_renderer_line_has_translation(renderer, index)) {
        lv_coord_t trans_h = lyrics_renderer_line_height(renderer, index, true);
        if(trans_h > 0) {
            h += lyrics_renderer_translation_gap(renderer) + trans_h;
        }
    }
    return h;
}

static lv_obj_t *create_line_widget(demo_ctx_t *ctx, int index)
{
    const lv_img_dsc_t *main_img = lyrics_renderer_line_img(ctx->renderer, index, false);
    if(main_img == NULL || main_img->data == NULL) {
        return NULL;
    }

    lv_coord_t main_w = (lv_coord_t)main_img->header.w;
    lv_coord_t main_h = (lv_coord_t)main_img->header.h;
    if(main_w <= 0 || main_h <= 0) {
        return NULL;
    }

    bool has_translation = lyrics_renderer_line_has_translation(ctx->renderer, index);
    const lv_img_dsc_t *trans_img = has_translation
                                    ? lyrics_renderer_line_img(ctx->renderer, index, true)
                                    : NULL;
    lv_coord_t trans_w = (trans_img != NULL) ? (lv_coord_t)trans_img->header.w : 0;
    lv_coord_t trans_h = (trans_img != NULL) ? (lv_coord_t)trans_img->header.h : 0;
    lv_coord_t gap = has_translation ? lyrics_renderer_translation_gap(ctx->renderer) : 0;
    lv_coord_t line_w = (trans_w > main_w) ? trans_w : main_w;
    lv_coord_t line_h = main_h + (has_translation ? (gap + trans_h) : 0);
    if(line_w <= 0 || line_h <= 0) {
        return NULL;
    }

    lv_obj_t *line = create_plain_obj(ctx->content);
    lv_obj_set_size(line, line_w, line_h);
    lv_obj_set_pos(line, (PAGE_W - line_w) / 2, ctx->center_y[index] - line_h / 2);

    create_row(line, main_img, (line_w - main_w) / 2, 0, ctx->style.color_dim,
               ctx->style.color_highlight, &ctx->base_main[index], &ctx->hl_main[index]);

    if(has_translation && trans_img != NULL && trans_img->data != NULL) {
        create_row(line, trans_img, (line_w - trans_w) / 2, main_h + gap,
                   ctx->style.color_dim, ctx->style.color_highlight,
                   &ctx->base_trans[index], &ctx->hl_trans[index]);
    }

    ctx->line_obj[index] = line;
    return line;
}

static void build_page(demo_ctx_t *ctx)
{
    ctx->screen = create_root_screen();

    add_back_button(ctx->screen, demo_back_cb, ctx);

    lv_obj_t *title = lv_label_create(ctx->screen);
    lv_label_set_text(title, (ctx->info->title != NULL) ? ctx->info->title : "Lyrics");
    lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
    lv_obj_set_width(title, PAGE_W - 90);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0x90a4ae), 0);
    lv_obj_set_style_text_font(title, ctx->ui_font, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 8);

    ctx->viewport = create_plain_obj(ctx->screen);
    lv_obj_set_pos(ctx->viewport, 0, VIEW_Y);
    lv_obj_set_size(ctx->viewport, PAGE_W, VIEW_H);

    ctx->focus = create_plain_obj(ctx->viewport);
    lv_obj_set_size(ctx->focus, PAGE_W - 32, 74);
    lv_obj_align(ctx->focus, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_radius(ctx->focus, 16, 0);
    lv_obj_set_style_bg_color(ctx->focus, lv_color_hex(0x17263f), 0);
    lv_obj_set_style_bg_opa(ctx->focus, 90, 0);

    ctx->content = create_plain_obj(ctx->viewport);
    lv_obj_set_pos(ctx->content, 0, 0);
    lv_obj_set_size(ctx->content, PAGE_W, ctx->content_h);

    for(int i = 0; i < ctx->count; i++) {
        create_line_widget(ctx, i);
    }

    ctx->bar = lv_bar_create(ctx->screen);
    lv_obj_set_size(ctx->bar, PAGE_W - 120, 6);
    lv_obj_align(ctx->bar, LV_ALIGN_BOTTOM_LEFT, 20, -20);
    lv_bar_set_range(ctx->bar, 0, 1000);
    lv_bar_set_value(ctx->bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(ctx->bar, lv_color_hex(0x1d2b3a), LV_PART_MAIN);
    lv_obj_set_style_bg_color(ctx->bar, ctx->style.color_highlight, LV_PART_INDICATOR);
    lv_obj_set_style_radius(ctx->bar, 3, LV_PART_MAIN);
    lv_obj_set_style_radius(ctx->bar, 3, LV_PART_INDICATOR);

    ctx->time_label = lv_label_create(ctx->screen);
    lv_label_set_text(ctx->time_label, "0:00 / 0:00");
    lv_obj_set_style_text_font(ctx->time_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(ctx->time_label, lv_color_hex(0x90a4ae), 0);
    lv_obj_align(ctx->time_label, LV_ALIGN_BOTTOM_RIGHT, -20, -14);

    lv_obj_add_event_cb(ctx->screen, demo_delete_cb, LV_EVENT_DELETE, ctx);
}

static void tick_cb(lv_timer_t *timer)
{
    demo_ctx_t *ctx = (demo_ctx_t *)timer->user_data;
    if(ctx == NULL || ctx->info == NULL || ctx->count <= 0) {
        return;
    }

    uint32_t total = ctx->duration_ms;
    uint32_t pos;

    if(g_external_position_valid) {
        pos = g_external_position_ms;
    }
    else {
        uint32_t elapsed = (uint32_t)((esp_timer_get_time() - ctx->start_us) / 1000);
        pos = elapsed;
        if(total > 0 && ctx->loop) {
            uint32_t cycle = total + 2000u;
            pos = elapsed % cycle;
        }
    }
    if(total > 0 && pos > total) {
        pos = total;
    }

    int idx = lyrics_line_at(&ctx->info->lyrics, pos);
    if(idx < 0) {
        idx = 0;
    }
    if(idx >= ctx->count) {
        idx = ctx->count - 1;
    }

    if(idx != ctx->cur_line) {
        if(ctx->cur_line >= 0 && ctx->cur_line < ctx->count) {
            if(ctx->hl_main[ctx->cur_line] != NULL) {
                lv_obj_set_width(ctx->hl_main[ctx->cur_line], 0);
            }
            if(ctx->hl_trans[ctx->cur_line] != NULL) {
                lv_obj_set_width(ctx->hl_trans[ctx->cur_line], 0);
            }
        }
        ctx->cur_line = idx;
        ctx->content_y_target = clamp_scroll((lv_coord_t)(VIEW_H / 2 - ctx->center_y[idx]),
                                             ctx->content_h);
        if(ctx->focus != NULL) {
            lv_obj_set_height(ctx->focus, ctx->line_h[idx] + 24);
            lv_obj_align(ctx->focus, LV_ALIGN_CENTER, 0, 0);
        }
    }

    lv_coord_t dy = ctx->content_y_target - ctx->content_y;
    if(dy != 0) {
        lv_coord_t step = dy / 3;
        if(step == 0) {
            step = (dy > 0) ? MIN_SCROLL_STEP : -MIN_SCROLL_STEP;
        }
        ctx->content_y += step;
        if(dy <= 1 && dy >= -1) {
            ctx->content_y = ctx->content_y_target;
        }
        lv_obj_set_y(ctx->content, ctx->content_y);
    }

    for(int i = 0; i < ctx->count; i++) {
        uint8_t target = (i == idx) ? 255 : 0;
        if(ctx->factor[i] == target) {
            continue;
        }
        if(ctx->base_main[i] == NULL && ctx->base_trans[i] == NULL) {
            continue;
        }
        int f = ctx->factor[i];
        if(f < target) {
            f += 24;
            if(f > 255) f = 255;
        }
        else {
            f -= 24;
            if(f < 0) f = 0;
        }
        ctx->factor[i] = (uint8_t)f;
        lv_color_t color = lv_color_mix(ctx->style.color_normal, ctx->style.color_dim, (uint8_t)f);
        if(ctx->base_main[i] != NULL) {
            lv_obj_set_style_img_recolor(ctx->base_main[i], color, 0);
        }
        if(ctx->base_trans[i] != NULL) {
            lv_obj_set_style_img_recolor(ctx->base_trans[i], color, 0);
        }
    }

    uint32_t progress = lyrics_line_progress(&ctx->info->lyrics, idx, pos);
    if(ctx->hl_main[idx] != NULL) {
        lv_coord_t x = lyrics_renderer_line_offset_x(ctx->renderer, idx, false, progress);
        if(lv_obj_get_width(ctx->hl_main[idx]) != x) {
            lv_obj_set_width(ctx->hl_main[idx], x);
        }
    }
    if(ctx->hl_trans[idx] != NULL) {
        lv_coord_t x = lyrics_renderer_line_offset_x(ctx->renderer, idx, true, progress);
        if(lv_obj_get_width(ctx->hl_trans[idx]) != x) {
            lv_obj_set_width(ctx->hl_trans[idx], x);
        }
    }

    uint32_t permille = 0;
    if(total > 0) {
        permille = (uint32_t)(((uint64_t)pos * 1000u) / total);
        if(permille > 1000) {
            permille = 1000;
        }
    }
    lv_bar_set_value(ctx->bar, (int32_t)permille, LV_ANIM_OFF);

    uint32_t cur_s = pos / 1000u;
    uint32_t tot_s = total / 1000u;
    lv_label_set_text_fmt(ctx->time_label, "%u:%02u / %u:%02u",
                          (unsigned)(cur_s / 60u), (unsigned)(cur_s % 60u),
                          (unsigned)(tot_s / 60u), (unsigned)(tot_s % 60u));
}

static void demo_start_common(const char *mp3_path, const void *ttf_data, size_t ttf_size,
                              lv_obj_t *back_screen)
{
    if(ttf_data == NULL || ttf_size == 0) {
        show_error_screen(back_screen, "Lyrics unavailable\nfont not loaded");
        return;
    }

    g_external_position_valid = false;
    g_external_position_ms = 0;

    lyrics_style_t style;
    lyrics_style_init(&style);

    lyrics_renderer_t *renderer = lyrics_renderer_create_from_ttf(ttf_data, ttf_size, &style);
    if(renderer == NULL) {
        show_error_screen(back_screen, "Lyrics unavailable\nfont create failed");
        return;
    }

    music_info_t *info = (music_info_t *)calloc(1, sizeof(*info));
    if(info == NULL) {
        lyrics_renderer_destroy(renderer);
        show_error_screen(back_screen, "Lyrics unavailable\nout of memory");
        return;
    }
    music_info_init(info);

    esp_err_t err = ESP_FAIL;

    if(mp3_path != NULL) {
        if(bsp_sd_is_mounted() && bsp_sd_lock(500)) {
            err = music_info_load_file(MUSIC_MP3, mp3_path, info);
            bsp_sd_unlock();
        }
    }
    else {
        if(bsp_sd_is_mounted() && bsp_sd_lock(500)) {
            err = music_info_load_file(MUSIC_MP3, DEMO_MP3_PATH, info);
            if(err != ESP_OK || !info->has_lyrics) {
                music_info_reset(info);
                err = lyrics_doc_load_file(&info->lyrics, DEMO_LRC_PATH);
                if(err == ESP_OK && info->lyrics.count > 0) {
                    info->has_lyrics = true;
                }
            }
            bsp_sd_unlock();
        }
        if(err != ESP_OK || !info->has_lyrics) {
            music_info_reset(info);
            err = lyrics_doc_parse(&info->lyrics, DEMO_LRC);
            if(err == ESP_OK && info->lyrics.count > 0) {
                info->has_lyrics = true;
            }
            if(info->title == NULL) {
                info->title = strdup("P4 Lyrics Engine");
            }
        }
    }

    if(err != ESP_OK || !info->has_lyrics || info->lyrics.count == 0) {
        ESP_LOGW(TAG, "no lyric lines: %s", esp_err_to_name(err));
        music_info_free(info);
        free(info);
        lyrics_renderer_destroy(renderer);
        show_error_screen(back_screen, "Lyrics unavailable\nno lyric data");
        return;
    }

    err = lyrics_renderer_prepare(renderer, &info->lyrics);
    if(err != ESP_OK) {
        music_info_free(info);
        free(info);
        lyrics_renderer_destroy(renderer);
        show_error_screen(back_screen, "Lyrics unavailable\nrender failed");
        return;
    }

    lv_font_t *ui_font = lv_tiny_ttf_create_data_ex(ttf_data, ttf_size, 16, 32 * 1024);
    bool owns_ui_font = true;
    if(ui_font == NULL) {
        ui_font = (lv_font_t *)&lv_font_montserrat_16;
        owns_ui_font = false;
    }

    demo_ctx_t *ctx = (demo_ctx_t *)calloc(1, sizeof(*ctx));
    if(ctx == NULL) {
        if(owns_ui_font) {
            lv_tiny_ttf_destroy(ui_font);
        }
        music_info_free(info);
        free(info);
        lyrics_renderer_destroy(renderer);
        show_error_screen(back_screen, "Lyrics unavailable\nout of memory");
        return;
    }

    ctx->back_screen = back_screen;
    ctx->ui_font = ui_font;
    ctx->owns_ui_font = owns_ui_font;
    ctx->info = info;
    ctx->renderer = renderer;
    ctx->style = style;
    ctx->count = (int)info->lyrics.count;
    ctx->cur_line = -1;
    ctx->duration_ms = (info->duration_ms > 0) ? info->duration_ms : 0;
    ctx->loop = true;
    ctx->start_us = esp_timer_get_time();

    ctx->line_obj = (lv_obj_t **)calloc((size_t)ctx->count, sizeof(lv_obj_t *));
    ctx->base_main = (lv_obj_t **)calloc((size_t)ctx->count, sizeof(lv_obj_t *));
    ctx->base_trans = (lv_obj_t **)calloc((size_t)ctx->count, sizeof(lv_obj_t *));
    ctx->hl_main = (lv_obj_t **)calloc((size_t)ctx->count, sizeof(lv_obj_t *));
    ctx->hl_trans = (lv_obj_t **)calloc((size_t)ctx->count, sizeof(lv_obj_t *));
    ctx->center_y = (lv_coord_t *)calloc((size_t)ctx->count, sizeof(lv_coord_t));
    ctx->line_h = (lv_coord_t *)calloc((size_t)ctx->count, sizeof(lv_coord_t));
    ctx->factor = (uint8_t *)calloc((size_t)ctx->count, sizeof(uint8_t));

    if(ctx->line_obj == NULL || ctx->base_main == NULL || ctx->base_trans == NULL ||
       ctx->hl_main == NULL || ctx->hl_trans == NULL ||
       ctx->center_y == NULL || ctx->line_h == NULL || ctx->factor == NULL) {
        if(owns_ui_font) {
            lv_tiny_ttf_destroy(ui_font);
        }
        music_info_free(info);
        free(info);
        lyrics_renderer_destroy(renderer);
        free(ctx->line_obj);
        free(ctx->base_main);
        free(ctx->base_trans);
        free(ctx->hl_main);
        free(ctx->hl_trans);
        free(ctx->center_y);
        free(ctx->line_h);
        free(ctx->factor);
        free(ctx);
        show_error_screen(back_screen, "Lyrics unavailable\nout of memory");
        return;
    }

    lv_coord_t cursor = VIEW_H / 2;
    for(int i = 0; i < ctx->count; i++) {
        lv_coord_t h = line_total_height(renderer, i);
        ctx->line_h[i] = h;
        ctx->center_y[i] = cursor;

        lv_coord_t next_h = (i + 1 < ctx->count) ? line_total_height(renderer, i + 1) : h;
        cursor += h / 2 + style.line_space + next_h / 2;
    }
    ctx->content_h = ctx->center_y[ctx->count - 1] + ctx->line_h[ctx->count - 1] / 2 + VIEW_H / 2;
    ctx->content_y = 0;
    ctx->content_y_target = clamp_scroll((lv_coord_t)(VIEW_H / 2 - ctx->center_y[0]), ctx->content_h);

    build_page(ctx);
    lv_scr_load_anim(ctx->screen, LV_SCR_LOAD_ANIM_MOVE_LEFT, 300, 0, false);

    ctx->timer = lv_timer_create(tick_cb, 33, ctx);
    if(ctx->timer == NULL) {
        ESP_LOGW(TAG, "create timer failed");
    }
}

void lyrics_demo_start(const void *ttf_data, size_t ttf_size, lv_obj_t *back_screen)
{
    demo_start_common(NULL, ttf_data, ttf_size, back_screen);
}

void lyrics_demo_start_mp3(const char *mp3_path, const void *ttf_data, size_t ttf_size,
                           lv_obj_t *back_screen)
{
    demo_start_common(mp3_path, ttf_data, ttf_size, back_screen);
}

void lyrics_demo_set_position(uint32_t position_ms)
{
    g_external_position_ms = position_ms;
    g_external_position_valid = true;
}
