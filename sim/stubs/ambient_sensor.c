#include "sensors/ambient_sensor.h"

#include "lvgl.h"

esp_err_t ambient_sensor_init(void){
    return ESP_OK;
}

bool ambient_sensor_get(ambient_sensor_data_t *out){
    if(out==NULL){
        return false;
    }

    uint32_t step=(lv_tick_get()/1000u)%20u;
    if(step>10u){
        step=20u-step;
    }

    out->valid=true;
    out->temperature_c=23.5f+step*0.2f;
    out->humidity_rh=52.0f+step*0.8f;
    out->status=0;
    out->last_err=ESP_OK;
    return true;
}
