#pragma once

#include "../loader/music_loader.h"
#include "../player/music_player.h"
#include "../theme/music_theme.h"

typedef enum{
    MUSIC_CTRL_IDLE=0,
    MUSIC_CTRL_LOADING,
    MUSIC_CTRL_LYRICS,
    MUSIC_CTRL_INFO,
    MUSIC_CTRL_ERROR
} music_ctrl_mode_t;

typedef struct{
    music_ctrl_mode_t mode;
    music_player_state_t playback;
    bool has_player;
    bool seeking;
    bool seek_ready;
    uint32_t position_ms;
    uint32_t duration_ms;
    const music_info_t *info;
    esp_err_t last_error;
    size_t track_index;
    size_t track_count;
    uint32_t generation;
    const music_theme_t *theme;
} music_ctrl_view_t;

typedef struct music_ctrl music_ctrl_t;

esp_err_t music_ctrl_create(music_ctrl_t **out);
void music_ctrl_close(music_ctrl_t *ctrl);
void music_ctrl_destroy(music_ctrl_t *ctrl);

esp_err_t music_ctrl_set_playlist(music_ctrl_t *ctrl,const char *const *paths,size_t count);
esp_err_t music_ctrl_open_index(music_ctrl_t *ctrl,size_t index);

void music_ctrl_toggle_play(music_ctrl_t *ctrl);
void music_ctrl_seek(music_ctrl_t *ctrl,uint32_t position_ms);
void music_ctrl_next(music_ctrl_t *ctrl);
void music_ctrl_prev(music_ctrl_t *ctrl);
void music_ctrl_set_seeking(music_ctrl_t *ctrl,bool seeking);
void music_ctrl_set_external_position(music_ctrl_t *ctrl,uint32_t position_ms);

void music_ctrl_update(music_ctrl_t *ctrl,uint32_t now_ms);
void music_ctrl_snapshot(const music_ctrl_t *ctrl,music_ctrl_view_t *out);

bool music_ctrl_is_open(const music_ctrl_t *ctrl);
bool music_ctrl_is_loading(const music_ctrl_t *ctrl);

void music_ctrl_set_ui_attached(music_ctrl_t *ctrl,bool attached);
void music_ctrl_ui_ready(music_ctrl_t *ctrl);
void music_ctrl_set_lyrics_ready(music_ctrl_t *ctrl,bool ready);