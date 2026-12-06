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

#define MUSIC_INFO_TAGS (1u<<0)
#define MUSIC_INFO_COVER (1u<<1)
#define MUSIC_INFO_LYRICS (1u<<2)
#define MUSIC_INFO_DURATION (1u<<3)
#define MUSIC_INFO_AUDIO_RANGE (1u<<4)
#define MUSIC_INFO_ALL (MUSIC_INFO_TAGS|MUSIC_INFO_COVER|MUSIC_INFO_LYRICS|MUSIC_INFO_DURATION|MUSIC_INFO_AUDIO_RANGE)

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

    uint32_t audio_offset;
    uint32_t audio_size;

    music_cover_t cover;
    lyrics_doc_t lyrics;
    bool has_lyrics;
} music_info_t;

typedef struct music_parser music_parser;

typedef struct{
    esp_err_t (*load_file)(music_parser *self,const char *path,uint32_t flags,
                           music_info_t *info);
    esp_err_t (*load_memory)(music_parser *self,const uint8_t *data,size_t size,
                             uint32_t flags,music_info_t *info);
    esp_err_t (*load_tag)(music_parser *self,const uint8_t *tag,size_t tag_size,
                          uint32_t flags,music_info_t *info);
} music_parser_vtable_t;

struct music_parser{
    const music_parser_vtable_t *vtable;
    music_type_t type;
};

void music_info_init(music_info_t *info);
void music_info_reset(music_info_t *info);
void music_info_free(music_info_t *info);
esp_err_t music_info_clone(music_info_t *dst,const music_info_t *src);

void music_parser_pool_init(void);
music_parser *music_parser_acquire(music_type_t type);
void music_parser_release(music_parser *parser);

esp_err_t music_info_load_file(music_type_t type,const char *path,music_info_t *info);
esp_err_t music_info_load_file_ex(music_type_t type,const char *path,uint32_t flags,
                                  music_info_t *info);
esp_err_t music_info_load_memory(music_type_t type,const uint8_t *data,size_t size,
                                 uint32_t flags,music_info_t *info);
esp_err_t music_info_load_sidecar_lyrics(music_info_t *info,const char *media_path);

#ifdef __cplusplus
}
#endif
