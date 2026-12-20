#include "weather/weather_service.h"

#include <stdio.h>
#include <string.h>

#include "lvgl.h"

esp_err_t weather_service_init(void){
    return ESP_OK;
}

bool weather_service_get(weather_data_t *out){
    if(out==NULL){
        return false;
    }

    memset(out,0,sizeof(*out));
    out->valid=true;
    snprintf(out->condition,sizeof(out->condition),"多云");
    out->condition_code=101;
    snprintf(out->city,sizeof(out->city),"佛山");
    out->temperature_c=24.0f;
    out->temp_max_c=26.0f;
    out->temp_min_c=18.0f;
    out->wind_scale=2;
    snprintf(out->updated,sizeof(out->updated),"10:00");
    out->last_err=ESP_OK;
    return true;
}

void weather_service_request_refresh(void){
}

void weather_service_clear(void){
}
