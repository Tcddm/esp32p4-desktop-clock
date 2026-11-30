#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct{
    uint8_t *data;
    uint16_t width;
    uint16_t height;
    lv_img_dsc_t img;
} cover_image_t;

esp_err_t cover_decode_image(const uint8_t *data,size_t size,cover_image_t *out);
void cover_image_free(cover_image_t *img);

#ifdef __cplusplus
}
#endif
