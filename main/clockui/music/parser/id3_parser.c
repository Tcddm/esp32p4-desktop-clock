#include "id3_parser.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

#include "mpeg_frame.h"

static const char *TAG="MP3_PARSER";

#define ID3_MAX_TAG_BYTES (32u*1024u*1024u)
#define ID3_MAX_FRAME_BYTES (8u*1024u*1024u)
#define ID3_MAX_TEXT_BYTES (1024u*1024u)
#define ID3_LRC_MAX_BYTES (2u*1024u*1024u)
#define ID3_UNSYNCED_LINE_MS 5000
#define ID3_MPEG_FRAME_MS_44K 26.122f

typedef struct{
    char *buf;
    size_t len;
    size_t cap;
    bool ok;
} strbuf_t;

static void *id3_alloc(size_t size){
    void *p=heap_caps_malloc(size,MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if(p==NULL){
        p=malloc(size);
    }
    return p;
}

static char *id3_strndup(const char *s,size_t n){
    char *out=(char *)malloc(n+1);
    if(out==NULL){
        return NULL;
    }
    memcpy(out,s,n);
    out[n]='\0';
    return out;
}

static uint32_t id3_be32(const uint8_t *b){
    return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) |
           ((uint32_t)b[2] << 8) | (uint32_t)b[3];
}

static uint32_t id3_be24(const uint8_t *b){
    return ((uint32_t)b[0] << 16) | ((uint32_t)b[1] << 8) | (uint32_t)b[2];
}

static uint32_t id3_syncsafe32(const uint8_t *b){
    return ((uint32_t)(b[0] & 0x7F) << 21) |
           ((uint32_t)(b[1] & 0x7F) << 14) |
           ((uint32_t)(b[2] & 0x7F) << 7) |
           (uint32_t)(b[3] & 0x7F);
}

static void id3_deunsync_inplace(uint8_t *data,size_t *len){
    size_t r=0;
    size_t w=0;
    size_t n=*len;
    while(r<n){
        if(data[r]==0xFF && r+1<n && data[r+1]==0x00){
            data[w++]=0xFF;
            r+=2;
        }else{
            data[w++]=data[r++];
        }
    }
    *len=w;
}

static bool id3_decode(const uint8_t *buf,size_t len,uint8_t enc,char **out,
                       size_t *out_len,size_t *consumed){
    if(out==NULL){
        return false;
    }
    if(enc>3){
        enc=0;
    }

    size_t term=len;
    bool found=false;

    if(enc==0 || enc==3){
        for(size_t i=0;i<len;i++){
            if(buf[i]==0x00){
                term=i;
                found=true;
                break;
            }
        }
    }else{
        size_t i=0;
        for(;i+1<len;i+=2){
            if(buf[i]==0x00 && buf[i+1]==0x00){
                term=i;
                found=true;
                break;
            }
        }
    }

    size_t text_len=found ? term : len;
    if(enc==1 || enc==2){
        text_len &= ~(size_t)1;
    }

    if(consumed!=NULL){
        if(found){
            *consumed=term+((enc==0 || enc==3) ? 1 : 2);
        }else{
            *consumed=len;
        }
    }

    if(text_len>(SIZE_MAX/4)){
        return false;
    }

    char *s=(char *)malloc(text_len*4+1);
    if(s==NULL){
        return false;
    }

    size_t o=0;

    if(enc==0){
        for(size_t i=0;i<text_len;i++){
            uint8_t c=buf[i];
            if(c<0x80){
                s[o++]=(char)c;
            }else{
                s[o++]=(char)(0xC0 | (c >> 6));
                s[o++]=(char)(0x80 | (c & 0x3F));
            }
        }
    }else if(enc==3){
        size_t i=0;
        if(text_len>=3 && buf[0]==0xEF && buf[1]==0xBB && buf[2]==0xBF){
            i=3;
        }
        for(;i<text_len;i++){
            s[o++]=(char)buf[i];
        }
    }else{
        bool big_endian=(enc==2);
        size_t i=0;

        if(enc==1 && text_len>=2){
            if(buf[0]==0xFF && buf[1]==0xFE){
                big_endian=false;
                i=2;
            }else if(buf[0]==0xFE && buf[1]==0xFF){
                big_endian=true;
                i=2;
            }
        }

        for(;i+1<text_len;i+=2){
            uint32_t u=big_endian
                         ? ((uint32_t)buf[i] << 8 | buf[i+1])
                         : ((uint32_t)buf[i+1] << 8 | buf[i]);
            if(u==0){
                break;
            }
            if(u>=0xD800 && u<=0xDBFF && i+3<text_len){
                uint32_t lo=big_endian
                              ? ((uint32_t)buf[i+2] << 8 | buf[i+3])
                              : ((uint32_t)buf[i+3] << 8 | buf[i+2]);
                if(lo>=0xDC00 && lo<=0xDFFF){
                    u=0x10000+((u-0xD800) << 10)+(lo-0xDC00);
                    i+=2;
                }
            }

            if(u<0x80){
                s[o++]=(char)u;
            }else if(u<0x800){
                s[o++]=(char)(0xC0 | (u >> 6));
                s[o++]=(char)(0x80 | (u & 0x3F));
            }else if(u<0x10000){
                s[o++]=(char)(0xE0 | (u >> 12));
                s[o++]=(char)(0x80 | ((u >> 6) & 0x3F));
                s[o++]=(char)(0x80 | (u & 0x3F));
            }else{
                s[o++]=(char)(0xF0 | (u >> 18));
                s[o++]=(char)(0x80 | ((u >> 12) & 0x3F));
                s[o++]=(char)(0x80 | ((u >> 6) & 0x3F));
                s[o++]=(char)(0x80 | (u & 0x3F));
            }
        }
    }

    s[o]='\0';
    *out=s;
    if(out_len!=NULL){
        *out_len=o;
    }
    return true;
}

