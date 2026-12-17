#include "clockui/music/music_app.h"
#include "clockui/music/music_page.h"

music_ctrl_t *music_app_ctrl(void){
    return NULL;
}

esp_err_t music_app_init(void){
    return ESP_OK;
}

size_t music_app_group(void){
    return 0;
}

esp_err_t music_app_play_group(size_t group){
    (void)group;
    return ESP_OK;
}

void music_page_show(music_ctrl_t *ctrl,const void *ttf_data,size_t ttf_size,
                     lv_obj_t *back_screen){
    (void)ctrl;
    (void)ttf_data;
    (void)ttf_size;
    (void)back_screen;
}
