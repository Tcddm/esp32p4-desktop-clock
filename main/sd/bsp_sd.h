#pragma once
#include "esp_err.h"
#include "sdmmc_cmd.h"
#include <stdbool.h>

#define BSP_SD_MOUNT_POINT "/sdcard"

esp_err_t bsp_sd_init(void);
esp_err_t bsp_sd_mount(void);
esp_err_t bsp_sd_unmount(void);
bool bsp_sd_is_mounted(void);
sdmmc_card_t *bsp_sd_get_card(void);
