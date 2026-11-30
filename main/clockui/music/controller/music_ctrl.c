#include "music_ctrl.h"

#include <stdlib.h>
#include <string.h>

#include "../parser/id3_parser.h"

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
    free(info->cover.data);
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
