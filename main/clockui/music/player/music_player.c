#include "music_player.h"

#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "../port/music_port.h"
#include "music_cache.h"
#include "audio_decoder.h"
#include "../parser/mpeg_frame.h"

static const char *TAG="MUSIC_PLAYER";

#define PLAYER_TASK_STACK (24*1024)
#define PLAYER_TASK_PRIO 10
#define PLAYER_TASK_CORE 1
#define PLAYER_CMD_QUEUE_LEN 8
#define PLAYER_SCRATCH_INIT (16*1024)
#define PLAYER_SEEK_PREROLL 2

typedef enum{
    CMD_NONE=0,
    CMD_PLAY,
    CMD_PAUSE,
    CMD_RESUME,
    CMD_TOGGLE_PAUSE,
    CMD_SEEK,
    CMD_STOP
} player_cmd_type_t;

typedef struct{
    player_cmd_type_t type;
    char *path;
    uint32_t ms;
    bool start_paused;
} player_cmd_t;

typedef enum{
    ACT_END=0,
    ACT_STOP,
    ACT_PLAY
} player_action_t;

static TaskHandle_t g_task;
static QueueHandle_t g_cmd_queue;
static volatile music_player_state_t g_state=MUSIC_PLAYER_IDLE;
static volatile uint32_t g_position_ms;
static volatile uint32_t g_duration_ms;
static volatile uint8_t g_preload_percent;
static volatile uint32_t g_attempt;
static volatile uint32_t g_ready_attempt;
static volatile uint32_t g_error_attempt;

static music_info_t g_info;
static music_cache_t g_cache;
static mp3_index_t g_index;
static audio_decoder_t *g_decoder;
static uint8_t *g_scratch;
static size_t g_scratch_cap;
static int16_t g_silence[1024];
static bool g_info_valid;

static char *g_pending_path;
static bool g_pending_paused;

static void player_free_song(void){
    if(g_decoder!=NULL){
        audio_decoder_close(g_decoder);
        g_decoder=NULL;
    }
    music_cache_free(&g_cache);
    mp3_index_free(&g_index);
    music_info_reset(&g_info);
    g_info_valid=false;
    g_duration_ms=0;
    g_position_ms=0;
}

static void player_cache_progress(size_t done,size_t total,void *user){
    (void)user;
    if(total==0){
        g_preload_percent=0;
        return;
    }
    g_preload_percent=(uint8_t)((done*100u)/total);
}

