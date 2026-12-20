#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct{
    bool valid;
    float temperature_c;
    float humidity_rh;
    uint8_t status;
    esp_err_t last_err;
} ambient_sensor_data_t;

esp_err_t ambient_sensor_init(void);
bool ambient_sensor_get(ambient_sensor_data_t *out);
