#pragma once
#include "esp_err.h"

esp_err_t bsp_audio_init(void);
void bsp_audio_unmute(void);
void bsp_audio_mute(void);
void bsp_audio_test_sound(void);