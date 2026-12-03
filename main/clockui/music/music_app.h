#pragma once

#include <stddef.h>

#include "esp_err.h"

#include "controller/music_ctrl.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t music_app_init(void);

music_ctrl_t *music_app_ctrl(void);
size_t music_app_group(void);
esp_err_t music_app_play_group(size_t group);

#ifdef __cplusplus
}
#endif
