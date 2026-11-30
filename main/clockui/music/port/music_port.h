#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t music_port_audio_init(void);
void music_port_audio_set_volume(uint8_t volume);
uint8_t music_port_audio_get_volume(void);
esp_err_t music_port_audio_write_pcm(const void *data,size_t bytes);
esp_err_t music_port_audio_set_sample_rate(uint32_t rate);
void music_port_audio_unmute(void);
void music_port_audio_mute(void);

bool music_port_sd_ready(void);
bool music_port_sd_lock(uint32_t timeout_ms);
void music_port_sd_unlock(void);

#ifdef __cplusplus
}
#endif
