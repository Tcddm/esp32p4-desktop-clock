#include "music_ctrl.h"
#include <string.h>
#include <stdlib.h>
#include "clockui/theme/ui_theme.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG="MUSIC_CTRL";

struct music_ctrl{
    char **paths;
    size_t count;
    size_t index;
    size_t pending_index;

    music_info_t *info;
    music_info_t *retired_info;

    music_ctrl_mode_t mode;
    esp_err_t last_error;

    bool use_player;
    bool loop;
    bool seeking;
    bool stopping;
    bool was_playing;
    bool ui_attached;
    bool waiting_ui_start;
    bool lyrics_ready;

    uint32_t duration_ms;
    uint32_t position_ms;
    music_player_state_t playback;
    uint32_t start_ms; 
    uint32_t generation;
    uint32_t load_base_attempt;

    volatile uint32_t ext_pos_ms;
    volatile bool ext_pos_valid;

    music_theme_t theme;
};

esp_err_t music_ctrl_create(music_ctrl_t **out){
    if(out==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    music_ctrl_t *ctrl=(music_ctrl_t *)calloc(1,sizeof(music_ctrl_t));
    if(ctrl==NULL){
        return ESP_ERR_NO_MEM;
    }

    *out=ctrl;

    return ESP_OK;
}

static void ctrl_info_free(music_info_t **slot){
    if(slot==NULL || *slot==NULL){
        return;
    }
    music_info_free(*slot);
    free(*slot);
    *slot=NULL;
}

static void ctrl_apply_theme_accent(music_ctrl_t *ctrl){
    if(ctrl==NULL || ctrl->info==NULL){
        ui_theme_set_music_accent(false,0);
        return;
    }

    if(ctrl->info->cover.data!=NULL && ctrl->info->cover.size>0){
        ui_theme_set_music_accent(true,ctrl->theme.accent);
    }else{
        ui_theme_set_music_accent(false,0);
    }
}

void music_ctrl_close(music_ctrl_t *ctrl){
    if(ctrl==NULL || ctrl->mode==MUSIC_CTRL_IDLE){
        return;
    }

    if(ctrl->use_player || ctrl->mode==MUSIC_CTRL_LOADING){
        ctrl->stopping=true;
        music_player_stop();
    }

    ctrl_info_free(&ctrl->info);
    ctrl_info_free(&ctrl->retired_info);
    ui_theme_set_music_accent(false,0);

    ctrl->index=0;
    ctrl->pending_index=0;
    ctrl->mode=MUSIC_CTRL_IDLE;
    ctrl->last_error=ESP_OK;
    ctrl->use_player=false;
    ctrl->loop=false;
    ctrl->seeking=false;
    ctrl->stopping=false;
    ctrl->was_playing=false;
    ctrl->waiting_ui_start=false;
    ctrl->lyrics_ready=false;
    ctrl->duration_ms=0;
    ctrl->start_ms=0;
    ctrl->ext_pos_ms=0;
    ctrl->ext_pos_valid=false;
    ctrl->position_ms=0;
    ctrl->playback=0;
}

void music_ctrl_destroy(music_ctrl_t *ctrl){
    if(ctrl==NULL){
        return;
    }

    music_ctrl_close(ctrl);

    for(size_t i=0;i<ctrl->count;i++){
        free(ctrl->paths[i]);
    }
    free(ctrl->paths);

    free(ctrl);
}

static esp_err_t ctrl_load_at(music_ctrl_t *ctrl,size_t index){
    if(ctrl==NULL || ctrl->paths==NULL || index>=ctrl->count){
        return ESP_ERR_INVALID_ARG;
    }
    if(ctrl->mode==MUSIC_CTRL_LOADING){
        return ESP_ERR_INVALID_STATE;
    }

    //停正在播放的歌
    if(ctrl->use_player){
        ctrl->stopping=true;
        music_player_stop();
    }

    //退休旧info，延迟一代释放
    if(ctrl->retired_info!=NULL){
        music_info_free(ctrl->retired_info);
        free(ctrl->retired_info);
        ctrl->retired_info=NULL;
    }
    ctrl->retired_info=ctrl->info;
    ctrl->info=NULL;

    ctrl->mode=MUSIC_CTRL_LOADING;
    ctrl->last_error=ESP_OK;
    ctrl->ext_pos_valid=false;
    ctrl->ext_pos_ms=0;
    ctrl->seeking=false;
    ctrl->was_playing=false;
    ctrl->lyrics_ready=false;
    ctrl->use_player=false;
    ctrl->pending_index=index;
    ctrl->load_base_attempt=music_player_attempt();

    //交给player做唯一加载（先暂停，等界面就绪再播放）
    if(music_player_prepare(ctrl->paths[index])!=ESP_OK){
        ctrl->mode=MUSIC_CTRL_ERROR;
        ctrl->index=index;
        ctrl->generation++;
        ctrl->last_error=ESP_FAIL;
        ui_theme_set_music_accent(false,0);
    }
    ctrl->stopping=false;

    return (ctrl->mode==MUSIC_CTRL_ERROR) ? ctrl->last_error : ESP_OK;
}

esp_err_t music_ctrl_set_playlist(music_ctrl_t *ctrl,const char *const *paths,size_t count){
    if(ctrl==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    if(paths==NULL){
        count=0;
    }

    //深拷贝新表
    char **copy=NULL;
    if(count>0){
        copy=(char **)calloc(count,sizeof(char *));
        if(copy==NULL){
            return ESP_ERR_NO_MEM;
        }
        for(size_t i=0;i<count;i++){
            if(paths[i]==NULL){
                for(size_t j=0;j<i;j++){
                    free(copy[j]);
                }
                free(copy);
                return ESP_ERR_INVALID_ARG;
            }
            copy[i]=strdup(paths[i]);
            if(copy[i]==NULL){
                for(size_t j=0;j<i;j++){
                    free(copy[j]);
                }
                free(copy);
                return ESP_ERR_NO_MEM;
            }
        }
    }

    //替换旧表
    for(size_t i=0;i<ctrl->count;i++){
        free(ctrl->paths[i]);
    }
    free(ctrl->paths);
    ctrl->paths=copy;
    ctrl->count=count;
    ctrl->index=0;

    return ESP_OK;
}

esp_err_t music_ctrl_open_index(music_ctrl_t *ctrl,size_t index){
    if(ctrl==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    return ctrl_load_at(ctrl,index);
}

void music_ctrl_toggle_play(music_ctrl_t *ctrl){
    if(ctrl==NULL){
        return;
    }

    if(music_ctrl_is_open(ctrl) && ctrl->use_player){
        music_player_toggle_pause();
    }
}

void music_ctrl_seek(music_ctrl_t *ctrl,uint32_t position_ms){
    if(ctrl==NULL){
        return;
    }
    if(!music_ctrl_is_open(ctrl) || !ctrl->use_player || !ctrl->lyrics_ready){
        return;
    }

    uint32_t duration=ctrl->duration_ms;
    if(duration>0 && position_ms>duration){
        position_ms=duration;
    }

    music_player_seek(position_ms);
}

void music_ctrl_next(music_ctrl_t *ctrl){
    if(ctrl==NULL || ctrl->count==0){
        return;
    }
    size_t index=(ctrl->index+1)%ctrl->count;
    ctrl_load_at(ctrl,index);
}

void music_ctrl_prev(music_ctrl_t *ctrl){
    if(ctrl==NULL || ctrl->count==0){
        return;
    }
    size_t index=ctrl->index==0 ? ctrl->count-1 : ctrl->index-1;
    ctrl_load_at(ctrl,index);
}

void music_ctrl_set_seeking(music_ctrl_t *ctrl,bool seeking){
    if(ctrl==NULL){
        return;
    }
    ctrl->seeking=seeking;
}
void music_ctrl_set_external_position(music_ctrl_t *ctrl,uint32_t position_ms){
    if(ctrl==NULL){
        return;
    }
    ctrl->ext_pos_valid=true;
    ctrl->ext_pos_ms=position_ms;
}

void music_ctrl_update(music_ctrl_t *ctrl,uint32_t now_ms){
    if(ctrl==NULL){
        return;
    }
    if(ctrl->mode!=MUSIC_CTRL_LOADING){
        ctrl_apply_theme_accent(ctrl);
    }

    //加载中：等待player就绪后接管元数据
    if(ctrl->mode==MUSIC_CTRL_LOADING){
        bool ready=music_player_ready_attempt()>ctrl->load_base_attempt;
        bool failed=music_player_error_attempt()>ctrl->load_base_attempt;

        if(!ready && !failed){
            return; /* 仍在加载 */
        }

        if(failed){
            ctrl->mode=MUSIC_CTRL_ERROR;
            ctrl->index=ctrl->pending_index;
            ctrl->generation++;
            ctrl->last_error=ESP_FAIL;
            ctrl->stopping=false;
            return;
        }

        music_info_t *info=(music_info_t *)calloc(1,sizeof(*info));
        if(info==NULL){
            ctrl->mode=MUSIC_CTRL_ERROR;
            ctrl->index=ctrl->pending_index;
            ctrl->generation++;
            ctrl->last_error=ESP_ERR_NO_MEM;
            ctrl->stopping=false;
            return;
        }
        music_info_init(info);

        int64_t t_ready=esp_timer_get_time();

        const music_info_t *src=music_player_info();
        if(src==NULL || music_info_clone(info,src)!=ESP_OK){
            music_info_free(info);
            free(info);
            ctrl->mode=MUSIC_CTRL_ERROR;
            ctrl->index=ctrl->pending_index;
            ctrl->generation++;
            ctrl->last_error=ESP_FAIL;
            ctrl->stopping=false;
            return;
        }

        bool has_meta=(info->title!=NULL || info->artist!=NULL ||
                       info->album!=NULL || info->cover.data!=NULL ||
                       info->duration_ms>0);

        int64_t t_clone=esp_timer_get_time();
        ctrl->info=info;
        music_theme_from_cover(info->cover.data,info->cover.size,&ctrl->theme);
        ctrl_apply_theme_accent(ctrl);
        int64_t t_theme=esp_timer_get_time();

        ESP_LOGI(TAG,"[性能]克隆歌曲信息=%d ms 解析主题色=%d ms",
                 (int)((t_clone-t_ready)/1000),(int)((t_theme-t_clone)/1000));

        if(info->has_lyrics && info->lyrics.count>0){
            ctrl->duration_ms=(info->duration_ms>0)
                              ? info->duration_ms
                              : info->lyrics.lines[info->lyrics.count-1].end_ms;
            ctrl->mode=MUSIC_CTRL_LYRICS;
        }else if(has_meta){
            ctrl->duration_ms=info->duration_ms;
            ctrl->mode=MUSIC_CTRL_INFO;
        }else{
            ctrl_info_free(&ctrl->info);
            ctrl->mode=MUSIC_CTRL_ERROR;
            ctrl->index=ctrl->pending_index;
            ctrl->generation++;
            ctrl->last_error=ESP_ERR_NOT_FOUND;
            ctrl->stopping=false;
            return;
        }

        ctrl->lyrics_ready=(ctrl->mode==MUSIC_CTRL_INFO);
        ctrl->start_ms=now_ms;
        ctrl->use_player=true;
        ctrl->loop=false;
        ctrl->index=ctrl->pending_index;
        ctrl->generation++;
        ctrl->stopping=false;
        ctrl->was_playing=true;

        //有界面时等界面渲染完再起播，无界面直接后台播放
        if(ctrl->ui_attached){
            ctrl->waiting_ui_start=true;
        }else{
            music_player_start();
            ctrl->waiting_ui_start=false;
        }
    }

    //只有会播放的会话才推进
    if(ctrl->mode!=MUSIC_CTRL_LYRICS && ctrl->mode!=MUSIC_CTRL_INFO){
        return;
    }

    //结束检测和自动续播
    if(ctrl->use_player){
        music_player_state_t st=music_player_state();

        if(ctrl->was_playing && !ctrl->stopping &&
           (st==MUSIC_PLAYER_STOPPED || st==MUSIC_PLAYER_IDLE)){
            ctrl->was_playing=false;
            if(ctrl->count>0){
                music_ctrl_next(ctrl);
            }
            return;
        }

        ctrl->was_playing=(st==MUSIC_PLAYER_PLAYING || st==MUSIC_PLAYER_PAUSED);
    }

    //聚合当前位置
    uint32_t total=ctrl->duration_ms;
    uint32_t pos;

    if(ctrl->use_player){
        pos=music_player_position_ms();
        uint32_t player_total=music_player_duration_ms();
        if(player_total>0){
            total=player_total;
        }
    }else if(ctrl->ext_pos_valid){
        pos=ctrl->ext_pos_ms;
    }else{
        //内部时钟
        uint32_t elapsed=now_ms-ctrl->start_ms;
        pos=elapsed;
        if(total>0 && ctrl->loop){
            pos=elapsed%(total+2000u);
        }
    }

    if(total>0 && pos>total){
        pos=total;
    }

    //缓存给snapshot
    ctrl->duration_ms=total;
    ctrl->position_ms=pos;
    ctrl->playback=ctrl->use_player ? music_player_state() : MUSIC_PLAYER_PLAYING;
}
void music_ctrl_snapshot(const music_ctrl_t *ctrl,music_ctrl_view_t *out){
    if(ctrl==NULL || out==NULL){
        return;
    }
    out->duration_ms=ctrl->duration_ms;
    out->generation=ctrl->generation;
    out->info=ctrl->info;
    out->last_error=ctrl->last_error;
    out->mode=ctrl->mode;
    out->has_player=ctrl->use_player;
    out->seek_ready=ctrl->lyrics_ready;
    out->playback=ctrl->playback;
    out->position_ms=ctrl->position_ms;
    out->seeking=ctrl->seeking;
    out->track_count=ctrl->count;
    out->track_index=ctrl->index;
    out->theme=(ctrl->info!=NULL) ? &ctrl->theme : NULL;
}

bool music_ctrl_is_open(const music_ctrl_t *ctrl){
    return (ctrl!=NULL && (ctrl->mode==MUSIC_CTRL_LYRICS || ctrl->mode==MUSIC_CTRL_INFO));
}

bool music_ctrl_is_loading(const music_ctrl_t *ctrl){
    return (ctrl!=NULL && ctrl->mode==MUSIC_CTRL_LOADING);
}

void music_ctrl_set_ui_attached(music_ctrl_t *ctrl,bool attached){
    if(ctrl==NULL){
        return;
    }
    ctrl->ui_attached=attached;
    if(!attached && ctrl->waiting_ui_start){
        music_player_start();
        ctrl->waiting_ui_start=false;
    }
}

void music_ctrl_ui_ready(music_ctrl_t *ctrl){
    if(ctrl==NULL){
        return;
    }
    if(ctrl->waiting_ui_start){
        music_player_start();
        ctrl->waiting_ui_start=false;
    }
}

void music_ctrl_set_lyrics_ready(music_ctrl_t *ctrl,bool ready){
    if(ctrl==NULL){
        return;
    }
    ctrl->lyrics_ready=ready;
}

