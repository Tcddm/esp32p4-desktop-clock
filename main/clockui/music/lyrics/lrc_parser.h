#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "lyrics_engine.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LRC_MAX_BYTES (2u*1024u*1024u)
#define LRC_UNSYNCED_LINE_MS 5000

//解析歌词文本，支持普通LRC、增强型(A2)行内标记、AWLRC([awlrc:...])
esp_err_t lrc_parse(lyrics_doc_t *doc,const char *utf8_text);
//先按LRC解析，失败再按无时间歌词逐行处理
esp_err_t lrc_parse_auto(lyrics_doc_t *doc,const char *utf8_text,uint32_t line_ms);
//无时间轴歌词，按固定行时长处理
esp_err_t lrc_parse_plain(lyrics_doc_t *doc,const char *text,uint32_t line_ms);
//从.lrc文件加载（UTF-8）
esp_err_t lrc_load_file(lyrics_doc_t *doc,const char *path);
//由媒体路径生成同名.lrc路径
void lrc_sidecar_path(char *out,size_t cap,const char *media_path);
//加载媒体同目录同名外挂.lrc
esp_err_t lrc_load_sidecar(lyrics_doc_t *doc,const char *media_path);

#ifdef __cplusplus
}
#endif
