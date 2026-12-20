#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#define WEATHER_CITY_ID_DEFAULT "101280800"
#define WEATHER_HOST_MAX 64
#define WEATHER_KID_MAX 32
#define WEATHER_ISS_MAX 20
#define WEATHER_SUB_MAX 20
#define WEATHER_CITY_MAX 16
#define WEATHER_CITY_NAME_MAX 32
#define WEATHER_COORD_MAX 16
#define WEATHER_SEED_LEN 32

typedef struct{
    char host[WEATHER_HOST_MAX];
    char kid[WEATHER_KID_MAX];
    char iss[WEATHER_ISS_MAX];
    char sub[WEATHER_SUB_MAX];
    char city[WEATHER_CITY_MAX];
    char city_name[WEATHER_CITY_NAME_MAX];
    char lat[WEATHER_COORD_MAX];
    char lon[WEATHER_COORD_MAX];
    uint8_t seed[WEATHER_SEED_LEN];
    bool has_seed;
} weather_config_t;

esp_err_t weather_config_init(void);
void weather_config_get(weather_config_t *out);
bool weather_config_ready(void);
bool weather_config_has_coords(const weather_config_t *cfg);

esp_err_t weather_config_set_host(const char *host);
esp_err_t weather_config_set_kid(const char *kid);
esp_err_t weather_config_set_iss(const char *iss);
esp_err_t weather_config_set_sub(const char *sub);
esp_err_t weather_config_set_seed(const uint8_t seed[WEATHER_SEED_LEN]);
esp_err_t weather_config_set_city(const char *city);
esp_err_t weather_config_set_coords(const char *lat,const char *lon,
                                    const char *city_name);
esp_err_t weather_config_clear(void);
