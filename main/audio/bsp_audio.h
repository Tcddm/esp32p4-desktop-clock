#pragma once
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

void bsp_audio_ldo_init(void);
esp_err_t bsp_audio_init(void);
void bsp_audio_unmute(void);
void bsp_audio_mute(void);
bool bsp_audio_is_muted(void);

void bsp_audio_test_sound(void);

void bsp_audio_set_volume(uint8_t percent);
uint8_t bsp_audio_get_volume(void);
esp_err_t bsp_audio_write_pcm(const void *data, size_t bytes);
esp_err_t bsp_audio_set_sample_rate(uint32_t rate);
