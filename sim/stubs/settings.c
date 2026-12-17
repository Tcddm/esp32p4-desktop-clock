#include "clockui/settings/settings.h"

#include <string.h>

#define SIM_SETTINGS_LISTENER_MAX 16

typedef struct{
    settings_type_t type;
    uint16_t def;
    uint16_t min;
    uint16_t max;
    const char *unit;
} sim_settings_def_t;

typedef struct{
    settings_change_cb_t cb;
    void *user_data;
} sim_settings_listener_t;

static const sim_settings_def_t g_defs[SET_KEY_COUNT]={
    [SET_KEY_BRIGHTNESS]={SET_TYPE_U8,100,5,100,"%"},
    [SET_KEY_VOLUME]={SET_TYPE_U8,40,0,100,"%"},
    [SET_KEY_MUTE]={SET_TYPE_BOOL,0,0,1,NULL},
    [SET_KEY_WIFI_AUTO]={SET_TYPE_BOOL,1,0,1,NULL},
};

static uint16_t g_values[SET_KEY_COUNT]={100,40,0,1};
static sim_settings_listener_t g_listeners[SIM_SETTINGS_LISTENER_MAX];
static size_t g_listener_count;

esp_err_t settings_init(void){
    return ESP_OK;
}

void settings_apply_all(void){
}

uint16_t settings_get(settings_key_t key){
    if((int)key<0 || (int)key>=SET_KEY_COUNT){
        return 0;
    }
    return g_values[key];
}

esp_err_t settings_set(settings_key_t key,uint16_t value,bool save){
    (void)save;
    if((int)key<0 || (int)key>=SET_KEY_COUNT){
        return ESP_ERR_INVALID_ARG;
    }

    if(value<g_defs[key].min){
        value=g_defs[key].min;
    }
    if(value>g_defs[key].max){
        value=g_defs[key].max;
    }

    bool changed=(g_values[key]!=value);
    g_values[key]=value;

    if(changed){
        for(size_t i=0;i<g_listener_count;i++){
            if(g_listeners[i].cb!=NULL){
                g_listeners[i].cb(key,value,g_listeners[i].user_data);
            }
        }
    }
    return ESP_OK;
}

bool settings_get_meta(settings_key_t key,settings_meta_t *out){
    if(out==NULL || (int)key<0 || (int)key>=SET_KEY_COUNT){
        return false;
    }

    out->type=g_defs[key].type;
    out->def=g_defs[key].def;
    out->min=g_defs[key].min;
    out->max=g_defs[key].max;
    out->unit=g_defs[key].unit;
    return true;
}

uint8_t settings_get_brightness(void){
    return (uint8_t)settings_get(SET_KEY_BRIGHTNESS);
}

esp_err_t settings_set_brightness(uint8_t percent,bool save){
    return settings_set(SET_KEY_BRIGHTNESS,percent,save);
}

uint8_t settings_get_volume(void){
    return (uint8_t)settings_get(SET_KEY_VOLUME);
}

esp_err_t settings_set_volume(uint8_t percent,bool save){
    return settings_set(SET_KEY_VOLUME,percent,save);
}

bool settings_get_mute(void){
    return settings_get(SET_KEY_MUTE)!=0;
}

esp_err_t settings_set_mute(bool mute,bool save){
    return settings_set(SET_KEY_MUTE,mute ? 1 : 0,save);
}

bool settings_get_wifi_auto(void){
    return settings_get(SET_KEY_WIFI_AUTO)!=0;
}

esp_err_t settings_set_wifi_auto(bool auto_connect,bool save){
    return settings_set(SET_KEY_WIFI_AUTO,auto_connect ? 1 : 0,save);
}

esp_err_t settings_save(void){
    return ESP_OK;
}

esp_err_t settings_flush(uint32_t timeout_ms){
    (void)timeout_ms;
    return ESP_OK;
}

esp_err_t settings_add_listener(settings_change_cb_t cb,void *user_data){
    if(cb==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    for(size_t i=0;i<g_listener_count;i++){
        if(g_listeners[i].cb==cb && g_listeners[i].user_data==user_data){
            return ESP_OK;
        }
    }
    if(g_listener_count>=SIM_SETTINGS_LISTENER_MAX){
        return ESP_ERR_NO_MEM;
    }

    g_listeners[g_listener_count].cb=cb;
    g_listeners[g_listener_count].user_data=user_data;
    g_listener_count++;
    return ESP_OK;
}

void settings_remove_listener(settings_change_cb_t cb,void *user_data){
    if(cb==NULL){
        return;
    }

    for(size_t i=0;i<g_listener_count;i++){
        if(g_listeners[i].cb==cb && g_listeners[i].user_data==user_data){
            if(i+1<g_listener_count){
                memmove(&g_listeners[i],&g_listeners[i+1],
                        (g_listener_count-1-i)*sizeof(g_listeners[0]));
            }
            g_listener_count--;
            return;
        }
    }
}