static char *id3_decode_text_frame(const uint8_t *data,size_t len){
    if(len<1){
        return NULL;
    }
    char *out=NULL;
    size_t out_len=0;
    size_t consumed=0;
    if(!id3_decode(data+1,len-1,data[0],&out,&out_len,&consumed)){
        return NULL;
    }
    return out;
}

static bool id3_contains_ci(const char *haystack,const char *needle){
    size_t n=strlen(needle);
    if(n==0){
        return false;
    }
    for(const char *p=haystack;*p!='\0';p++){
        size_t i=0;
        while(i<n && p[i]!='\0' &&
              tolower((unsigned char)p[i])==tolower((unsigned char)needle[i])){
            i++;
        }
        if(i==n){
            return true;
        }
    }
    return false;
}

static void sb_init(strbuf_t *sb){
    sb->buf=NULL;
    sb->len=0;
    sb->cap=0;
    sb->ok=true;
}

static void sb_free(strbuf_t *sb){
    free(sb->buf);
    sb->buf=NULL;
    sb->len=0;
    sb->cap=0;
}

static void sb_reserve(strbuf_t *sb,size_t extra){
    if(!sb->ok){
        return;
    }
    if(sb->len+extra+1>sb->cap){
        size_t cap=(sb->cap==0) ? 128 : sb->cap;
        while(cap<sb->len+extra+1){
            cap*=2;
        }
        char *buf=(char *)realloc(sb->buf,cap);
        if(buf==NULL){
            sb->ok=false;
            return;
        }
        sb->buf=buf;
        sb->cap=cap;
    }
}

static void sb_append(strbuf_t *sb,const char *s,size_t n){
    sb_reserve(sb,n);
    if(!sb->ok){
        return;
    }
    memcpy(sb->buf+sb->len,s,n);
    sb->len+=n;
    sb->buf[sb->len]='\0';
}

static char *id3_trim_dup(const char *s,size_t len){
    while(len>0 && (s[0]==' ' || s[0]=='\t' || s[0]=='\r')){
        s++;
        len--;
    }
    while(len>0 && (s[len-1]==' ' || s[len-1]=='\t' || s[len-1]=='\r')){
        len--;
    }
    return id3_strndup(s,len);
}

static bool id3_parse_time_tag(const char *s,size_t len,uint32_t *out_ms){
    size_t i=0;
    uint32_t minutes=0;
    uint32_t seconds=0;
    uint32_t frac=0;
    uint32_t frac_digits=0;
    bool has_digit=false;

    while(i<len && isdigit((unsigned char)s[i])){
        minutes=minutes*10+(uint32_t)(s[i]-'0');
        i++;
        has_digit=true;
    }
    if(!has_digit || i>=len || s[i]!=':'){
        return false;
    }
    i++;

    has_digit=false;
    while(i<len && isdigit((unsigned char)s[i])){
        seconds=seconds*10+(uint32_t)(s[i]-'0');
        i++;
        has_digit=true;
    }
    if(!has_digit){
        return false;
    }

    if(i<len && (s[i]=='.' || s[i]==':')){
        i++;
        while(i<len && isdigit((unsigned char)s[i]) && frac_digits<3){
            frac=frac*10+(uint32_t)(s[i]-'0');
            frac_digits++;
            i++;
        }
    }
    while(frac_digits<3){
        frac*=10;
        frac_digits++;
    }

    *out_ms=minutes*60000u+seconds*1000u+frac;
    return true;
}

static void id3_lrc_merge(lyrics_doc_t *doc){
    if(doc==NULL || doc->count<2){
        return;
    }

    size_t merged=0;
    for(size_t r=0;r<doc->count;){
        size_t e=r+1;
        while(e<doc->count && doc->lines[e].start_ms==doc->lines[r].start_ms){
            e++;
        }

        if(merged!=r){
            doc->lines[merged]=doc->lines[r];
        }

        for(size_t k=r+1;k<e;k++){
            char *extra=doc->lines[k].text;
            doc->lines[k].text=NULL;
            if(extra==NULL){
                continue;
            }
            if(doc->lines[merged].translation==NULL){
                doc->lines[merged].translation=extra;
            }else{
                size_t a=strlen(doc->lines[merged].translation);
                size_t b=strlen(extra);
                char *both=(char *)malloc(a+1+b+1);
                if(both!=NULL){
                    memcpy(both,doc->lines[merged].translation,a);
                    both[a]=' ';
                    memcpy(both+a+1,extra,b+1);
                    free(doc->lines[merged].translation);
                    doc->lines[merged].translation=both;
                }
                free(extra);
            }
        }

        merged++;
        r=e;
    }
    doc->count=merged;
}

