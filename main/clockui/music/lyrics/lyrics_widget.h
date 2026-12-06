#pragma once

#include "core/lv_obj.h"
#include "lyrics_engine.h"
#include "lyrics_render.h"

#ifdef __cplusplus
extern "C"{
#endif

typedef struct {
    lv_obj_t *line; //行容器
    lv_obj_t *base_main; //原词A8图片
    lv_obj_t *base_trans; //翻译A8图片，可为NULL
    lv_obj_t *hl_main; //原词高亮裁剪层
    lv_obj_t *hl_trans; //翻译高亮裁剪层，可为NULL
    lv_coord_t center_y; //该行在content中的中心y
    lv_coord_t height; //该行总高度（原词+gap+翻译）
    lv_coord_t main_w; //原词宽度
    lv_coord_t trans_w; //翻译宽度，无翻译为0
    lv_coord_t main_x; //原词静止x（居中或左端）
    lv_coord_t trans_x; //翻译静止x（居中或左端）
    lv_coord_t main_cur; //原词当前x
    lv_coord_t main_tgt; //原词目标x
    lv_coord_t trans_cur; //翻译当前x
    lv_coord_t trans_tgt; //翻译目标x
    lv_coord_t hl_main_cur; //原词高亮当前宽度
    lv_coord_t hl_trans_cur; //翻译高亮当前宽度
    lv_obj_t *hl_main_img; //原词高亮图片
    lv_obj_t *hl_trans_img; //翻译高亮图片
    bool main_src_set; //原词图片是否已设置
    bool trans_src_set; //翻译图片是否已设置
    uint8_t factor; //0~255，当前行=255，其他=0
} lyrics_widget_line_t;

typedef struct{
    lv_obj_t obj;

    const lyrics_doc_t *doc;
    const lyrics_renderer_t *renderer;

    lv_obj_t *content; //歌词滚动容器
    lv_obj_t *focus; //当前行聚焦背景

    lyrics_widget_line_t *lines; //按doc->count分配
    size_t count; //行数
    int cur_line; //-1表示未设置source

    lv_coord_t content_h; //content总高度
    lv_coord_t content_y; //当前滚动位置
    lv_coord_t content_y_target; //目标滚动位置

    lv_coord_t line_space; //缓存renderer的行距
    lv_coord_t translation_gap; //缓存翻译间距

    lv_color_t color_dim; //非当前行颜色
    lv_color_t color_normal; //当前行原词颜色
    lv_color_t color_highlight; //高亮色
} lyrics_widget_t;

extern const lv_obj_class_t lyrics_widget_class;

lv_obj_t *lyrics_widget_create(lv_obj_t * parent);
void lyrics_widget_set_source(lv_obj_t *obj,const lyrics_doc_t *doc,
                              const lyrics_renderer_t *renderer);
void lyrics_widget_clear_source(lv_obj_t *obj);

void lyrics_widget_set_colors(lv_obj_t *obj,lv_color_t dim,
                              lv_color_t normal,lv_color_t highlight);
     
bool lyrics_widget_is_ready(lv_obj_t *obj);

void lyrics_widget_set_position(lv_obj_t *obj,uint32_t position_ms);
void lyrics_widget_sync_sources(lv_obj_t *obj);


#ifdef __cplusplus
}
#endif