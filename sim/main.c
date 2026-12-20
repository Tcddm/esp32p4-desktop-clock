#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#include "SDL.h"
#include "lvgl.h"

#include "clockui/ambient/ui_ambient.h"
#include "clockui/boot/ui_boot.h"
#include "clockui/font/ui_fonts.h"
#include "clockui/home/ui_home.h"
#include "clockui/notify_bar/ui_notify_bar.h"
#include "clockui/settings/settings.h"
#include "clockui/settings/settings_page.h"
#include "clockui/theme/ui_theme.h"
#include "notify/notify.h"

#define SIM_W 480
#define SIM_H 320
#define SIM_BOOT_MS 1200
#define SIM_BOOT_HOLD_MS 150
#define SIM_BOOT_SHOT_MS 500

static SDL_Window *g_window;
static SDL_Renderer *g_renderer;
static SDL_Texture *g_texture;
static lv_color_t g_draw_buf[SIM_W*SIM_H];
static lv_color_t g_frame_buf[SIM_W*SIM_H];
static lv_disp_draw_buf_t g_draw_dsc;

static int32_t g_mouse_x;
static int32_t g_mouse_y;
static bool g_mouse_pressed;
static bool g_running;
static uint32_t g_sample_id;
static bool g_auto_shot;
static uint32_t g_auto_shot_at;
static const char *g_auto_shot_path;
static bool g_test_accent_on;
static uint32_t g_test_accent=0x3DA5FF;

static void sim_save_shot(const char *path){
    if(path==NULL || path[0]=='\0'){
        return;
    }

    SDL_Surface *surf=SDL_CreateRGBSurfaceWithFormatFrom(
        g_frame_buf,SIM_W,SIM_H,16,SIM_W*(int)sizeof(lv_color_t),
        SDL_PIXELFORMAT_RGB565);
    if(surf==NULL){
        fprintf(stderr,"SDL_CreateRGBSurfaceWithFormatFrom failed: %s\n",SDL_GetError());
        return;
    }
    if(SDL_SaveBMP(surf,path)!=0){
        fprintf(stderr,"SDL_SaveBMP failed: %s\n",SDL_GetError());
    }else{
        printf("[SIM] saved screenshot: %s\n",path);
    }
    SDL_FreeSurface(surf);
}

static uint8_t *sim_read_file(const char *path,size_t *out_size){
    if(path==NULL || path[0]=='\0' || out_size==NULL){
        return NULL;
    }

    FILE *fp=fopen(path,"rb");
    if(fp==NULL){
        return NULL;
    }
    if(fseek(fp,0,SEEK_END)!=0){
        fclose(fp);
        return NULL;
    }
    long len=ftell(fp);
    if(len<=0 || len>(32*1024*1024)){
        fclose(fp);
        return NULL;
    }
    rewind(fp);

    uint8_t *data=(uint8_t *)malloc((size_t)len);
    if(data==NULL){
        fclose(fp);
        return NULL;
    }
    if(fread(data,1,(size_t)len,fp)!=(size_t)len){
        free(data);
        fclose(fp);
        return NULL;
    }
    fclose(fp);
    *out_size=(size_t)len;
    return data;
}

static uint8_t *sim_load_ttf(const char *arg,size_t *out_size){
    const char *env=getenv("SIM_FONT");
    const char *paths[]={
        arg,
        env,
        "sim/assets/font.ttf",
        "../assets/font.ttf",
        "assets/font.ttf",
        "font.ttf",
        NULL,
    };

    for(size_t i=0;i<(sizeof(paths)/sizeof(paths[0]));i++){
        if(paths[i]==NULL || paths[i][0]=='\0'){
            continue;
        }
        uint8_t *data=sim_read_file(paths[i],out_size);
        if(data!=NULL){
            printf("[SIM] loaded font: %s\n",paths[i]);
            return data;
        }
    }
    return NULL;
}

static void sim_flush_cb(lv_disp_drv_t *drv,const lv_area_t *area,
                         lv_color_t *color_p){
    lv_coord_t w=area->x2-area->x1+1;
    lv_coord_t h=area->y2-area->y1+1;

    for(lv_coord_t y=0;y<h;y++){
        size_t dst=(size_t)(area->y1+y)*SIM_W+(size_t)area->x1;
        memcpy(&g_frame_buf[dst],&color_p[(size_t)y*w],
               (size_t)w*sizeof(lv_color_t));
    }

    if(g_texture!=NULL && g_renderer!=NULL){
        SDL_UpdateTexture(g_texture,NULL,g_frame_buf,SIM_W*(int)sizeof(lv_color_t));
        SDL_RenderClear(g_renderer);
        SDL_RenderCopy(g_renderer,g_texture,NULL,NULL);
        SDL_RenderPresent(g_renderer);
    }
    lv_disp_flush_ready(drv);
}