static esp_err_t player_scratch_ensure(size_t size){
    if(size<=g_scratch_cap){
        return ESP_OK;
    }
    size_t new_cap=(g_scratch_cap==0) ? PLAYER_SCRATCH_INIT : g_scratch_cap;
    while(new_cap<size){
        new_cap*=2;
    }
    uint8_t *p=(uint8_t *)heap_caps_realloc(g_scratch,new_cap,
                                            MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    if(p==NULL){
        p=(uint8_t *)realloc(g_scratch,new_cap);
    }
    if(p==NULL){
        return ESP_ERR_NO_MEM;
    }
    g_scratch=p;
    g_scratch_cap=new_cap;
    return ESP_OK;
}

static void player_write_pcm(const uint8_t *pcm,size_t pcm_len,uint8_t channels,
                             uint8_t bits_per_sample){
    if(pcm==NULL || pcm_len==0){
        return;
    }
    if(channels==0){
        channels=2;
    }
    if(bits_per_sample==0){
        bits_per_sample=16;
    }

    size_t bytes_per_sample=bits_per_sample/8;
    size_t denom=(size_t)channels*bytes_per_sample;
    if(denom==0){
        return;
    }
    size_t frames=pcm_len/denom;
    if(frames==0){
        return;
    }

    if(bits_per_sample!=16){
        music_port_audio_write_pcm(pcm,pcm_len);
        return;
    }
    if(channels==2){
        music_port_audio_write_pcm(pcm,pcm_len);
        return;
    }

    size_t out_bytes=frames*2u*sizeof(int16_t);
    if(player_scratch_ensure(out_bytes)!=ESP_OK){
        return;
    }

    const int16_t *src=(const int16_t *)pcm;
    int16_t *dst=(int16_t *)g_scratch;

    for(size_t i=0;i<frames;i++){
        int16_t sample=src[i];
        dst[i*2]=sample;
        dst[i*2+1]=sample;
    }

    music_port_audio_write_pcm(g_scratch,out_bytes);
}

static void player_write_silence(void){
    music_port_audio_write_pcm(g_silence,sizeof(g_silence));
}

static void player_seek(uint32_t ms,uint32_t *frame_idx,uint32_t *decoded_samples,
                        uint32_t *discard_until){
    uint32_t target_sample=mp3_index_ms_to_sample(&g_index,ms);
    int idx=mp3_index_find(&g_index,target_sample);
    if(idx<0){
        idx=0;
    }

    uint32_t start=(uint32_t)idx;
    if(start>=PLAYER_SEEK_PREROLL){
        start-=PLAYER_SEEK_PREROLL;
    }

    audio_decoder_reset(g_decoder);

    *frame_idx=start;
    *decoded_samples=g_index.frames[start].sample_index;
    *discard_until=target_sample;
    g_position_ms=ms;
}

static player_action_t player_run_song(void){
    uint32_t frame_idx=0;
    uint32_t decoded_samples=0;
    uint32_t discard_until=0;
    bool paused=(g_state==MUSIC_PLAYER_PAUSED);

    while(1){
        player_cmd_t cmd;
        while(xQueueReceive(g_cmd_queue,&cmd,0)==pdTRUE){
            player_action_t action=ACT_END;
            switch(cmd.type){
                case CMD_PLAY:
                    g_pending_path=cmd.path;
                    g_pending_paused=cmd.start_paused;
                    cmd.path=NULL;
                    action=ACT_PLAY;
                    break;
                case CMD_STOP:
                    action=ACT_STOP;
                    break;
                case CMD_PAUSE:
                    paused=true;
                    g_state=MUSIC_PLAYER_PAUSED;
                    break;
                case CMD_RESUME:
                    paused=false;
                    g_state=MUSIC_PLAYER_PLAYING;
                    break;
                case CMD_TOGGLE_PAUSE:
                    paused=!paused;
                    g_state=paused ? MUSIC_PLAYER_PAUSED : MUSIC_PLAYER_PLAYING;
                    break;
                case CMD_SEEK:
                    player_seek(cmd.ms,&frame_idx,&decoded_samples,&discard_until);
                    paused=false;
                    g_state=MUSIC_PLAYER_PLAYING;
                    break;
                default:
                    break;
            }
            free(cmd.path);
            if(action!=ACT_END){
                return action;
            }
        }

        if(paused){
            player_write_silence();
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        if(frame_idx>=g_index.count){
            g_state=MUSIC_PLAYER_STOPPED;
            return ACT_END;
        }

        const mp3_frame_t *f=&g_index.frames[frame_idx];
        const uint8_t *frame=g_cache.data+g_index.audio_offset+f->offset;

        const uint8_t *pcm=NULL;
        size_t pcm_len=0;
        esp_err_t err=audio_decoder_decode(g_decoder,frame,f->size,&pcm,&pcm_len);
        if(err!=ESP_OK || pcm_len==0){
            frame_idx++;
            continue;
        }

        audio_decoder_info_t dinfo;
        memset(&dinfo,0,sizeof(dinfo));
        audio_decoder_get_info(g_decoder,&dinfo);

        uint8_t channels=(dinfo.channels>0) ? dinfo.channels : 2;
        uint8_t bits=(dinfo.bits_per_sample>0) ? dinfo.bits_per_sample : 16;

        if(dinfo.sample_rate>0 && dinfo.sample_rate!=g_index.sample_rate){
            music_port_audio_set_sample_rate(dinfo.sample_rate);
            g_index.sample_rate=dinfo.sample_rate;
        }

        size_t bytes_per_sample=bits/8;
        size_t denom=(size_t)channels*bytes_per_sample;
        uint32_t frame_samples=(denom>0) ? (uint32_t)(pcm_len/denom) : 0;

        if(decoded_samples+frame_samples>discard_until){
            player_write_pcm(pcm,pcm_len,channels,bits);
        }

        decoded_samples+=frame_samples;
        g_position_ms=mp3_index_sample_to_ms(&g_index,decoded_samples);
        frame_idx++;
    }
}

static esp_err_t player_start_song(const char *path){
    player_free_song();

    int64_t t0=esp_timer_get_time();
    int64_t t_phase=t0;

    g_state=MUSIC_PLAYER_PRELOADING;
    g_preload_percent=0;

    if(!music_port_sd_ready()){
        g_state=MUSIC_PLAYER_ERROR;
        return ESP_ERR_INVALID_STATE;
    }
    if(!music_port_sd_lock(1000)){
        g_state=MUSIC_PLAYER_ERROR;
        return ESP_ERR_TIMEOUT;
    }

    esp_err_t err=music_cache_load(path,&g_cache,player_cache_progress,NULL);
    music_port_sd_unlock();

    if(err!=ESP_OK){
        ESP_LOGE(TAG,"缓存加载失败: %s",esp_err_to_name(err));
        g_state=MUSIC_PLAYER_ERROR;
        return err;
    }
    int64_t t_now=esp_timer_get_time();
    ESP_LOGI(TAG,"[性能]缓存耗时=%d ms",(int)((t_now-t_phase)/1000));
    t_phase=t_now;

    err=music_info_load_memory(MUSIC_MP3,g_cache.data,g_cache.size,
                               MUSIC_INFO_TAGS|MUSIC_INFO_LYRICS|MUSIC_INFO_COVER|
                               MUSIC_INFO_DURATION|MUSIC_INFO_AUDIO_RANGE,
                               &g_info);
    if(err!=ESP_OK){
        ESP_LOGE(TAG,"歌曲信息加载失败: %s",esp_err_to_name(err));
        g_state=MUSIC_PLAYER_ERROR;
        return err;
    }
    g_info_valid=true;

    if(music_port_sd_lock(1000)){
        music_info_load_sidecar_lyrics(&g_info,path);
        music_port_sd_unlock();
    }

    t_now=esp_timer_get_time();
    ESP_LOGI(TAG,"[性能]加载信息耗时=%d ms",(int)((t_now-t_phase)/1000));
    t_phase=t_now;

    err=mp3_index_build(&g_index,g_cache.data,g_cache.size,
                        g_info.audio_offset,g_info.audio_size);
    if(err!=ESP_OK){
        ESP_LOGE(TAG,"索引构建失败: %s",esp_err_to_name(err));
        g_state=MUSIC_PLAYER_ERROR;
        return err;
    }

    t_now=esp_timer_get_time();
    ESP_LOGI(TAG,"[性能]索引构建耗时=%d ms",(int)((t_now-t_phase)/1000));
    t_phase=t_now;

    g_decoder=audio_decoder_open_mp3();
    if(g_decoder==NULL){
        g_state=MUSIC_PLAYER_ERROR;
        return ESP_ERR_NO_MEM;
    }

    uint32_t sample_rate=(g_index.sample_rate>0) ? g_index.sample_rate : g_info.sample_rate;
    if(sample_rate>0){
        music_port_audio_set_sample_rate(sample_rate);
    }

    g_duration_ms=mp3_index_sample_to_ms(&g_index,g_index.total_samples);
    if(g_duration_ms==0){
        g_duration_ms=g_info.duration_ms;
    }
    g_position_ms=0;
    g_preload_percent=100;

    music_port_audio_unmute();
    g_state=MUSIC_PLAYER_PLAYING;

    t_now=esp_timer_get_time();
    ESP_LOGI(TAG,"[性能]解码器及音频准备耗时=%d ms 总耗时=%d ms",
             (int)((t_now-t_phase)/1000),(int)((t_now-t0)/1000));
    return ESP_OK;
}

static void music_player_task(void *arg){
    (void)arg;

    for(;;){
        if(g_pending_path==NULL){
            player_cmd_t cmd;
            if(xQueueReceive(g_cmd_queue,&cmd,portMAX_DELAY)!=pdTRUE){
                continue;
            }

            switch(cmd.type){
                case CMD_PLAY:
                    g_pending_path=cmd.path;
                    g_pending_paused=cmd.start_paused;
                    cmd.path=NULL;
                    break;
                case CMD_STOP:
                    player_free_song();
                    g_state=MUSIC_PLAYER_IDLE;
                    break;
                default:
                    break;
            }
            free(cmd.path);

            if(g_pending_path==NULL){
                continue;
            }
        }

        uint32_t attempt=++g_attempt;
        if(player_start_song(g_pending_path)!=ESP_OK){
            g_error_attempt=attempt;
            free(g_pending_path);
            g_pending_path=NULL;
            continue;
        }
        if(g_pending_paused){
            g_state=MUSIC_PLAYER_PAUSED;
        }
        g_ready_attempt=attempt;
        free(g_pending_path);
        g_pending_path=NULL;

        player_action_t action=player_run_song();

        if(action==ACT_STOP){
            player_free_song();
            g_state=MUSIC_PLAYER_IDLE;
        }else if(action==ACT_PLAY){
            player_free_song();
        }else{
            player_free_song();
            g_state=MUSIC_PLAYER_IDLE;
        }
    }
}

esp_err_t music_player_init(void){
    if(g_task!=NULL){
        return ESP_OK;
    }

    music_info_init(&g_info);
    mp3_index_init(&g_index);

    g_cmd_queue=xQueueCreate(PLAYER_CMD_QUEUE_LEN,sizeof(player_cmd_t));
    if(g_cmd_queue==NULL){
        return ESP_ERR_NO_MEM;
    }

    BaseType_t ret=xTaskCreatePinnedToCore(music_player_task,"music_player",
                                           PLAYER_TASK_STACK,NULL,
                                           PLAYER_TASK_PRIO,&g_task,
                                           PLAYER_TASK_CORE);
    if(ret!=pdPASS){
        vQueueDelete(g_cmd_queue);
        g_cmd_queue=NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

static esp_err_t player_send(player_cmd_type_t type,const char *path,uint32_t ms,
                             bool start_paused){
    if(g_cmd_queue==NULL){
        return ESP_ERR_INVALID_STATE;
    }

    player_cmd_t cmd;
    memset(&cmd,0,sizeof(cmd));
    cmd.type=type;
    cmd.ms=ms;
    cmd.start_paused=start_paused;
    if(path!=NULL){
        cmd.path=strdup(path);
        if(cmd.path==NULL){
            return ESP_ERR_NO_MEM;
        }
    }

    if(xQueueSend(g_cmd_queue,&cmd,pdMS_TO_TICKS(100))!=pdTRUE){
        free(cmd.path);
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

esp_err_t music_player_play(const char *path){
    if(path==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    return player_send(CMD_PLAY,path,0,false);
}

esp_err_t music_player_prepare(const char *path){
    if(path==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    return player_send(CMD_PLAY,path,0,true);
}

esp_err_t music_player_start(void){
    return player_send(CMD_RESUME,NULL,0,false);
}

esp_err_t music_player_toggle_pause(void){
    return player_send(CMD_TOGGLE_PAUSE,NULL,0,false);
}

esp_err_t music_player_seek(uint32_t ms){
    return player_send(CMD_SEEK,NULL,ms,false);
}

esp_err_t music_player_stop(void){
    return player_send(CMD_STOP,NULL,0,false);
}

void music_player_set_volume(uint8_t volume){
    music_port_audio_set_volume(volume);
}

uint8_t music_player_get_volume(void){
    return music_port_audio_get_volume();
}

music_player_state_t music_player_state(void){
    return g_state;
}

uint32_t music_player_position_ms(void){
    return g_position_ms;
}

uint32_t music_player_duration_ms(void){
    return g_duration_ms;
}

uint8_t music_player_preload_percent(void){
    return g_preload_percent;
}

uint32_t music_player_attempt(void){
    return g_attempt;
}

uint32_t music_player_ready_attempt(void){
    return g_ready_attempt;
}

uint32_t music_player_error_attempt(void){
    return g_error_attempt;
}

const music_info_t *music_player_info(void){
    return g_info_valid ? &g_info : NULL;
}
