#include "music_loader.h"

#include <stdlib.h>
#include <string.h>
#include "clockui/ui_heap.h"

#include "../parser/id3_parser.h"
#include "../lyrics/lrc_parser.h"

#define PARSER_POOL_CNT 4

typedef struct{
    music_parser parser;
    bool in_use;
} parser_slot_t;

static parser_slot_t g_parser_pool[PARSER_POOL_CNT];
static bool g_pool_ready;

void music_info_init(music_info_t *info){
    if(info==NULL){
        return;
    }
    memset(info,0,sizeof(*info));
    lyrics_doc_init(&info->lyrics);
}

void music_info_free(music_info_t *info){
    if(info==NULL){
        return;
    }

    free(info->title);
    free(info->artist);
    free(info->album);
    ui_free(info->cover.data);
    free(info->cover.mime);
    lyrics_doc_free(&info->lyrics);
    memset(info,0,sizeof(*info));
}

void music_info_reset(music_info_t *info){
    if(info==NULL){
        return;
    }
    music_info_free(info);
    music_info_init(info);
}

esp_err_t music_info_clone(music_info_t *dst,const music_info_t *src){
    if(dst==NULL || src==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    music_info_init(dst);

    if(src->title!=NULL){
        dst->title=strdup(src->title);
        if(dst->title==NULL){
            goto fail;
        }
    }
    if(src->artist!=NULL){
        dst->artist=strdup(src->artist);
        if(dst->artist==NULL){
            goto fail;
        }
    }
    if(src->album!=NULL){
        dst->album=strdup(src->album);
        if(dst->album==NULL){
            goto fail;
        }
    }

    dst->duration_ms=src->duration_ms;
    dst->bitrate_bps=src->bitrate_bps;
    dst->sample_rate=src->sample_rate;
    dst->channels=src->channels;
    dst->audio_offset=src->audio_offset;
    dst->audio_size=src->audio_size;

    if(src->cover.data!=NULL && src->cover.size>0){
        dst->cover.data=(uint8_t *)ui_malloc(src->cover.size);
        if(dst->cover.data==NULL){
            goto fail;
        }
        memcpy(dst->cover.data,src->cover.data,src->cover.size);
        dst->cover.size=src->cover.size;
        dst->cover.picture_type=src->cover.picture_type;
        if(src->cover.mime!=NULL){
            dst->cover.mime=strdup(src->cover.mime);
            if(dst->cover.mime==NULL){
                goto fail;
            }
        }
    }

    for(size_t i=0;i<src->lyrics.count;i++){
        const lyrics_line_t *line=&src->lyrics.lines[i];
        if(lyrics_doc_append(&dst->lyrics,line->start_ms,line->end_ms,
                             line->text,line->translation)!=ESP_OK){
            goto fail;
        }
        lyrics_line_t *cloned=&dst->lyrics.lines[dst->lyrics.count-1];
        cloned->order=line->order;
        cloned->char_count=line->char_count;
        if(line->segs!=NULL && line->seg_count>0){
            cloned->segs=(lyrics_seg_t *)ui_malloc((size_t)line->seg_count*sizeof(lyrics_seg_t));
            if(cloned->segs==NULL){
                goto fail;
            }
            memcpy(cloned->segs,line->segs,(size_t)line->seg_count*sizeof(lyrics_seg_t));
            cloned->seg_count=line->seg_count;
        }
    }
    dst->has_lyrics=src->has_lyrics;

    return ESP_OK;

fail:
    music_info_free(dst);
    return ESP_ERR_NO_MEM;
}

esp_err_t music_info_load_sidecar_lyrics(music_info_t *info,const char *media_path){
    if(info==NULL || media_path==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    lyrics_doc_t sidecar;
    lyrics_doc_init(&sidecar);
    esp_err_t err=lrc_load_sidecar(&sidecar,media_path);
    if(err!=ESP_OK || sidecar.count==0){
        lyrics_doc_free(&sidecar);
        return (err!=ESP_OK) ? err : ESP_ERR_NOT_FOUND;
    }

    lyrics_doc_free(&info->lyrics);
    info->lyrics=sidecar;
    info->has_lyrics=true;
    return ESP_OK;
}

void music_parser_pool_init(void){
    for(int i=0;i<PARSER_POOL_CNT;i++){
        g_parser_pool[i].in_use=false;
        g_parser_pool[i].parser.vtable=NULL;
        g_parser_pool[i].parser.type=MUSIC_MP3;
    }
    g_pool_ready=true;
}

music_parser *music_parser_acquire(music_type_t type){
    if(!g_pool_ready){
        music_parser_pool_init();
    }

    const music_parser_vtable_t *vtable=NULL;
    if(type==MUSIC_MP3){
        vtable=&mp3_parser_vtable;
    }
    if(vtable==NULL){
        return NULL;
    }

    for(int i=0;i<PARSER_POOL_CNT;i++){
        if(!g_parser_pool[i].in_use){
            g_parser_pool[i].parser.type=type;
            g_parser_pool[i].parser.vtable=vtable;
            g_parser_pool[i].in_use=true;
            return &g_parser_pool[i].parser;
        }
    }
    return NULL;
}

void music_parser_release(music_parser *parser){
    if(parser==NULL){
        return;
    }
    parser_slot_t *slot=(parser_slot_t *)parser;
    slot->in_use=false;
    slot->parser.vtable=NULL;
}

esp_err_t music_info_load_file_ex(music_type_t type,const char *path,uint32_t flags,
                                  music_info_t *info){
    if(path==NULL || info==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    music_parser *parser=music_parser_acquire(type);
    if(parser==NULL || parser->vtable==NULL || parser->vtable->load_file==NULL){
        music_parser_release(parser);
        return ESP_ERR_NOT_SUPPORTED;
    }

    esp_err_t err=parser->vtable->load_file(parser,path,flags,info);
    music_parser_release(parser);
    if(err==ESP_OK && (flags & MUSIC_INFO_LYRICS)){
        music_info_load_sidecar_lyrics(info,path);
    }
    return err;
}

esp_err_t music_info_load_file(music_type_t type,const char *path,music_info_t *info){
    return music_info_load_file_ex(type,path,MUSIC_INFO_ALL,info);
}

esp_err_t music_info_load_memory(music_type_t type,const uint8_t *data,size_t size,
                                 uint32_t flags,music_info_t *info){
    if(data==NULL || size==0 || info==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    music_parser *parser=music_parser_acquire(type);
    if(parser==NULL || parser->vtable==NULL || parser->vtable->load_memory==NULL){
        music_parser_release(parser);
        return ESP_ERR_NOT_SUPPORTED;
    }

    esp_err_t err=parser->vtable->load_memory(parser,data,size,flags,info);
    music_parser_release(parser);
    return err;
}
