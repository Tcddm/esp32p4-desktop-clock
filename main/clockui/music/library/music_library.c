#include "music_library.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "../port/music_port.h"

#define MUSIC_LIB_ROOT "/sdcard/music"
#define MUSIC_LIB_PATH_MAX 512

static music_group_t *g_groups;
static size_t g_group_count;
static size_t g_group_cap;

static bool name_is_mp3(const char *name){
    size_t len=strlen(name);
    if(len<4){
        return false;
    }
    return strcasecmp(name+len-4,".mp3")==0;
}

static bool path_is_dir(const char *path){
    struct stat st;
    if(stat(path,&st)!=0){
        return false;
    }
    return S_ISDIR(st.st_mode);
}

static int group_cmp(const void *a,const void *b){
    const music_group_t *ga=(const music_group_t *)a;
    const music_group_t *gb=(const music_group_t *)b;
    return strcmp(ga->name,gb->name);
}

static int path_cmp(const void *a,const void *b){
    return strcmp(*(const char *const *)a,*(const char *const *)b);
}

static esp_err_t group_push(const char *name,const char *dir){
    if(g_group_count==g_group_cap){
        size_t cap=(g_group_cap==0) ? 8 : g_group_cap*2;
        music_group_t *p=(music_group_t *)realloc(g_groups,cap*sizeof(*p));
        if(p==NULL){
            return ESP_ERR_NO_MEM;
        }
        g_groups=p;
        g_group_cap=cap;
    }

    char *n=strdup(name);
    char *d=strdup(dir);
    if(n==NULL || d==NULL){
        free(n);
        free(d);
        return ESP_ERR_NO_MEM;
    }

    g_groups[g_group_count].name=n;
    g_groups[g_group_count].dir=d;
    g_group_count++;
    return ESP_OK;
}

static esp_err_t library_discover(void){
    if(!music_port_sd_ready()){
        return ESP_ERR_INVALID_STATE;
    }
    if(!music_port_sd_lock(500)){
        return ESP_ERR_TIMEOUT;
    }

    DIR *dir=opendir(MUSIC_LIB_ROOT);
    if(dir==NULL){
        music_port_sd_unlock();
        return ESP_ERR_NOT_FOUND;
    }

    struct dirent *ent;
    while((ent=readdir(dir))!=NULL){
        if(strcmp(ent->d_name,".")==0 || strcmp(ent->d_name,"..")==0){
            continue;
        }

        char path[MUSIC_LIB_PATH_MAX];
        int n=snprintf(path,sizeof(path),"%s/%s",MUSIC_LIB_ROOT,ent->d_name);
        if(n<0 || (size_t)n>=sizeof(path)){
            continue;
        }
        if(!path_is_dir(path)){
            continue;
        }

        esp_err_t err=group_push(ent->d_name,path);
        if(err!=ESP_OK){
            closedir(dir);
            music_port_sd_unlock();
            return err;
        }
    }

    closedir(dir);
    music_port_sd_unlock();

    if(g_group_count>1){
        qsort(g_groups,g_group_count,sizeof(music_group_t),group_cmp);
    }

    if(g_group_count==0){
        esp_err_t err=group_push("全部",MUSIC_LIB_ROOT);
        if(err!=ESP_OK){
            return err;
        }
    }

    return ESP_OK;
}

esp_err_t music_library_init(void){
    music_library_deinit();

    esp_err_t err=library_discover();
    if(err!=ESP_OK){
        music_library_deinit();
    }
    return err;
}

void music_library_deinit(void){
    for(size_t i=0;i<g_group_count;i++){
        free(g_groups[i].name);
        free(g_groups[i].dir);
    }
    free(g_groups);
    g_groups=NULL;
    g_group_count=0;
    g_group_cap=0;
}

size_t music_library_group_count(void){
    return g_group_count;
}

const music_group_t *music_library_group(size_t index){
    if(index>=g_group_count){
        return NULL;
    }
    return &g_groups[index];
}

esp_err_t music_library_scan(size_t group,music_list_t *out){
    if(out==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    out->paths=NULL;
    out->count=0;

    if(group>=g_group_count){
        return ESP_ERR_INVALID_ARG;
    }

    const char *group_dir=g_groups[group].dir;

    if(!music_port_sd_ready()){
        return ESP_ERR_INVALID_STATE;
    }
    if(!music_port_sd_lock(500)){
        return ESP_ERR_TIMEOUT;
    }

    DIR *dir=opendir(group_dir);
    if(dir==NULL){
        music_port_sd_unlock();
        return ESP_ERR_NOT_FOUND;
    }

    char **paths=NULL;
    size_t count=0;
    size_t cap=0;
    esp_err_t err=ESP_OK;

    struct dirent *ent;
    while((ent=readdir(dir))!=NULL){
        if(!name_is_mp3(ent->d_name)){
            continue;
        }

        if(count==cap){
            size_t new_cap=(cap==0) ? 16 : cap*2;
            char **p=(char **)realloc(paths,new_cap*sizeof(*p));
            if(p==NULL){
                err=ESP_ERR_NO_MEM;
                break;
            }
            paths=p;
            cap=new_cap;
        }

        char full[MUSIC_LIB_PATH_MAX];
        int n=snprintf(full,sizeof(full),"%s/%s",group_dir,ent->d_name);
        if(n<0 || (size_t)n>=sizeof(full)){
            continue;
        }

        char *copy=strdup(full);
        if(copy==NULL){
            err=ESP_ERR_NO_MEM;
            break;
        }
        paths[count++]=copy;
    }

    closedir(dir);
    music_port_sd_unlock();

    if(err!=ESP_OK){
        for(size_t i=0;i<count;i++){
            free(paths[i]);
        }
        free(paths);
        return err;
    }

    if(count>1){
        qsort(paths,count,sizeof(char *),path_cmp);
    }

    out->paths=paths;
    out->count=count;
    return ESP_OK;
}

void music_library_free(music_list_t *list){
    if(list==NULL){
        return;
    }

    for(size_t i=0;i<list->count;i++){
        free(list->paths[i]);
    }
    free(list->paths);
    list->paths=NULL;
    list->count=0;
}
