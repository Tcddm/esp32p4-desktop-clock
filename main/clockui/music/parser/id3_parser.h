#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "../controller/music_ctrl.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const music_parser_vtable_t mp3_parser_vtable;

esp_err_t id3_parser_lrc_parse(lyrics_doc_t *doc,const char *lrc_utf8);
esp_err_t id3_parser_plain_parse(lyrics_doc_t *doc,const char *text,uint32_t line_ms);
esp_err_t id3_parser_lrc_load_file(lyrics_doc_t *doc,const char *path);

#ifdef __cplusplus
}
#endif
