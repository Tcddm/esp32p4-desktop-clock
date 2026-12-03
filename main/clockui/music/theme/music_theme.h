#pragma once

#include "../cover/cover_decode.h"

typedef struct{
    uint32_t accent; //主强调色
    uint32_t highlight; //高亮色
    uint32_t dim; //弱化色
    uint32_t normal; //常规色
    uint32_t bg; //背景色
} music_theme_t;

void music_theme_default(music_theme_t *out);
esp_err_t music_theme_from_cover(const uint8_t *data,size_t size,music_theme_t *out);

