#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t start_ms;
    uint32_t end_ms;
    uint32_t order;
    char *text;
    char *translation;
} lyrics_line_t;

typedef struct {
    lyrics_line_t *lines;
    size_t count;
} lyrics_doc_t;

void lyrics_doc_init(lyrics_doc_t *doc);
esp_err_t lyrics_doc_parse(lyrics_doc_t *doc, const char *lrc_utf8);
esp_err_t lyrics_doc_from_plain_text(lyrics_doc_t *doc, const char *text, uint32_t line_ms);
esp_err_t lyrics_doc_load_file(lyrics_doc_t *doc, const char *path);
void lyrics_doc_free(lyrics_doc_t *doc);

int lyrics_line_at(const lyrics_doc_t *doc, uint32_t t_ms);
uint32_t lyrics_line_progress(const lyrics_doc_t *doc, int index, uint32_t t_ms);

#ifdef __cplusplus
}
#endif
