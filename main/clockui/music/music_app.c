#include "music_app.h"

#include "lvgl.h"
#include "esp_timer.h"
#include "esp_log.h"

#include "library/music_library.h"

static const char *TAG="MUSIC_APP";

#define MUSIC_APP_TICK_MS 40

static music_ctrl_t *g_ctrl;
static lv_timer_t *g_tick;
static size_t g_group;

static void music_app_tick_cb(lv_timer_t *timer){
    (void)timer;
    if(g_ctrl!=NULL){
        music_ctrl_update(g_ctrl,(uint32_t)(esp_timer_get_time()/1000));
    }
}

esp_err_t music_app_init(void){
    if(g_ctrl!=NULL){
        return ESP_OK;
    }

    esp_err_t err=music_ctrl_create(&g_ctrl);
    if(err!=ESP_OK){
        g_ctrl=NULL;
        return err;
    }

    err=music_library_init();
    if(err!=ESP_OK){
        ESP_LOGW(TAG,"library init: %s",esp_err_to_name(err));
    }

    g_group=0;
    g_tick=lv_timer_create(music_app_tick_cb,MUSIC_APP_TICK_MS,NULL);
    if(g_tick==NULL){
        return ESP_ERR_NO_MEM;
    }

    return ESP_OK;
}

music_ctrl_t *music_app_ctrl(void){
    return g_ctrl;
}

size_t music_app_group(void){
    return g_group;
}

esp_err_t music_app_play_group(size_t group){
    if(g_ctrl==NULL){
        return ESP_ERR_INVALID_STATE;
    }
    if(music_ctrl_is_loading(g_ctrl)){
        return ESP_ERR_INVALID_STATE;
    }
    if(music_library_group_count()==0){
        music_library_init();
    }
    if(group>=music_library_group_count()){
        return ESP_ERR_INVALID_ARG;
    }

    music_list_t list;
    esp_err_t err=music_library_scan(group,&list);
    if(err!=ESP_OK){
        return err;
    }
    if(list.count==0){
        music_library_free(&list);
        return ESP_ERR_NOT_FOUND;
    }

    err=music_ctrl_set_playlist(g_ctrl,(const char *const *)list.paths,list.count);
    music_library_free(&list);
    if(err!=ESP_OK){
        return err;
    }

    g_group=group;
    return music_ctrl_open_index(g_ctrl,0);
}
