idf_component_register(SRCS "main.c"
                    "lcd/bsp_lcd.c"
                    "lcd/bsp_touch.c"
                    "sd/bsp_sd.c"
                    "audio/bsp_audio.c"
                    "lvgl/bsp_lvgl.c"
                    INCLUDE_DIRS "."
                    REQUIRES dht30
                    fatfs
                    esp_driver_sdmmc
                    esp_driver_i2s
                    esp_driver_ledc
                    esp_hw_support
)
