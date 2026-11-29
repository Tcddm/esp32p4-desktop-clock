#include "ui_main.h"
#include "lvgl.h"
#include "clockui/music/music_page.h"
#include "lvgl/bsp_lvgl.h"
#include "sd/bsp_sd.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static const char *TAG="CLOCK_UI";

#define UI_FONT_FS_PATH "/sdcard/fonts/ui.ttf"
#define UI_FONT_TIME_SIZE 64
#define UI_FONT_DATE_SIZE 24
#define UI_FONT_SMALL_SIZE 16
#define UI_FONT_TIME_CACHE (64 * 1024)
#define UI_FONT_DATE_CACHE (24 * 1024)
#define UI_FONT_SMALL_CACHE (12 * 1024)
#define UI_FONT_MAX_SIZE (24 * 1024 * 1024)

#define UI_BOOT_TASK_STACK 8192
#define UI_BOOT_TASK_PRIO 4
#define UI_BOOT_TIMEOUT_MS 15000
#define UI_BOOT_RETRY_MS 500
#define UI_BOOT_CHUNK_SIZE (64 * 1024)
#define UI_CLOCK_UPDATE_MS 1000

static lv_obj_t *s_boot_screen;
static lv_obj_t *s_boot_title;
static lv_obj_t *s_boot_status;
static lv_obj_t *s_boot_bar;

static lv_obj_t *s_screen;
static lv_obj_t *s_time_label;
static lv_obj_t *s_date_label;
static lv_obj_t *s_week_label;
static lv_obj_t *s_status_label;
static lv_obj_t *s_theme_btn;
static lv_obj_t *s_lyrics_btn;

static uint8_t *s_ttf_data;
static size_t s_ttf_size;

static lv_font_t *s_font_time;
static lv_font_t *s_font_date;
static lv_font_t *s_font_small;

static bool s_main_shown;
static bool s_boot_warned;
static int s_theme_index;

static const uint32_t s_bg_colors[] = {
    0x0b1020,
    0x1d2b3a,
};

static const uint32_t s_text_colors[] = {
    0xffffff,
    0xf0e6d2,
};

static void ui_apply_theme(void)
{
    if(s_screen){
        lv_obj_set_style_bg_color(s_screen,lv_color_hex(s_bg_colors[s_theme_index]),0);
    }
    if(s_time_label){
        lv_obj_set_style_text_color(s_time_label,lv_color_hex(s_text_colors[s_theme_index]),0);
    }
    if(s_date_label){
        lv_obj_set_style_text_color(s_date_label,lv_color_hex(s_text_colors[s_theme_index]),0);
    }
    if(s_week_label){
        lv_obj_set_style_text_color(s_week_label,lv_color_hex(s_text_colors[s_theme_index]),0);
    }
}

static void ui_boot_set_progress(int value,const char *text)
{
    if(s_boot_bar==NULL){
        return;
    }
    if(value<0) value=0;
    if(value>100) value=100;
    lv_bar_set_value(s_boot_bar,value,LV_ANIM_OFF);
    if(s_boot_status){
        lv_label_set_text_fmt(s_boot_status,"%s %d%%",text,value);
    }
}

static void ui_create_boot_screen(void)
{
    s_boot_screen=lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_boot_screen,lv_color_hex(0x0b1020),0);
    lv_obj_set_style_bg_opa(s_boot_screen,LV_OPA_COVER,0);

    s_boot_title=lv_label_create(s_boot_screen);
    lv_label_set_text(s_boot_title,"Clock UI");
    lv_obj_set_style_text_font(s_boot_title,&lv_font_montserrat_48,0);
    lv_obj_set_style_text_color(s_boot_title,lv_color_white(),0);
    lv_obj_align(s_boot_title,LV_ALIGN_CENTER,0,-80);

    s_boot_bar=lv_bar_create(s_boot_screen);
    lv_obj_set_size(s_boot_bar,320,20);
    lv_bar_set_range(s_boot_bar,0,100);
    lv_bar_set_value(s_boot_bar,0,LV_ANIM_OFF);
    lv_obj_align(s_boot_bar,LV_ALIGN_CENTER,0,20);

    s_boot_status=lv_label_create(s_boot_screen);
    lv_label_set_text(s_boot_status,"Waiting SD...");
    lv_obj_set_style_text_font(s_boot_status,&lv_font_montserrat_16,0);
    lv_obj_set_style_text_color(s_boot_status,lv_color_hex(0x90a4ae),0);
    lv_obj_align(s_boot_status,LV_ALIGN_CENTER,0,70);

    lv_scr_load(s_boot_screen);
}

