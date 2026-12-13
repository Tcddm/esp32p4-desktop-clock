#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef enum{
    SET_KEY_BRIGHTNESS=0,
    SET_KEY_VOLUME,
    SET_KEY_MUTE,
    SET_KEY_WIFI_AUTO,
    SET_KEY_COUNT
} settings_key_t;

typedef enum{
    SET_TYPE_U8=0,
    SET_TYPE_BOOL
} settings_type_t;

typedef struct{
    settings_type_t type;
    uint16_t def;
    uint16_t min;
    uint16_t max;
    const char *unit;
} settings_meta_t;

typedef void (*settings_change_cb_t)(settings_key_t key,uint16_t value,
                                     void *user_data);

esp_err_t settings_init(void);
void settings_apply_all(void);

uint16_t settings_get(settings_key_t key);
esp_err_t settings_set(settings_key_t key,uint16_t value,bool save);
bool settings_get_meta(settings_key_t key,settings_meta_t *out);

uint8_t settings_get_brightness(void);
esp_err_t settings_set_brightness(uint8_t percent,bool save);
uint8_t settings_get_volume(void);
esp_err_t settings_set_volume(uint8_t percent,bool save);
bool settings_get_mute(void);
esp_err_t settings_set_mute(bool mute,bool save);
bool settings_get_wifi_auto(void);
esp_err_t settings_set_wifi_auto(bool auto_connect,bool save);

esp_err_t settings_save(void);
esp_err_t settings_flush(uint32_t timeout_ms);

esp_err_t settings_add_listener(settings_change_cb_t cb,void *user_data);
void settings_remove_listener(settings_change_cb_t cb,void *user_data);
