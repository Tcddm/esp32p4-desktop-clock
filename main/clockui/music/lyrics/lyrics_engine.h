#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct{
    uint32_t start_ms;
    uint16_t char_index;
} lyrics_seg_t;

typedef struct{
    uint32_t start_ms;
    uint32_t end_ms;
    uint32_t order;
    char *text;
    char *translation;
    lyrics_seg_t *segs;
    uint16_t seg_count;
    uint16_t char_count;
} lyrics_line_t;

typedef struct{
    lyrics_line_t *lines;
    size_t count;
} lyrics_doc_t;

void lyrics_doc_init(lyrics_doc_t *doc);
void lyrics_doc_free(lyrics_doc_t *doc);

esp_err_t lyrics_doc_append(lyrics_doc_t *doc,uint32_t start_ms,uint32_t end_ms,
                            const char *text,const char *translation);
void lyrics_doc_sort(lyrics_doc_t *doc);
void lyrics_doc_finalize(lyrics_doc_t *doc);

int lyrics_line_at(const lyrics_doc_t *doc,uint32_t t_ms);
uint32_t lyrics_line_progress(const lyrics_doc_t *doc,int index,uint32_t t_ms);
uint32_t lyrics_line_progress_ex(const lyrics_doc_t *doc,int index,uint32_t t_ms);

#ifdef __cplusplus
}
#endif