static bool ui_create_fonts_from_data(void)
{
    if(s_ttf_data==NULL || s_ttf_size==0){
        return false;
    }

    s_font_time=lv_tiny_ttf_create_data_ex(s_ttf_data,s_ttf_size,
                                           UI_FONT_TIME_SIZE,
                                           UI_FONT_TIME_CACHE);
    if(s_font_time==NULL){
        ESP_LOGW(TAG,"create time font failed");
        return false;
    }

    s_font_date=lv_tiny_ttf_create_data_ex(s_ttf_data,s_ttf_size,
                                          UI_FONT_DATE_SIZE,
                                          UI_FONT_DATE_CACHE);
    s_font_small=lv_tiny_ttf_create_data_ex(s_ttf_data,s_ttf_size,
                                           UI_FONT_SMALL_SIZE,
                                           UI_FONT_SMALL_CACHE);

    if(s_font_date==NULL){
        s_font_date=(lv_font_t *)&lv_font_montserrat_16;
    }
    if(s_font_small==NULL){
        s_font_small=(lv_font_t *)&lv_font_montserrat_16;
    }
    return true;
}

static void ui_apply_fonts(void)
{
    lv_obj_set_style_text_font(s_time_label,
                               s_font_time?s_font_time:(lv_font_t *)&lv_font_montserrat_48,0);
    lv_obj_set_style_text_font(s_date_label,
                               s_font_date?s_font_date:(lv_font_t *)&lv_font_montserrat_16,0);
    lv_obj_set_style_text_font(s_week_label,
                               s_font_small?s_font_small:(lv_font_t *)&lv_font_montserrat_16,0);
    lv_obj_set_style_text_font(s_status_label,
                               s_font_small?s_font_small:(lv_font_t *)&lv_font_montserrat_16,0);
    lv_obj_t *label=lv_obj_get_child(s_theme_btn,0);
    if(label){
        lv_obj_set_style_text_font(label,
                                   s_font_small?s_font_small:(lv_font_t *)&lv_font_montserrat_16,0);
    }
    if(s_lyrics_btn){
        label=lv_obj_get_child(s_lyrics_btn,0);
        if(label){
            lv_obj_set_style_text_font(label,
                                       s_font_small?s_font_small:(lv_font_t *)&lv_font_montserrat_16,0);
        }
    }
}

static void ui_clock_update(void)
{
    time_t now=time(NULL);
    struct tm tm_now;
    localtime_r(&now,&tm_now);

    char buf[32];
    snprintf(buf,sizeof(buf),"%02d:%02d:%02d",
             tm_now.tm_hour,tm_now.tm_min,tm_now.tm_sec);
    lv_label_set_text(s_time_label,buf);

    static int last_year=9999;
    static int last_mon=-1;
    static int last_day=-1;

    if(tm_now.tm_year!=last_year ||
       tm_now.tm_mon!=last_mon ||
       tm_now.tm_mday!=last_day){
        snprintf(buf,sizeof(buf),"%04d-%02d-%02d",
                 tm_now.tm_year+1900,tm_now.tm_mon+1,tm_now.tm_mday);
        lv_label_set_text(s_date_label,buf);

        static const char *week_cn[]={
            "周日","周一","周二","周三","周四","周五","周六"
        };
        lv_label_set_text(s_week_label,week_cn[tm_now.tm_wday%7]);

        last_year=tm_now.tm_year;
        last_mon=tm_now.tm_mon;
        last_day=tm_now.tm_mday;
    }
}