esp_err_t id3_parser_lrc_parse(lyrics_doc_t *doc,const char *lrc_utf8){
    if(doc==NULL || lrc_utf8==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    lyrics_doc_free(doc);
    lyrics_doc_init(doc);

    const char *p=lrc_utf8;
    if((unsigned char)p[0]==0xEF && (unsigned char)p[1]==0xBB &&
       (unsigned char)p[2]==0xBF){
        p+=3;
    }

    int32_t offset_ms=0;

    while(*p!='\0'){
        const char *eol=strchr(p,'\n');
        if(eol==NULL){
            eol=p+strlen(p);
        }

        const char *q=p;
        uint32_t times[16];
        int time_count=0;

        while(q<eol && *q=='['){
            const char *close=(const char *)memchr(q+1,']',(size_t)(eol-q-1));
            if(close==NULL){
                break;
            }

            size_t tag_len=(size_t)(close-q-1);
            uint32_t t_ms=0;
            if(id3_parse_time_tag(q+1,tag_len,&t_ms)){
                if(time_count<16){
                    times[time_count++]=t_ms;
                }
            }else{
                const char *colon=(const char *)memchr(q+1,':',tag_len);
                if(colon!=NULL){
                    size_t name_len=(size_t)(colon-(q+1));
                    if(name_len==6 && memcmp(q+1,"offset",6)==0){
                        char tmp[32];
                        size_t n=(size_t)(close-colon-1);
                        if(n>sizeof(tmp)-1){
                            n=sizeof(tmp)-1;
                        }
                        memcpy(tmp,colon+1,n);
                        tmp[n]='\0';
                        offset_ms=(int32_t)strtol(tmp,NULL,10);
                    }
                }
            }
            q=close+1;
        }

        char *text=id3_trim_dup(q,(size_t)(eol-q));
        if(text==NULL){
            lyrics_doc_free(doc);
            return ESP_ERR_NO_MEM;
        }

        for(int i=0;i<time_count;i++){
            esp_err_t err=lyrics_doc_append(doc,times[i],0,text,NULL);
            if(err!=ESP_OK){
                free(text);
                lyrics_doc_free(doc);
                return err;
            }
        }
        free(text);

        p=(*eol=='\n') ? eol+1 : eol;
    }

    if(doc->count==0){
        lyrics_doc_free(doc);
        return ESP_ERR_NOT_FOUND;
    }

    if(offset_ms!=0){
        for(size_t i=0;i<doc->count;i++){
            int64_t v=(int64_t)doc->lines[i].start_ms+offset_ms;
            doc->lines[i].start_ms=(v<0) ? 0 : (uint32_t)v;
        }
    }

    lyrics_doc_sort(doc);
    id3_lrc_merge(doc);
    lyrics_doc_finalize(doc);
    return ESP_OK;
}

esp_err_t id3_parser_plain_parse(lyrics_doc_t *doc,const char *text,uint32_t line_ms){
    if(doc==NULL || text==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    if(line_ms==0){
        line_ms=ID3_UNSYNCED_LINE_MS;
    }

    lyrics_doc_free(doc);
    lyrics_doc_init(doc);

    const char *p=text;
    if((unsigned char)p[0]==0xEF && (unsigned char)p[1]==0xBB &&
       (unsigned char)p[2]==0xBF){
        p+=3;
    }

    uint32_t index=0;
    while(*p!='\0'){
        const char *eol=strchr(p,'\n');
        if(eol==NULL){
            eol=p+strlen(p);
        }

        char *line=id3_trim_dup(p,(size_t)(eol-p));
        if(line==NULL){
            lyrics_doc_free(doc);
            return ESP_ERR_NO_MEM;
        }

        if(line[0]!='\0'){
            uint32_t start=(uint32_t)((uint64_t)index*line_ms);
            esp_err_t err=lyrics_doc_append(doc,start,start+line_ms,line,NULL);
            if(err!=ESP_OK){
                free(line);
                lyrics_doc_free(doc);
                return err;
            }
            index++;
        }
        free(line);

        p=(*eol=='\n') ? eol+1 : eol;
    }

    if(doc->count==0){
        lyrics_doc_free(doc);
        return ESP_ERR_NOT_FOUND;
    }

    lyrics_doc_finalize(doc);
    return ESP_OK;
}

esp_err_t id3_parser_lrc_load_file(lyrics_doc_t *doc,const char *path){
    if(doc==NULL || path==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    FILE *fp=fopen(path,"rb");
    if(fp==NULL){
        return ESP_ERR_NOT_FOUND;
    }

    if(fseek(fp,0,SEEK_END)!=0){
        fclose(fp);
        return ESP_FAIL;
    }
    long size=ftell(fp);
    if(size<=0 || size>(long)ID3_LRC_MAX_BYTES){
        fclose(fp);
        return ESP_ERR_INVALID_SIZE;
    }
    if(fseek(fp,0,SEEK_SET)!=0){
        fclose(fp);
        return ESP_FAIL;
    }

    char *buf=(char *)malloc((size_t)size+1);
    if(buf==NULL){
        fclose(fp);
        return ESP_ERR_NO_MEM;
    }

    size_t rd=fread(buf,1,(size_t)size,fp);
    fclose(fp);
    if(rd!=(size_t)size){
        free(buf);
        return ESP_FAIL;
    }
    buf[size]='\0';

    esp_err_t err=id3_parser_lrc_parse(doc,buf);
    free(buf);
    return err;
}

static esp_err_t doc_from_text(music_info_t *info,const char *text){
    if(text==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    lyrics_doc_t *doc=&info->lyrics;
    esp_err_t err=id3_parser_lrc_parse(doc,text);
    if(err==ESP_OK && doc->count>0){
        info->has_lyrics=true;
        return ESP_OK;
    }

    lyrics_doc_free(doc);
    lyrics_doc_init(doc);
    err=id3_parser_plain_parse(doc,text,ID3_UNSYNCED_LINE_MS);
    if(err==ESP_OK && doc->count>0){
        info->has_lyrics=true;
    }
    return err;
}

static esp_err_t parse_uslt(music_info_t *info,const uint8_t *data,size_t len){
    if(len<4){
        return ESP_ERR_INVALID_SIZE;
    }

    uint8_t enc=data[0];
    const uint8_t *p=data+4;
    size_t rem=len-4;

    char *desc=NULL;
    size_t desc_len=0;
    size_t consumed=0;
    if(!id3_decode(p,rem,enc,&desc,&desc_len,&consumed)){
        return ESP_ERR_NO_MEM;
    }
    free(desc);

    if(consumed>rem){
        consumed=rem;
    }
    p+=consumed;
    rem-=consumed;

    char *text=NULL;
    size_t text_len=0;
    size_t text_consumed=0;
    if(!id3_decode(p,rem,enc,&text,&text_len,&text_consumed)){
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err=doc_from_text(info,text);
    free(text);
    return err;
}

static esp_err_t parse_txxx(music_info_t *info,const uint8_t *data,size_t len){
    if(len<2){
        return ESP_ERR_INVALID_SIZE;
    }

    uint8_t enc=data[0];
    const uint8_t *p=data+1;
    size_t rem=len-1;

    char *desc=NULL;
    size_t desc_len=0;
    size_t consumed=0;
    if(!id3_decode(p,rem,enc,&desc,&desc_len,&consumed)){
        return ESP_ERR_NO_MEM;
    }

    if(!id3_contains_ci(desc,"lyric")){
        free(desc);
        return ESP_ERR_NOT_FOUND;
    }
    free(desc);

    if(consumed>rem){
        consumed=rem;
    }
    p+=consumed;
    rem-=consumed;

    char *text=NULL;
    size_t text_len=0;
    size_t text_consumed=0;
    if(!id3_decode(p,rem,enc,&text,&text_len,&text_consumed)){
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err=doc_from_text(info,text);
    free(text);
    return err;
}

static esp_err_t parse_sylt(music_info_t *info,const uint8_t *data,size_t len){
    if(len<6){
        return ESP_ERR_INVALID_SIZE;
    }

    uint8_t enc=data[0];
    uint8_t timestamp_format=data[4];
    const uint8_t *p=data+6;
    size_t rem=len-6;

    char *desc=NULL;
    size_t desc_len=0;
    size_t consumed=0;
    if(!id3_decode(p,rem,enc,&desc,&desc_len,&consumed)){
        return ESP_ERR_NO_MEM;
    }
    free(desc);

    if(consumed>rem){
        consumed=rem;
    }
    p+=consumed;
    rem-=consumed;

    strbuf_t sb;
    sb_init(&sb);

    while(rem>0 && sb.ok){
        char *text=NULL;
        size_t text_len=0;
        size_t text_consumed=0;
        if(!id3_decode(p,rem,enc,&text,&text_len,&text_consumed)){
            sb_free(&sb);
            return ESP_ERR_NO_MEM;
        }
        if(text_consumed==0 || text_consumed>rem){
            free(text);
            break;
        }
        p+=text_consumed;
        rem-=text_consumed;

        if(rem<4){
            free(text);
            break;
        }

        uint32_t timestamp=id3_be32(p);
        p+=4;
        rem-=4;

        uint32_t ms;
        if(timestamp_format==2){
            ms=timestamp;
        }else{
            ms=(uint32_t)((float)timestamp*ID3_MPEG_FRAME_MS_44K);
        }

        for(char *q=text;*q!='\0';q++){
            if(*q=='\r' || *q=='\n'){
                *q=' ';
            }
        }

        char tsbuf[32];
        int n=snprintf(tsbuf,sizeof(tsbuf),"[%02u:%02u.%03u]",
                         (unsigned)(ms/60000u),
                         (unsigned)((ms/1000u) % 60u),
                         (unsigned)(ms % 1000u));
        if(n>0){
            sb_append(&sb,tsbuf,(size_t)n);
            sb_append(&sb,text,strlen(text));
            sb_append(&sb,"\n",1);
        }
        free(text);
    }

    if(!sb.ok){
        sb_free(&sb);
        return ESP_ERR_NO_MEM;
    }
    if(sb.len==0){
        sb_free(&sb);
        return ESP_ERR_NOT_FOUND;
    }

    esp_err_t err=id3_parser_lrc_parse(&info->lyrics,sb.buf);
    if(err==ESP_OK && info->lyrics.count>0){
        info->has_lyrics=true;
    }
    sb_free(&sb);
    return err;
}

static esp_err_t store_cover(music_info_t *info,const uint8_t *data,size_t len,
                             const char *mime,size_t mime_len,uint8_t picture_type){
    if(data==NULL || len==0 || len>ID3_MAX_FRAME_BYTES){
        return ESP_ERR_INVALID_SIZE;
    }

    if(info->cover.data!=NULL){
        if(info->cover.picture_type==3){
            return ESP_OK;
        }
        if(picture_type!=3){
            return ESP_OK;
        }
        free(info->cover.data);
        free(info->cover.mime);
        info->cover.data=NULL;
        info->cover.mime=NULL;
        info->cover.size=0;
    }

    uint8_t *copy=(uint8_t *)id3_alloc(len);
    if(copy==NULL){
        return ESP_ERR_NO_MEM;
    }
    memcpy(copy,data,len);

    char *mime_copy=id3_strndup(mime,mime_len);
    if(mime_copy==NULL){
        free(copy);
        return ESP_ERR_NO_MEM;
    }

    info->cover.data=copy;
    info->cover.size=len;
    info->cover.mime=mime_copy;
    info->cover.picture_type=picture_type;
    return ESP_OK;
}

static esp_err_t parse_apic(music_info_t *info,const uint8_t *data,size_t len){
    if(len<4){
        return ESP_ERR_INVALID_SIZE;
    }

    uint8_t enc=data[0];
    const uint8_t *p=data+1;
    size_t rem=len-1;

    const uint8_t *mime_end=(const uint8_t *)memchr(p,0x00,rem);
    if(mime_end==NULL){
        return ESP_ERR_INVALID_SIZE;
    }
    size_t mime_len=(size_t)(mime_end-p);
    if(mime_len==0 || mime_len>64){
        return ESP_ERR_INVALID_SIZE;
    }
    size_t off=mime_len+1;
    if(off>=rem){
        return ESP_ERR_INVALID_SIZE;
    }

    uint8_t picture_type=p[off];
    off++;

    char *desc=NULL;
    size_t desc_len=0;
    size_t consumed=0;
    if(!id3_decode(p+off,rem-off,enc,&desc,&desc_len,&consumed)){
        return ESP_ERR_NO_MEM;
    }
    free(desc);

    off+=consumed;
    if(off>=rem){
        return ESP_ERR_INVALID_SIZE;
    }

    return store_cover(info,p+off,rem-off,(const char *)p,mime_len,picture_type);
}

static esp_err_t parse_pic(music_info_t *info,const uint8_t *data,size_t len){
    if(len<6){
        return ESP_ERR_INVALID_SIZE;
    }

    uint8_t enc=data[0];
    char format[4];
    format[0]=(char)tolower(data[1]);
    format[1]=(char)tolower(data[2]);
    format[2]=(char)tolower(data[3]);
    format[3]='\0';

    uint8_t picture_type=data[4];
    const uint8_t *p=data+5;
    size_t rem=len-5;

    const char *mime="image/jpeg";
    if(memcmp(format,"png",3)==0){
        mime="image/png";
    }else if(memcmp(format,"bmp",3)==0){
        mime="image/bmp";
    }else if(memcmp(format,"gif",3)==0){
        mime="image/gif";
    }

    char *desc=NULL;
    size_t desc_len=0;
    size_t consumed=0;
    if(!id3_decode(p,rem,enc,&desc,&desc_len,&consumed)){
        return ESP_ERR_NO_MEM;
    }
    free(desc);

    if(consumed>rem){
        consumed=rem;
    }
    p+=consumed;
    rem-=consumed;

    if(rem==0){
        return ESP_ERR_INVALID_SIZE;
    }

    return store_cover(info,p,rem,mime,strlen(mime),picture_type);
}

static bool id3_frame_wanted(const char *id,uint32_t info_flags){
    if(info_flags & MUSIC_INFO_TAGS){
        if((strcmp(id,"TIT2")==0) || (strcmp(id,"TT2")==0) ||
           (strcmp(id,"TPE1")==0) || (strcmp(id,"TP1")==0) ||
           (strcmp(id,"TALB")==0) || (strcmp(id,"TAL")==0)){
            return true;
        }
    }
    if(info_flags & MUSIC_INFO_LYRICS){
        if((strcmp(id,"USLT")==0) || (strcmp(id,"ULT")==0) ||
           (strcmp(id,"SYLT")==0) || (strcmp(id,"SLT")==0) ||
           (strcmp(id,"TXXX")==0) || (strcmp(id,"TXX")==0)){
            return true;
        }
    }
    if(info_flags & MUSIC_INFO_COVER){
        if((strcmp(id,"APIC")==0) || (strcmp(id,"PIC")==0)){
            return true;
        }
    }
    return false;
}

static size_t id3_frame_limit(const char *id){
    if((strcmp(id,"APIC")==0) || (strcmp(id,"PIC")==0)){
        return ID3_MAX_FRAME_BYTES;
    }
    return ID3_MAX_TEXT_BYTES;
}

static void id3_process_frame(const char *id,const uint8_t *data,size_t len,
                              uint32_t info_flags,music_info_t *info){
    if((strcmp(id,"TIT2")==0) || (strcmp(id,"TT2")==0)){
        if((info_flags & MUSIC_INFO_TAGS) && info->title==NULL){
            info->title=id3_decode_text_frame(data,len);
        }
    }else if((strcmp(id,"TPE1")==0) || (strcmp(id,"TP1")==0)){
        if((info_flags & MUSIC_INFO_TAGS) && info->artist==NULL){
            info->artist=id3_decode_text_frame(data,len);
        }
    }else if((strcmp(id,"TALB")==0) || (strcmp(id,"TAL")==0)){
        if((info_flags & MUSIC_INFO_TAGS) && info->album==NULL){
            info->album=id3_decode_text_frame(data,len);
        }
    }else if((strcmp(id,"USLT")==0) || (strcmp(id,"ULT")==0)){
        if((info_flags & MUSIC_INFO_LYRICS) && !info->has_lyrics){
            parse_uslt(info,data,len);
        }
    }else if((strcmp(id,"SYLT")==0) || (strcmp(id,"SLT")==0)){
        if((info_flags & MUSIC_INFO_LYRICS) && !info->has_lyrics){
            parse_sylt(info,data,len);
        }
    }else if((strcmp(id,"TXXX")==0) || (strcmp(id,"TXX")==0)){
        if((info_flags & MUSIC_INFO_LYRICS) && !info->has_lyrics){
            parse_txxx(info,data,len);
        }
    }else if(strcmp(id,"APIC")==0){
        if(info_flags & MUSIC_INFO_COVER){
            parse_apic(info,data,len);
        }
    }else if(strcmp(id,"PIC")==0){
        if(info_flags & MUSIC_INFO_COVER){
            parse_pic(info,data,len);
        }
    }
}

static esp_err_t id3_parse_memory(uint8_t *body,size_t size,uint8_t version,
                                  uint8_t flags,uint32_t info_flags,music_info_t *info){
    if(version<4 && (flags & 0x80)){
        id3_deunsync_inplace(body,&size);
    }

    size_t off=0;
    if(version==3 && (flags & 0x40)){
        if(size<4){
            return ESP_ERR_INVALID_SIZE;
        }
        uint32_t ext=id3_be32(body);
        if(ext>size-4){
            return ESP_ERR_INVALID_SIZE;
        }
        off=4+ext;
    }else if(version==4 && (flags & 0x40)){
        if(size<4){
            return ESP_ERR_INVALID_SIZE;
        }
        uint32_t ext=id3_syncsafe32(body);
        if(ext>size){
            return ESP_ERR_INVALID_SIZE;
        }
        off=ext;
    }

    size_t header_len=(version==2) ? 6 : 10;
    while(off+header_len<=size){
        if(body[off]==0x00){
            break;
        }

        char id[5] ={0,0,0,0,0};
        uint32_t frame_size=0;
        uint8_t format_flags=0;
        size_t data_off=0;

        if(version==2){
            id[0]=(char)body[off];
            id[1]=(char)body[off+1];
            id[2]=(char)body[off+2];
            frame_size=id3_be24(body+off+3);
            data_off=off+6;
        }else{
            id[0]=(char)body[off];
            id[1]=(char)body[off+1];
            id[2]=(char)body[off+2];
            id[3]=(char)body[off+3];
            frame_size=(version==4) ? id3_syncsafe32(body+off+4)
                                        : id3_be32(body+off+4);
            format_flags=body[off+9];
            data_off=off+10;
        }

        if(frame_size==0 || frame_size>size-data_off){
            break;
        }

        uint8_t *fd=body+data_off;
        size_t fl=frame_size;
        size_t payload_off=0;
        bool skip=false;

        if(version==3){
            if(format_flags & 0x20){
                payload_off=1;
            }
            if(format_flags & 0xC0){
                skip=true;
            }
        }else if(version==4){
            if(format_flags & 0x40){
                payload_off=1;
            }
            if(format_flags & 0x0C){
                skip=true;
            }
        }

        if(!skip && payload_off<=fl){
            uint8_t *payload=fd+payload_off;
            size_t plen=fl-payload_off;

            if(version==4){
                bool unsync=(flags & 0x80) || ((format_flags & 0x02)!=0);
                if(unsync){
                    id3_deunsync_inplace(payload,&plen);
                }
                if((format_flags & 0x01) && plen>=4){
                    payload+=4;
                    plen-=4;
                }
            }

            if(id3_frame_wanted(id,info_flags)){
                id3_process_frame(id,payload,plen,info_flags,info);
            }
        }

        off=data_off+frame_size;
    }

    return ESP_OK;
}

static esp_err_t id3_parse_file_stream(FILE *fp,uint32_t tag_size,uint8_t version,
                                       uint8_t flags,uint32_t info_flags,
                                       music_info_t *info){
    size_t remaining=tag_size;

    if(version==3 && (flags & 0x40)){
        if(remaining<4){
            return ESP_ERR_INVALID_SIZE;
        }
        uint8_t extb[4];
        if(fread(extb,1,4,fp)!=4){
            return ESP_FAIL;
        }
        uint32_t ext=id3_be32(extb);
        if(ext>remaining-4){
            return ESP_ERR_INVALID_SIZE;
        }
        if(fseek(fp,(long)ext,SEEK_CUR)!=0){
            return ESP_FAIL;
        }
        remaining-=4+ext;
    }else if(version==4 && (flags & 0x40)){
        if(remaining<4){
            return ESP_ERR_INVALID_SIZE;
        }
        uint8_t extb[4];
        if(fread(extb,1,4,fp)!=4){
            return ESP_FAIL;
        }
        uint32_t ext=id3_syncsafe32(extb);
        if(ext>remaining){
            return ESP_ERR_INVALID_SIZE;
        }
        if(ext>4 && fseek(fp,(long)(ext-4),SEEK_CUR)!=0){
            return ESP_FAIL;
        }
        remaining-=ext;
    }

    size_t header_len=(version==2) ? 6 : 10;

    while(remaining>=header_len){
        uint8_t h[10] ={0};
        if(fread(h,1,header_len,fp)!=header_len){
            return ESP_FAIL;
        }

        char id[5] ={0,0,0,0,0};
        uint32_t frame_size=0;
        uint8_t format_flags=0;

        if(version==2){
            id[0]=(char)h[0];
            id[1]=(char)h[1];
            id[2]=(char)h[2];
            frame_size=id3_be24(h+3);
        }else{
            id[0]=(char)h[0];
            id[1]=(char)h[1];
            id[2]=(char)h[2];
            id[3]=(char)h[3];
            frame_size=(version==4) ? id3_syncsafe32(h+4) : id3_be32(h+4);
            format_flags=h[9];
        }

        if(id[0]==0){
            break;
        }
        if(frame_size==0 || frame_size>remaining-header_len){
            break;
        }

        size_t payload_off=0;
        bool skip=false;

        if(version==3){
            if(format_flags & 0x20){
                payload_off=1;
            }
            if(format_flags & 0xC0){
                skip=true;
            }
        }else if(version==4){
            if(format_flags & 0x40){
                payload_off=1;
            }
            if(format_flags & 0x0C){
                skip=true;
            }
        }

        bool wanted=id3_frame_wanted(id,info_flags);
        size_t limit=id3_frame_limit(id);

        if(!skip && wanted && payload_off<=frame_size && frame_size<=limit){
            uint8_t *data=(uint8_t *)id3_alloc(frame_size);
            if(data==NULL){
                if(fseek(fp,(long)frame_size,SEEK_CUR)!=0){
                    return ESP_FAIL;
                }
            }else{
                if(fread(data,1,frame_size,fp)!=frame_size){
                    free(data);
                    return ESP_FAIL;
                }

                uint8_t *payload=data+payload_off;
                size_t plen=frame_size-payload_off;

                if(version==4){
                    bool unsync=(flags & 0x80) || ((format_flags & 0x02)!=0);
                    if(unsync){
                        id3_deunsync_inplace(payload,&plen);
                    }
                    if((format_flags & 0x01) && plen>=4){
                        payload+=4;
                        plen-=4;
                    }
                }

                id3_process_frame(id,payload,plen,info_flags,info);
                free(data);
            }
        }else{
            if(fseek(fp,(long)frame_size,SEEK_CUR)!=0){
                return ESP_FAIL;
            }
        }

        remaining-=header_len+frame_size;
    }

    return ESP_OK;
}

static esp_err_t id3_parse_file(FILE *fp,uint32_t tag_size,uint8_t version,
                                uint8_t flags,uint32_t info_flags,music_info_t *info){
    if(tag_size>ID3_MAX_TAG_BYTES){
        return ESP_ERR_INVALID_SIZE;
    }

    if(version<4 && (flags & 0x80)){
        uint8_t *body=(uint8_t *)id3_alloc(tag_size);
        if(body==NULL){
            return ESP_ERR_NO_MEM;
        }
        if(fread(body,1,tag_size,fp)!=tag_size){
            free(body);
            return ESP_FAIL;
        }
        esp_err_t err=id3_parse_memory(body,tag_size,version,flags,info_flags,info);
        free(body);
        return err;
    }

    return id3_parse_file_stream(fp,tag_size,version,flags,info_flags,info);
}

static bool mpeg_find_frame(FILE *fp,long start,long end,long *frame_pos,
                            mpeg_header_t *hdr){
    uint8_t buf[4096];
    long pos=start;
    size_t keep=0;

    while(pos<end){
        size_t want=sizeof(buf)-keep;
        if(want>(size_t)(end-pos)){
            want=(size_t)(end-pos);
        }
        if(want==0){
            break;
        }

        if(fseek(fp,pos,SEEK_SET)!=0){
            return false;
        }
        size_t n=fread(buf+keep,1,want,fp);
        if(n==0){
            break;
        }

        size_t total=keep+n;
        long base=pos-(long)keep;
        for(size_t i=0; i+4<=total; i++){
            mpeg_header_t h;
            if(mpeg_parse_header(buf+i,&h)){
                *frame_pos=base+(long)i;
                *hdr=h;
                return true;
            }
        }

        keep=(total>=3) ? 3 : total;
        if(total>keep){
            memmove(buf,buf+total-keep,keep);
        }
        pos+=(long)n;
    }

    return false;
}

static bool mpeg_read_xing(FILE *fp,long frame_pos,const mpeg_header_t *hdr,
                           uint32_t *frames_out){
    long side_info;
    if(hdr->mpeg1){
        side_info=(hdr->channels==1) ? 17 : 32;
    }
    else{
        side_info=(hdr->channels==1) ? 9 : 17;
    }

    if(fseek(fp,frame_pos+4+side_info,SEEK_SET)!=0){
        return false;
    }

    uint8_t b[8];
    if(fread(b,1,8,fp)!=8){
        return false;
    }
    if(memcmp(b,"Xing",4)!=0 && memcmp(b,"Info",4)!=0){
        return false;
    }

    uint32_t flags=id3_be32(b+4);
    if((flags & 0x01)==0){
        return false;
    }
    if(fread(b,1,4,fp)!=4){
        return false;
    }
    *frames_out=id3_be32(b);
    return true;
}

static bool mpeg_read_vbri(FILE *fp,long frame_pos,uint32_t *frames_out){
    if(fseek(fp,frame_pos+36,SEEK_SET)!=0){
        return false;
    }
    uint8_t b[18];
    if(fread(b,1,18,fp)!=18){
        return false;
    }
    if(memcmp(b,"VBRI",4)!=0){
        return false;
    }
    *frames_out=id3_be32(b+14);
    return true;
}

static void id3_parse_mpeg_info(FILE *fp,long audio_start,long file_end,
                                music_info_t *info){
    if(audio_start>=file_end){
        return;
    }

    long frame_pos=0;
    mpeg_header_t hdr;
    if(!mpeg_find_frame(fp,audio_start,file_end,&frame_pos,&hdr)){
        return;
    }

    info->bitrate_bps=hdr.bitrate_bps;
    info->sample_rate=hdr.sample_rate;
    info->channels=hdr.channels;

    uint32_t frames=0;
    uint32_t duration_ms=0;

    if(mpeg_read_xing(fp,frame_pos,&hdr,&frames) && frames>0){
        duration_ms=(uint32_t)(((uint64_t)frames*hdr.samples_per_frame*1000u) /
                                 hdr.sample_rate);
    }else if(mpeg_read_vbri(fp,frame_pos,&frames) && frames>0){
        duration_ms=(uint32_t)(((uint64_t)frames*hdr.samples_per_frame*1000u) /
                                 hdr.sample_rate);
    }else{
        uint64_t audio_bytes=(uint64_t)(file_end-frame_pos);
        duration_ms=(uint32_t)((audio_bytes*8000u)/hdr.bitrate_bps);
    }

    info->duration_ms=duration_ms;
    ESP_LOGI(TAG,"mpeg: %u Hz,%u ch,%u bps,%u ms",
             (unsigned)info->sample_rate,(unsigned)info->channels,
             (unsigned)info->bitrate_bps,(unsigned)info->duration_ms);
}

static long id3_find_id3v1(FILE *fp,long file_size){
    if(file_size<128){
        return 0;
    }
    if(fseek(fp,file_size-128,SEEK_SET)!=0){
        return 0;
    }
    char tag[3];
    if(fread(tag,1,3,fp)!=3){
        return 0;
    }
    return (memcmp(tag,"TAG",3)==0) ? 128 : 0;
}

static bool music_info_has_data(const music_info_t *info){
    return info->has_lyrics || info->title!=NULL || info->artist!=NULL ||
           info->album!=NULL || info->duration_ms>0 || info->cover.data!=NULL;
}

static esp_err_t mp3_load_file(music_parser *self,const char *path,uint32_t info_flags,
                               music_info_t *info){
    (void)self;

    if(path==NULL || info==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    music_info_reset(info);

    FILE *fp=fopen(path,"rb");
    if(fp==NULL){
        return ESP_ERR_NOT_FOUND;
    }

    if(fseek(fp,0,SEEK_END)!=0){
        fclose(fp);
        return ESP_FAIL;
    }
    long file_size=ftell(fp);
    if(file_size<=0){
        fclose(fp);
        return ESP_ERR_INVALID_SIZE;
    }
    if(fseek(fp,0,SEEK_SET)!=0){
        fclose(fp);
        return ESP_FAIL;
    }

    uint8_t header[10];
    if(fread(header,1,sizeof(header),fp)!=sizeof(header)){
        fclose(fp);
        return ESP_ERR_NOT_FOUND;
    }

    esp_err_t id3_err=ESP_OK;
    long audio_start=0;

    if(header[0]=='I' && header[1]=='D' && header[2]=='3'){
        uint8_t version=header[3];
        uint8_t flags=header[5];
        uint32_t tag_size=id3_syncsafe32(header+6);

        if(version<2 || version>4){
            fclose(fp);
            return ESP_ERR_INVALID_SIZE;
        }
        if(tag_size>ID3_MAX_TAG_BYTES || (long)tag_size+10>file_size){
            fclose(fp);
            return ESP_ERR_INVALID_SIZE;
        }

        if(fseek(fp,10,SEEK_SET)!=0){
            fclose(fp);
            return ESP_FAIL;
        }

        id3_err=id3_parse_file(fp,tag_size,version,flags,info_flags,info);
        audio_start=10+(long)tag_size;
    }else{
        audio_start=0;
        if(fseek(fp,0,SEEK_SET)!=0){
            fclose(fp);
            return ESP_FAIL;
        }
    }

    long tail=id3_find_id3v1(fp,file_size);
    long file_end=file_size-tail;
    long audio_size=(file_end>audio_start) ? (file_end-audio_start) : 0;

    info->audio_offset=(uint32_t)audio_start;
    info->audio_size=(uint32_t)audio_size;

    if(audio_size>0 && (info_flags & (MUSIC_INFO_DURATION|MUSIC_INFO_AUDIO_RANGE))){
        id3_parse_mpeg_info(fp,audio_start,file_end,info);
    }

    fclose(fp);

    if(id3_err!=ESP_OK && id3_err!=ESP_ERR_NOT_FOUND){
        ESP_LOGW(TAG,"id3 parse: %s",esp_err_to_name(id3_err));
    }

    if(info->has_lyrics){
        ESP_LOGI(TAG,"lyrics: %u lines",(unsigned)info->lyrics.count);
    }
    if(info->album!=NULL){
        ESP_LOGI(TAG,"album: %s",info->album);
    }
    if(info->cover.data!=NULL){
        ESP_LOGI(TAG,"cover: %u bytes (%s)",(unsigned)info->cover.size,
                 info->cover.mime!=NULL ? info->cover.mime : "?");
    }

    return music_info_has_data(info) ? ESP_OK : ESP_ERR_NOT_FOUND;
}

static esp_err_t mp3_load_tag(music_parser *self,const uint8_t *tag,size_t tag_size,
                              uint32_t info_flags,music_info_t *info){
    (void)self;

    if(tag==NULL || info==NULL || tag_size<10){
        return ESP_ERR_INVALID_ARG;
    }
    if(tag[0]!='I' || tag[1]!='D' || tag[2]!='3'){
        return ESP_ERR_NOT_FOUND;
    }

    uint8_t version=tag[3];
    uint8_t flags=tag[5];
    uint32_t body_size=id3_syncsafe32(tag+6);

    if(version<2 || version>4){
        return ESP_ERR_INVALID_SIZE;
    }
    if(body_size>tag_size-10){
        body_size=(uint32_t)(tag_size-10);
    }
    if(body_size==0 || body_size>ID3_MAX_TAG_BYTES){
        return ESP_ERR_INVALID_SIZE;
    }

    music_info_reset(info);

    uint8_t *body=(uint8_t *)id3_alloc(body_size);
    if(body==NULL){
        return ESP_ERR_NO_MEM;
    }
    memcpy(body,tag+10,body_size);

    esp_err_t err=id3_parse_memory(body,body_size,version,flags,info_flags,info);
    free(body);

    if(err==ESP_OK && music_info_has_data(info)){
        return ESP_OK;
    }
    return (err!=ESP_OK) ? err : ESP_ERR_NOT_FOUND;
}

static esp_err_t mp3_load_memory(music_parser *self,const uint8_t *data,size_t size,
                                 uint32_t info_flags,music_info_t *info){
    (void)self;

    if(data==NULL || info==NULL || size<10){
        return ESP_ERR_INVALID_ARG;
    }

    music_info_reset(info);

    uint32_t audio_offset=0;
    esp_err_t id3_err=ESP_OK;

    if(data[0]=='I' && data[1]=='D' && data[2]=='3'){
        uint8_t version=data[3];
        uint8_t flags=data[5];
        uint32_t tag_size=id3_syncsafe32(data+6);

        if(version<2 || version>4){
            return ESP_ERR_INVALID_SIZE;
        }
        if(tag_size>ID3_MAX_TAG_BYTES || (size_t)tag_size+10>size){
            return ESP_ERR_INVALID_SIZE;
        }

        uint8_t *body=(uint8_t *)id3_alloc(tag_size);
        if(body==NULL){
            return ESP_ERR_NO_MEM;
        }
        memcpy(body,data+10,tag_size);
        id3_err=id3_parse_memory(body,tag_size,version,flags,info_flags,info);
        free(body);
        audio_offset=10+tag_size;
    }

    if(audio_offset>=size){
        return (id3_err==ESP_OK && music_info_has_data(info)) ? ESP_OK : ESP_ERR_NOT_FOUND;
    }

    uint32_t audio_size=(uint32_t)(size-audio_offset);
    if(audio_size>=128 && memcmp(data+size-128,"TAG",3)==0){
        audio_size-=128;
    }
    info->audio_offset=audio_offset;
    info->audio_size=audio_size;

    if(info_flags & (MUSIC_INFO_DURATION|MUSIC_INFO_AUDIO_RANGE)){
        mp3_index_t index;
        mp3_index_init(&index);
        esp_err_t idx_err=mp3_index_build(&index,data,size,audio_offset,audio_size);
        if(idx_err==ESP_OK){
            info->sample_rate=index.sample_rate;
            info->channels=index.channels;
            info->duration_ms=mp3_index_sample_to_ms(&index,index.total_samples);
            if(info->duration_ms>0){
                info->bitrate_bps=(uint32_t)(((uint64_t)audio_size*8000u) /
                                              info->duration_ms);
            }
        }
        mp3_index_free(&index);
    }

    if(info->has_lyrics){
        ESP_LOGI(TAG,"lyrics: %u lines",(unsigned)info->lyrics.count);
    }
    if(info->album!=NULL){
        ESP_LOGI(TAG,"album: %s",info->album);
    }
    if(info->cover.data!=NULL){
        ESP_LOGI(TAG,"cover: %u bytes (%s)",(unsigned)info->cover.size,
                 info->cover.mime!=NULL ? info->cover.mime : "?");
    }

    return music_info_has_data(info) ? ESP_OK : ESP_ERR_NOT_FOUND;
}

const music_parser_vtable_t mp3_parser_vtable ={
    .load_file=mp3_load_file,
    .load_memory=mp3_load_memory,
    .load_tag=mp3_load_tag
};
