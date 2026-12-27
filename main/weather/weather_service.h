#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#define WEATHER_CONDITION_MAX 32
#define WEATHER_CITY_TEXT_MAX 32

typedef struct{
    bool valid;
    char condition[WEATHER_CONDITION_MAX];
    int condition_code;
    char city[WEATHER_CITY_TEXT_MAX];
    float temperature_c;
    float temp_max_c;
    float temp_min_c;
    int wind_scale;
    char updated[24];
    int64_t fetched_at;
    esp_err_t last_err;
} weather_data_t;

esp_err_t weather_service_init(void);
bool weather_service_get(weather_data_t *out);
void weather_service_request_refresh(void);
void weather_service_clear(void);