static void ui_clock_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    ui_clock_update();
}

static void ui_theme_event_cb(lv_event_t *event)
{
    (void)event;
    s_theme_index=(s_theme_index+1)%2;
    ui_apply_theme();
}

static void ui_lyrics_event_cb(lv_event_t *event)
{
    (void)event;
    size_t ttf_size=0;
    const uint8_t *ttf=ui_get_ttf_data(&ttf_size);
    lyrics_demo_start(ttf,ttf_size,s_screen);
}

static void ui_show_main(void)
{
    if(s_main_shown){
        return;
    }
    s_main_shown=true;

    s_screen=lv_obj_create(NULL);
    lv_obj_set_style_bg_opa(s_screen,LV_OPA_COVER,0);

    s_time_label=lv_label_create(s_screen);
    lv_label_set_text(s_time_label,"00:00:00");
    lv_obj_set_style_text_color(s_time_label,lv_color_white(),0);
    lv_obj_align(s_time_label,LV_ALIGN_CENTER,0,-30);

    s_date_label=lv_label_create(s_screen);
    lv_label_set_text(s_date_label,"0000-00-00");
    lv_obj_set_style_text_color(s_date_label,lv_color_hex(0xb0bec5),0);
    lv_obj_align(s_date_label,LV_ALIGN_CENTER,0,30);

    s_week_label=lv_label_create(s_screen);
    lv_label_set_text(s_week_label,"周一");
    lv_obj_set_style_text_color(s_week_label,lv_color_hex(0xb0bec5),0);
    lv_obj_align(s_week_label,LV_ALIGN_CENTER,0,60);

    s_status_label=lv_label_create(s_screen);
    lv_label_set_text(s_status_label,s_font_time?"TinyTTF ready":"Fallback font");
    lv_obj_set_style_text_color(s_status_label,lv_color_hex(0x90a4ae),0);
    lv_obj_align(s_status_label,LV_ALIGN_BOTTOM_LEFT,10,-10);

    s_theme_btn=lv_btn_create(s_screen);
    lv_obj_set_size(s_theme_btn,90,40);
    lv_obj_align(s_theme_btn,LV_ALIGN_BOTTOM_RIGHT,-10,-10);
    lv_obj_t *btn_label=lv_label_create(s_theme_btn);
    lv_label_set_text(btn_label,"Theme");
    lv_obj_center(btn_label);
    lv_obj_add_event_cb(s_theme_btn,ui_theme_event_cb,LV_EVENT_CLICKED,NULL);

    s_lyrics_btn=lv_btn_create(s_screen);
    lv_obj_set_size(s_lyrics_btn,90,40);
    lv_obj_align(s_lyrics_btn,LV_ALIGN_BOTTOM_RIGHT,-10,-60);
    lv_obj_t *lyrics_label=lv_label_create(s_lyrics_btn);
    lv_label_set_text(lyrics_label,"Lyrics");
    lv_obj_center(lyrics_label);
    lv_obj_add_event_cb(s_lyrics_btn,ui_lyrics_event_cb,LV_EVENT_CLICKED,NULL);

    ui_apply_fonts();
    ui_apply_theme();
    ui_clock_update();
    lv_timer_create(ui_clock_timer_cb,UI_CLOCK_UPDATE_MS,NULL);

    lv_scr_load(s_screen);
    if(s_boot_screen){
        lv_obj_del(s_boot_screen);
        s_boot_screen=NULL;
        s_boot_bar=NULL;
        s_boot_status=NULL;
        s_boot_title=NULL;
    }
}

