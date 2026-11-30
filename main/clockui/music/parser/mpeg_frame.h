#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct{
    bool mpeg1;
    uint32_t bitrate_bps;
    uint32_t sample_rate;
    uint8_t channels;
    uint8_t channel_mode;
    uint32_t samples_per_frame;
    uint32_t frame_len;
} mpeg_header_t;

typedef struct{
    uint32_t offset;
    uint32_t size;
    uint32_t sample_index;
} mp3_frame_t;

typedef struct{
    mp3_frame_t *frames;
    size_t count;
    size_t cap;
    uint32_t sample_rate;
    uint8_t channels;
    uint32_t total_samples;
    uint32_t audio_offset;
    uint32_t audio_size;
} mp3_index_t;

bool mpeg_parse_header(const uint8_t *b,mpeg_header_t *out);

void mp3_index_init(mp3_index_t *index);
void mp3_index_free(mp3_index_t *index);
esp_err_t mp3_index_build(mp3_index_t *index,const uint8_t *data,size_t size,
                          uint32_t audio_offset,uint32_t audio_size);
int mp3_index_find(const mp3_index_t *index,uint32_t sample_index);
uint32_t mp3_index_sample_to_ms(const mp3_index_t *index,uint32_t sample_index);
uint32_t mp3_index_ms_to_sample(const mp3_index_t *index,uint32_t ms);

#ifdef __cplusplus
}
#endif
