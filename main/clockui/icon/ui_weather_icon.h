#pragma once

#include "lvgl.h"

typedef enum{
    UI_WEATHER_ICON_CLEAR=0,
    UI_WEATHER_ICON_PARTLY_CLOUDY,
    UI_WEATHER_ICON_CLOUDY,
    UI_WEATHER_ICON_OVERCAST,
    UI_WEATHER_ICON_RAIN,
    UI_WEATHER_ICON_THUNDER,
    UI_WEATHER_ICON_SNOW,
    UI_WEATHER_ICON_SLEET,
    UI_WEATHER_ICON_FOG_HAZE,
    UI_WEATHER_ICON_WIND_SAND,
    UI_WEATHER_ICON_UNKNOWN,
    UI_WEATHER_ICON_HUMIDITY,
    UI_WEATHER_ICON_WIND,
    UI_WEATHER_ICON_COUNT
} ui_weather_icon_id_t;

const lv_img_dsc_t *ui_weather_icon_get(ui_weather_icon_id_t id);
ui_weather_icon_id_t ui_weather_icon_from_code(int code);
