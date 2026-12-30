#pragma once
#include "esp_err.h"
#include "sdmmc_cmd.h"
#include <stdbool.h>
#include <stdint.h>

#define BSP_SD_MOUNT_POINT "/sdcard"

#define BSP_SD_CLOCKUI_DIR BSP_SD_MOUNT_POINT "/clockui"
#define BSP_SD_FONT_DIR BSP_SD_CLOCKUI_DIR "/fonts"
#define BSP_SD_WEATHER_DIR BSP_SD_CLOCKUI_DIR "/weather"
#define BSP_SD_FONT_PATH BSP_SD_FONT_DIR "/ui.ttf"
#define BSP_SD_WEATHER_CACHE_PATH BSP_SD_WEATHER_DIR "/weather.json"
#define BSP_SD_WEATHER_CACHE_TMP_PATH BSP_SD_WEATHER_DIR "/weather.tmp"
#define BSP_SD_UPDATE_DIR BSP_SD_CLOCKUI_DIR "/update"
#define BSP_SD_UPDATE_MANIFEST_PATH BSP_SD_UPDATE_DIR "/manifest.json"
#define BSP_SD_UPDATE_FIRMWARE_PATH BSP_SD_UPDATE_DIR "/p4test.bin"

esp_err_t bsp_sd_init(void);
esp_err_t bsp_sd_mount(void);
esp_err_t bsp_sd_unmount(void);
bool bsp_sd_is_mounted(void);
sdmmc_card_t *bsp_sd_get_card(void);
bool bsp_sd_lock(uint32_t timeout_ms);
void bsp_sd_unlock(void);
