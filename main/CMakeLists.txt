idf_component_register(SRCS "main.c"
                    "lcd/bsp_lcd.c"
                    "lcd/bsp_touch.c"
                    "sd/bsp_sd.c"
                    "audio/bsp_audio.c"
                    "lvgl/bsp_lvgl.c"
                    "clockui/ui_main.c"
                    "clockui/boot/ui_boot.c"
                    "clockui/home/ui_home.c"
                    "clockui/notify_bar/ui_notify_bar.c"
                    "clockui/music/lyrics/lyrics_engine.c"
                    "clockui/music/parser/mpeg_frame.c"
                    "clockui/music/parser/id3_parser.c"
                    "clockui/music/loader/music_loader.c"
                    "clockui/music/library/music_library.c"
                    "clockui/music/player/music_cache.c"
                    "clockui/music/player/audio_decoder.c"
                    "clockui/music/player/music_player.c"
                    "clockui/music/port/music_port.c"
                    "clockui/music/cover/cover_decode.c"
                    "clockui/music/lyrics/lyrics_render.c"
                    "clockui/music/lyrics/lyrics_widget.c"
                    "clockui/music/controller/music_ctrl.c"
                    "clockui/music/widgets/music_controls_panel.c"
                    "clockui/music/widgets/music_icons.c"
                    "clockui/music/music_app.c"
                    "clockui/music/music_page.c"
                    "clockui/music/theme/music_theme.c"
                    INCLUDE_DIRS "."
                    REQUIRES dht30
                    fatfs
                    esp_driver_sdmmc
                    esp_driver_i2s
                    esp_driver_ledc
                    esp_driver_jpeg
                    esp_hw_support
)
