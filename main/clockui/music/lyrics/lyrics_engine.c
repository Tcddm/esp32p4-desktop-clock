#include "lyrics_engine.h"

#include <stdlib.h>
#include <string.h>

static char *dup_cstr(const char *s){
    if(s==NULL){
        return NULL;
    }
    size_t len=strlen(s);
    char *out=(char *)malloc(len+1);
    if(out==NULL){
        return NULL;
    }
    memcpy(out,s,len+1);
    return out;
}

void lyrics_doc_init(lyrics_doc_t *doc){
    if(doc!=NULL){
        memset(doc,0,sizeof(*doc));
    }
}

void lyrics_doc_free(lyrics_doc_t *doc){
    if(doc==NULL){
        return;
    }
    for(size_t i=0;i<doc->count;i++){
        free(doc->lines[i].text);
        free(doc->lines[i].translation);
    }
    free(doc->lines);
    memset(doc,0,sizeof(*doc));
}

esp_err_t lyrics_doc_append(lyrics_doc_t *doc,uint32_t start_ms,uint32_t end_ms,
                            const char *text,const char *translation){
    if(doc==NULL || text==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    lyrics_line_t *lines=(lyrics_line_t *)realloc(doc->lines,
                                                  (doc->count+1)*sizeof(lyrics_line_t));
    if(lines==NULL){
        return ESP_ERR_NO_MEM;
    }
    doc->lines=lines;

    char *text_copy=dup_cstr(text);
    if(text_copy==NULL){
        return ESP_ERR_NO_MEM;
    }

    char *translation_copy=NULL;
    if(translation!=NULL && translation[0]!='\0'){
        translation_copy=dup_cstr(translation);
        if(translation_copy==NULL){
            free(text_copy);
            return ESP_ERR_NO_MEM;
        }
    }

    lyrics_line_t *line=&doc->lines[doc->count];
    line->start_ms=start_ms;
    line->end_ms=end_ms;
    line->order=(uint32_t)doc->count;
    line->text=text_copy;
    line->translation=translation_copy;
    doc->count++;
    return ESP_OK;
}

static int cmp_line(const void *a,const void *b){
    const lyrics_line_t *la=(const lyrics_line_t *)a;
    const lyrics_line_t *lb=(const lyrics_line_t *)b;
    if(la->start_ms<lb->start_ms){
        return -1;
    }
    if(la->start_ms>lb->start_ms){
        return 1;
    }
    if(la->order<lb->order){
        return -1;
    }
    if(la->order>lb->order){
        return 1;
    }
    return 0;
}

void lyrics_doc_sort(lyrics_doc_t *doc){
    if(doc==NULL || doc->count<2){
        return;
    }
    qsort(doc->lines,doc->count,sizeof(lyrics_line_t),cmp_line);
}

void lyrics_doc_finalize(lyrics_doc_t *doc){
    if(doc==NULL){
        return;
    }
    for(size_t i=0;i<doc->count;i++){
        lyrics_line_t *line=&doc->lines[i];
        if(line->end_ms>line->start_ms){
            continue;
        }
        if(i+1<doc->count && doc->lines[i+1].start_ms>line->start_ms){
            line->end_ms=doc->lines[i+1].start_ms;
        }else{
            line->end_ms=line->start_ms+5000;
        }
    }
}

int lyrics_line_at(const lyrics_doc_t *doc,uint32_t t_ms){
    if(doc==NULL || doc->count==0){
        return -1;
    }
    if(t_ms<doc->lines[0].start_ms){
        return -1;
    }

    size_t lo=0;
    size_t hi=doc->count-1;
    size_t found=0;
    while(lo<=hi){
        size_t mid=lo+(hi-lo)/2;
        if(doc->lines[mid].start_ms<=t_ms){
            found=mid;
            lo=mid+1;
        }else{
            if(mid==0){
                break;
            }
            hi=mid-1;
        }
    }
    return (int)found;
}

uint32_t lyrics_line_progress(const lyrics_doc_t *doc,int index,uint32_t t_ms){
    if(doc==NULL || index<0 || (size_t)index>=doc->count){
        return 0;
    }

    const lyrics_line_t *line=&doc->lines[index];
    if(t_ms<=line->start_ms){
        return 0;
    }
    if(t_ms>=line->end_ms){
        return 1000;
    }

    uint32_t span=line->end_ms-line->start_ms;
    if(span==0){
        return 1000;
    }
    return (uint32_t)(((uint64_t)(t_ms-line->start_ms)*1000u)/span);
}