static void sim_mouse_read_cb(lv_indev_drv_t *drv,lv_indev_data_t *data){
    (void)drv;
    data->point.x=g_mouse_x;
    data->point.y=g_mouse_y;
    data->state=g_mouse_pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void sim_sdl_init(void){
    if(SDL_Init(SDL_INIT_VIDEO)!=0){
        fprintf(stderr,"SDL_Init failed: %s\n",SDL_GetError());
        exit(1);
    }

    g_window=SDL_CreateWindow("P4 Desktop Clock Sim",
                              SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,
                              SIM_W,SIM_H,SDL_WINDOW_SHOWN);
    if(g_window==NULL){
        fprintf(stderr,"SDL_CreateWindow failed: %s\n",SDL_GetError());
        exit(1);
    }

    g_renderer=SDL_CreateRenderer(g_window,-1,
                                  SDL_RENDERER_ACCELERATED|SDL_RENDERER_PRESENTVSYNC);
    if(g_renderer==NULL){
        g_renderer=SDL_CreateRenderer(g_window,-1,0);
    }
    if(g_renderer==NULL){
        fprintf(stderr,"SDL_CreateRenderer failed: %s\n",SDL_GetError());
        exit(1);
    }

    g_texture=SDL_CreateTexture(g_renderer,SDL_PIXELFORMAT_RGB565,
                                SDL_TEXTUREACCESS_STREAMING,SIM_W,SIM_H);
    if(g_texture==NULL){
        fprintf(stderr,"SDL_CreateTexture failed: %s\n",SDL_GetError());
        exit(1);
    }
}

static void sim_lvgl_init(void){
    lv_init();

    lv_disp_draw_buf_init(&g_draw_dsc,g_draw_buf,NULL,SIM_W*SIM_H);
    static lv_disp_drv_t disp_drv;
    lv_disp_drv_init(&disp_drv);
    disp_drv.hor_res=SIM_W;
    disp_drv.ver_res=SIM_H;
    disp_drv.flush_cb=sim_flush_cb;
    disp_drv.draw_buf=&g_draw_dsc;
    lv_disp_drv_register(&disp_drv);

    static lv_indev_drv_t indev_drv;
    lv_indev_drv_init(&indev_drv);
    indev_drv.type=LV_INDEV_TYPE_POINTER;
    indev_drv.read_cb=sim_mouse_read_cb;
    lv_indev_drv_register(&indev_drv);
}

static void sim_post_samples(void){
    notify_post(NOTIFY_SRC_WIFI,NOTIFY_PRIO_NORMAL,0,"wifi",
                "WiFi已连接","HomeWiFi  192.168.1.23");
    notify_post(NOTIFY_SRC_TIME,NOTIFY_PRIO_LOW,0,"ntp",
                "时间已同步","2026-12-17 12:34:56");
    notify_post(NOTIFY_SRC_APP,NOTIFY_PRIO_HIGH,0,"sim-wrap",
                "动态高度测试",
                "这是一条很长的通知正文，用来验证自动换行和卡片高度增高，不应该把宽度撑开。");
    notify_post(NOTIFY_SRC_SYS,NOTIFY_PRIO_NORMAL,0,"sim-long",
                "无空格长文本测试",
                "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789");
}

static void sim_push_sample(void){
    char key[16];
    char title[30];
    char body[96];
    snprintf(key,sizeof(key),"sim_%u",(unsigned)++g_sample_id);
    snprintf(title,sizeof(title),"测试通知 #%u",(unsigned)g_sample_id);
    snprintf(body,sizeof(body),"这是运行时追加的通知，用于测试动态高度和列表刷新。");
    notify_post(NOTIFY_SRC_APP,NOTIFY_PRIO_NORMAL,0,key,title,body);
    ui_notify_bar_refresh();
}

int main(int argc,char **argv){
    setvbuf(stdout,NULL,_IONBF,0);
    setvbuf(stderr,NULL,_IONBF,0);

    const char *font_arg=NULL;
    int shot_mode=0;
    for(int i=1;i<argc;i++){
        if(strcmp(argv[i],"--shot")==0){
            shot_mode=1;
        }else if(strcmp(argv[i],"--shot-bar")==0){
            shot_mode=2;
        }else if(strcmp(argv[i],"--shot-settings")==0){
            shot_mode=3;
        }else if(strcmp(argv[i],"--shot-boot")==0){
            shot_mode=4;
        }else if(strcmp(argv[i],"--shot-ambient")==0){
            shot_mode=5;
        }else if(strncmp(argv[i],"--accent=",9)==0){
            g_test_accent=(uint32_t)strtoul(argv[i]+9,NULL,16);
            g_test_accent_on=true;
        }else{
            font_arg=argv[i];
        }
    }

    size_t ttf_size=0;
    uint8_t *ttf=sim_load_ttf(font_arg,&ttf_size);
    if(ttf==NULL){
        printf("[SIM] font not found, using fallback fonts\n");
    }

    sim_sdl_init();
    sim_lvgl_init();
    settings_init();
    notify_init();
    sim_post_samples();
    ui_boot_show();

    bool boot_active=true;
    bool boot_prepared=false;
    bool boot_font_ok=false;
    int boot_last_pct=-1;
    uint32_t boot_start=SDL_GetTicks();

    g_running=true;
    uint32_t last=SDL_GetTicks();
    while(g_running){
        SDL_Event ev;
        while(SDL_PollEvent(&ev)){
            if(ev.type==SDL_QUIT){
                g_running=false;
            }else if(ev.type==SDL_KEYDOWN){
                if(ev.key.keysym.sym==SDLK_ESCAPE){
                    g_running=false;
                }else if(ev.key.keysym.sym==SDLK_n){
                    sim_push_sample();
                }else if(ev.key.keysym.sym==SDLK_s){
                    sim_save_shot("sim_shot.bmp");
                }else if(ev.key.keysym.sym==SDLK_a){
                    g_test_accent_on=!g_test_accent_on;
                    ui_theme_set_music_accent(g_test_accent_on,g_test_accent);
                }
            }else if(ev.type==SDL_MOUSEMOTION){
                g_mouse_x=ev.motion.x;
                g_mouse_y=ev.motion.y;
            }else if(ev.type==SDL_MOUSEBUTTONDOWN){
                if(ev.button.button==SDL_BUTTON_LEFT){
                    g_mouse_x=ev.button.x;
                    g_mouse_y=ev.button.y;
                    g_mouse_pressed=true;
                }
            }else if(ev.type==SDL_MOUSEBUTTONUP){
                if(ev.button.button==SDL_BUTTON_LEFT){
                    g_mouse_x=ev.button.x;
                    g_mouse_y=ev.button.y;
                    g_mouse_pressed=false;
                }
            }
        }

        if(g_mouse_x<0) g_mouse_x=0;
        if(g_mouse_x>=SIM_W) g_mouse_x=SIM_W-1;
        if(g_mouse_y<0) g_mouse_y=0;
        if(g_mouse_y>=SIM_H) g_mouse_y=SIM_H-1;

        uint32_t now=SDL_GetTicks();
        lv_tick_inc(now-last);
        last=now;
        lv_timer_handler();

        if(boot_active){
            uint32_t elapsed=now-boot_start;
            int pct=(int)((elapsed*100)/SIM_BOOT_MS);
            if(pct>100) pct=100;
            if(pct<0) pct=0;

            if(pct>=95 && !boot_prepared){
                boot_prepared=true;
                boot_font_ok=ui_home_prepare(ttf,ttf_size);
            }
            if(pct!=boot_last_pct){
                const char *status="Loading font...";
                if(pct>=100){
                    status=boot_font_ok ? "Ready" : "Font fallback";
                }else if(pct>=95){
                    status="Creating font...";
                }
                ui_boot_set_progress(pct,status);
                boot_last_pct=pct;
            }

            if(shot_mode==4){
                if(elapsed>=SIM_BOOT_SHOT_MS){
                    sim_save_shot("sim_shot_boot.bmp");
                    g_running=false;
                }
            }else if(elapsed>=(SIM_BOOT_MS+SIM_BOOT_HOLD_MS)){
                if(!boot_prepared){
                    boot_prepared=true;
                    boot_font_ok=ui_home_prepare(ttf,ttf_size);
                }
                ui_home_show();
                ui_boot_destroy();
                boot_active=false;
                if(g_test_accent_on){
                    ui_theme_set_music_accent(true,g_test_accent);
                }

                if(shot_mode==2){
                    ui_notify_bar_open();
                }else if(shot_mode==3){
                    settings_page_show(lv_scr_act());
                }else if(shot_mode==5){
                    ui_ambient_show();
                }
                if(shot_mode>0 && shot_mode!=4){
                    g_auto_shot=true;
                    g_auto_shot_at=now+800;
                    if(shot_mode==1){
                        g_auto_shot_path="sim_shot.bmp";
                    }else if(shot_mode==2){
                        g_auto_shot_path="sim_shot_bar.bmp";
                    }else if(shot_mode==3){
                        g_auto_shot_path="sim_shot_settings.bmp";
                    }else{
                        g_auto_shot_path="sim_shot_ambient.bmp";
                    }
                }
            }
        }

        if(g_auto_shot && now>=g_auto_shot_at){
            sim_save_shot(g_auto_shot_path);
            g_auto_shot=false;
            g_running=false;
        }
        SDL_Delay(5);
    }

    SDL_DestroyTexture(g_texture);
    SDL_DestroyRenderer(g_renderer);
    SDL_DestroyWindow(g_window);
    SDL_Quit();
    free(ttf);
    return 0;
}
