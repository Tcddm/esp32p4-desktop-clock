cmake_minimum_required(VERSION 3.16)

project(p4_sim C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(LVGL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../managed_components/lvgl__lvgl")
set(MAIN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../main")

list(APPEND CMAKE_PREFIX_PATH "${CMAKE_CURRENT_SOURCE_DIR}/lib")
find_package(SDL2 REQUIRED)

file(GLOB_RECURSE LVGL_SOURCES CONFIGURE_DEPENDS "${LVGL_DIR}/src/*.c")

add_executable(p4_sim
    main.c
    stubs/compat.c
    stubs/settings.c
    stubs/net_time.c
    stubs/net_wifi.c
    stubs/music_stubs.c
    stubs/ambient_sensor.c
    stubs/weather_service.c
    stubs/ota_service.c
    stubs/ota_config.c
    "${MAIN_DIR}/clockui/ui_heap.c"
    "${MAIN_DIR}/clockui/ambient/ui_ambient.c"
    "${MAIN_DIR}/clockui/boot/ui_boot.c"
    "${MAIN_DIR}/clockui/font/ui_font.c"
    "${MAIN_DIR}/clockui/font/ui_fonts.c"
    "${MAIN_DIR}/clockui/theme/ui_theme.c"
    "${MAIN_DIR}/clockui/icon/ui_icons.c"
    "${MAIN_DIR}/clockui/icon/ui_weather_icon.c"
    "${MAIN_DIR}/clockui/widgets/ui_icon_button.c"
    "${MAIN_DIR}/clockui/home/ui_home.c"
    "${MAIN_DIR}/clockui/notify_bar/ui_notify_bar.c"
    "${MAIN_DIR}/clockui/settings/settings_page.c"
    "${MAIN_DIR}/clockui/settings/update/update_ui.c"
    "${MAIN_DIR}/clockui/settings/wifi/wifi_ui.c"
    "${MAIN_DIR}/clockui/settings/wifi/settings_wifi.c"
    "${MAIN_DIR}/notify/notify.c"
    ${LVGL_SOURCES}
)

target_include_directories(p4_sim PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/stubs"
    "${MAIN_DIR}"
    "${LVGL_DIR}"
    "${LVGL_DIR}/src"
)

target_compile_definitions(p4_sim PRIVATE
    LV_CONF_INCLUDE_SIMPLE
    LV_KCONFIG_IGNORE
    SDL_MAIN_HANDLED
)

target_compile_options(p4_sim PRIVATE
    -include "${CMAKE_CURRENT_SOURCE_DIR}/stubs/compat.h"
    -finput-charset=UTF-8
    -fexec-charset=UTF-8
    -Wno-unused-function
    -Wno-unused-variable
)

target_link_libraries(p4_sim PRIVATE SDL2::SDL2)

add_custom_command(TARGET p4_sim POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/lib/x86_64-w64-mingw32/bin/SDL2.dll"
        "$<TARGET_FILE_DIR:p4_sim>/SDL2.dll"
)
