#include "compat.h"

#include <string.h>
#include <time.h>

size_t strlcpy(char *dst,const char *src,size_t size){
    if(dst==NULL || src==NULL){
        return 0;
    }

    size_t len=strlen(src);
    if(size>0){
        size_t copy=(len>=size) ? (size-1) : len;
        memcpy(dst,src,copy);
        dst[copy]='\0';
    }
    return len;
}

struct tm *localtime_r(const time_t *t,struct tm *out){
    if(t==NULL || out==NULL){
        return NULL;
    }

    struct tm *src=localtime(t);
    if(src!=NULL){
        *out=*src;
    }
    return (src!=NULL) ? out : NULL;
}