static uint8_t *ui_read_ttf(size_t *out_size)
{
    uint8_t *data=NULL;
    size_t total=0;
    size_t file_size=0;
    int last_pct=-1;

    if(!bsp_sd_lock(1000)){
        return NULL;
    }
    if(bsp_sd_get_card()==NULL){
        bsp_sd_unlock();
        return NULL;
    }

    FILE *fp=fopen(UI_FONT_FS_PATH,"rb");
    if(fp==NULL){
        if(!s_boot_warned){
            ESP_LOGW(TAG,"TTF not found: %s",UI_FONT_FS_PATH);
            s_boot_warned=true;
        }
        bsp_sd_unlock();
        return NULL;
    }

    fseek(fp,0,SEEK_END);
    long size=ftell(fp);
    fseek(fp,0,SEEK_SET);

    if(size<=0 || size>UI_FONT_MAX_SIZE){
        ESP_LOGW(TAG,"invalid TTF size: %ld",size);
        fclose(fp);
        bsp_sd_unlock();
        return NULL;
    }
    file_size=(size_t)size;

    data=heap_caps_malloc(file_size,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(data==NULL){
        ESP_LOGE(TAG,"no PSRAM for TTF (%u bytes)",(unsigned)file_size);
        fclose(fp);
        bsp_sd_unlock();
        return NULL;
    }

    while(total<file_size){
        size_t chunk=UI_BOOT_CHUNK_SIZE;
        if(chunk>file_size-total){
            chunk=file_size-total;
        }
        size_t rd=fread(data+total,1,chunk,fp);
        if(rd==0){
            break;
        }
        total+=rd;
        int pct=(int)((uint64_t)total*90/file_size);
        if(pct!=last_pct){
            last_pct=pct;
            if(bsp_lvgl_lock()){
                ui_boot_set_progress(pct,"Loading font...");
                bsp_lvgl_unlock();
            }
        }
    }

    fclose(fp);
    bsp_sd_unlock();

    if(total!=file_size){
        ESP_LOGW(TAG,"TTF read incomplete: %u/%u",
                 (unsigned)total,(unsigned)file_size);
        heap_caps_free(data);
        return NULL;
    }

    *out_size=file_size;
    return data;
}

static void ui_boot_task(void *arg)
{
    (void)arg;

    TickType_t start=xTaskGetTickCount();

    while(!s_ttf_data){
        if(bsp_sd_is_mounted()){
            s_ttf_data=ui_read_ttf(&s_ttf_size);
            if(s_ttf_data){
                break;
            }
        }

        if((xTaskGetTickCount()-start)>pdMS_TO_TICKS(UI_BOOT_TIMEOUT_MS)){
            ESP_LOGW(TAG,"font load timeout, using fallback");
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(UI_BOOT_RETRY_MS));
    }

    if(s_ttf_data){
        if(bsp_lvgl_lock()){
            ui_boot_set_progress(95,"Creating font...");
            bool ok=ui_create_fonts_from_data();
            ui_boot_set_progress(100,ok?"Ready":"Font fallback");
            bsp_lvgl_unlock();
        }
        vTaskDelay(pdMS_TO_TICKS(300));
    }else{
        if(bsp_lvgl_lock()){
            ui_boot_set_progress(100,"Font timeout, fallback");
            bsp_lvgl_unlock();
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    if(bsp_lvgl_lock()){
        ui_show_main();
        bsp_lvgl_unlock();
    }

    vTaskDelete(NULL);
}

const uint8_t *ui_get_ttf_data(size_t *out_size)
{
    if(out_size){
        *out_size=s_ttf_size;
    }
    return s_ttf_data;
}

lv_obj_t *ui_get_main_screen(void)
{
    return s_screen;
}

void ui_start(void)
{
    setenv("TZ","CST-8",1);
    tzset();

    ui_create_boot_screen();

    BaseType_t ret=xTaskCreate(ui_boot_task,"ui_boot",
                               UI_BOOT_TASK_STACK,NULL,
                               UI_BOOT_TASK_PRIO,NULL);
    if(ret!=pdPASS){
        ESP_LOGE(TAG,"create boot task failed");
        s_font_time=NULL;
        s_font_date=NULL;
        s_font_small=NULL;
        ui_show_main();
    }
}
