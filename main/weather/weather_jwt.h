#pragma once

#include <stddef.h>

#include "esp_err.h"

#define WEATHER_JWT_TOKEN_MAX 512

esp_err_t weather_jwt_init(void);
esp_err_t weather_jwt_get(char *out,size_t out_size);
void weather_jwt_reset(void);
