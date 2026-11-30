#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "../controller/music_ctrl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum{
    MUSIC_PLAYER_IDLE=0,
    MUSIC_PLAYER_PRELOADING,
    MUSIC_PLAYER_PLAYING,
    MUSIC_PLAYER_PAUSED,
    MUSIC_PLAYER_STOPPED,
    MUSIC_PLAYER_ERROR
} music_player_state_t;

esp_err_t music_player_init(void);
esp_err_t music_player_set_playlist(const char *const *paths,size_t count);

esp_err_t music_player_play(const char *path);
esp_err_t music_player_toggle_pause(void);
esp_err_t music_player_seek(uint32_t ms);
esp_err_t music_player_stop(void);
esp_err_t music_player_next(void);
esp_err_t music_player_prev(void);

void music_player_set_volume(uint8_t volume);
uint8_t music_player_get_volume(void);

music_player_state_t music_player_state(void);
uint32_t music_player_position_ms(void);
uint32_t music_player_duration_ms(void);
uint8_t music_player_preload_percent(void);
const music_info_t *music_player_info(void);

#ifdef __cplusplus
}
#endif
