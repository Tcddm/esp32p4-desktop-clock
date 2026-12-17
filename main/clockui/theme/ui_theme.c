#include "ui_theme.h"

#include <stddef.h>
#include <string.h>

#define UI_THEME_DEFAULT_ACCENT 0xD82868u
#define UI_THEME_LISTENER_MAX 16

typedef struct{
    ui_theme_listener_t cb;
    void *user_data;
} ui_theme_listener_item_t;

static uint32_t g_colors[UI_COLOR_COUNT]={
    [UI_COLOR_BG]=0x0b1020,
    [UI_COLOR_SURFACE]=0x1d2b3a,
    [UI_COLOR_SURFACE_ALT]=0x17263f,
    [UI_COLOR_SURFACE_HIGH]=0x22314a,
    [UI_COLOR_TEXT]=0xffffff,
    [UI_COLOR_TEXT_DIM]=0xd8e2ea,
    [UI_COLOR_TEXT_MUTED]=0x90a4ae,
    [UI_COLOR_DIVIDER]=0x2a3b52,
    [UI_COLOR_TRACK]=0x2a3b52,
    [UI_COLOR_SCRIM]=0x000000,
    [UI_COLOR_ACCENT]=UI_THEME_DEFAULT_ACCENT,
    [UI_COLOR_ACCENT_TEXT]=0xffffff,
    [UI_COLOR_ACCENT_SOFT]=UI_THEME_DEFAULT_ACCENT,
    [UI_COLOR_SUCCESS]=0x4caf50,
    [UI_COLOR_WARNING]=0xffb300,
    [UI_COLOR_ERROR]=0xef5350,
};

static ui_theme_listener_item_t g_listeners[UI_THEME_LISTENER_MAX];
static size_t g_listener_count;
static bool g_inited;
static uint32_t g_accent;

static uint8_t ui_theme_luma(uint32_t rgb){
    uint8_t r=(rgb >> 16) & 0xFF;
    uint8_t g=(rgb >> 8) & 0xFF;
    uint8_t b=rgb & 0xFF;
    return (uint8_t)((299u*r+587u*g+114u*b)/1000u);
}

static uint32_t ui_theme_mix(uint32_t fg,uint32_t bg,uint32_t fg_pct){
    uint32_t r=(((fg >> 16) & 0xFF)*fg_pct+((bg >> 16) & 0xFF)*(100-fg_pct))/100;
    uint32_t g=(((fg >> 8) & 0xFF)*fg_pct+((bg >> 8) & 0xFF)*(100-fg_pct))/100;
    uint32_t b=((fg & 0xFF)*fg_pct+(bg & 0xFF)*(100-fg_pct))/100;
    return (r << 16) | (g << 8) | b;
}

static void ui_theme_apply_accent(uint32_t accent_rgb){
    g_accent=accent_rgb;
    g_colors[UI_COLOR_ACCENT]=accent_rgb;
    g_colors[UI_COLOR_ACCENT_TEXT]=(ui_theme_luma(accent_rgb)>140)
                                   ? g_colors[UI_COLOR_BG] : 0xffffff;
    g_colors[UI_COLOR_ACCENT_SOFT]=ui_theme_mix(accent_rgb,
                                                g_colors[UI_COLOR_SURFACE_ALT],30);
}

static void ui_theme_ensure(void){
    if(g_inited){
        return;
    }
    g_inited=true;
    ui_theme_apply_accent(UI_THEME_DEFAULT_ACCENT);
}

void ui_theme_set_music_accent(bool active,uint32_t accent_rgb){
    ui_theme_ensure();

    uint32_t accent=(active && accent_rgb!=0) ? accent_rgb : UI_THEME_DEFAULT_ACCENT;
    if(accent==g_accent){
        return;
    }
    ui_theme_apply_accent(accent);

    ui_theme_listener_item_t listeners[UI_THEME_LISTENER_MAX];
    size_t count=g_listener_count;
    for(size_t i=0;i<count;i++){
        listeners[i]=g_listeners[i];
    }
    for(size_t i=0;i<count;i++){
        if(listeners[i].cb!=NULL){
            listeners[i].cb(listeners[i].user_data);
        }
    }
}

uint32_t ui_theme_rgb(ui_color_t color){
    ui_theme_ensure();
    if((int)color<0 || (int)color>=UI_COLOR_COUNT){
        return 0;
    }
    return g_colors[color];
}

lv_color_t ui_theme_color(ui_color_t color){
    return lv_color_hex(ui_theme_rgb(color));
}

void ui_theme_add_listener(ui_theme_listener_t cb,void *user_data){
    if(cb==NULL){
        return;
    }
    ui_theme_ensure();

    for(size_t i=0;i<g_listener_count;i++){
        if(g_listeners[i].cb==cb && g_listeners[i].user_data==user_data){
            return;
        }
    }
    if(g_listener_count>=UI_THEME_LISTENER_MAX){
        return;
    }

    g_listeners[g_listener_count].cb=cb;
    g_listeners[g_listener_count].user_data=user_data;
    g_listener_count++;
}

void ui_theme_remove_listener(ui_theme_listener_t cb,void *user_data){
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
