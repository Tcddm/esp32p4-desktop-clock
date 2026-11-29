#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "../lyrics/lyrics_engine.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum{
    MUSIC_MP3=0
} music_type_t;

typedef struct{
    uint8_t *data;
    size_t size;
    char *mime;
    uint8_t picture_type;
} music_cover_t;

typedef struct{
    char *title;
    char *artist;
    char *album;

    uint32_t duration_ms;
    uint32_t bitrate_bps;
    uint32_t sample_rate;
    uint8_t channels;

    music_cover_t cover;
    lyrics_doc_t lyrics;
    bool has_lyrics;
} music_info_t;

typedef struct music_parser music_parser;

typedef struct{
    esp_err_t (*load_file)(music_parser *self,const char *path,music_info_t *info);
    esp_err_t (*load_tag)(music_parser *self,const uint8_t *tag,size_t tag_size,
                          music_info_t *info);
} music_parser_vtable_t;

struct music_parser{
    const music_parser_vtable_t *vtable;
    music_type_t type;
};

void music_info_init(music_info_t *info);
void music_info_reset(music_info_t *info);
void music_info_free(music_info_t *info);

void music_parser_pool_init(void);
music_parser *music_parser_acquire(music_type_t type);
void music_parser_release(music_parser *parser);

esp_err_t music_info_load_file(music_type_t type,const char *path,music_info_t *info);

#ifdef __cplusplus
}
#endif
