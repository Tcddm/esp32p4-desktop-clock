#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct audio_decoder audio_decoder_t;

typedef struct{
    uint32_t sample_rate;
    uint8_t channels;
    uint8_t bits_per_sample;
    uint32_t bitrate;
} audio_decoder_info_t;

audio_decoder_t *audio_decoder_open_mp3(void);
void audio_decoder_close(audio_decoder_t *dec);
esp_err_t audio_decoder_reset(audio_decoder_t *dec);
esp_err_t audio_decoder_get_info(audio_decoder_t *dec,audio_decoder_info_t *info);
esp_err_t audio_decoder_decode(audio_decoder_t *dec,const uint8_t *frame,size_t frame_len,
                               const uint8_t **pcm,size_t *pcm_len);

#ifdef __cplusplus
}
#endif
