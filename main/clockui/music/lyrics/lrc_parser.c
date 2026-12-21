#include "lrc_parser.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "clockui/ui_heap.h"

#include "esp_log.h"

static const char *TAG="LRC_PARSER";

typedef struct{
    char *buf;
    size_t len;
    size_t cap;
    bool ok;
} lrc_strbuf_t;

typedef struct{
    uint32_t time_ms;
    bool has_time;
    uint16_t char_index;
} lrc_mark_t;

static char *lrc_strndup(const char *s,size_t n){
    char *out=(char *)ui_malloc(n+1);
    if(out==NULL){
        return NULL;
    }
    memcpy(out,s,n);
    out[n]='\0';
    return out;
}

static void lrc_sb_init(lrc_strbuf_t *sb){
    sb->buf=NULL;
    sb->len=0;
    sb->cap=0;
    sb->ok=true;
}

static void lrc_sb_free(lrc_strbuf_t *sb){
    free(sb->buf);
    sb->buf=NULL;
    sb->len=0;
    sb->cap=0;
}

static void lrc_sb_reserve(lrc_strbuf_t *sb,size_t extra){
    if(!sb->ok){
        return;
    }
    if(sb->len+extra+1>sb->cap){
        size_t cap=(sb->cap==0) ? 128 : sb->cap;
        while(cap<sb->len+extra+1){
            cap*=2;
        }
        char *buf=(char *)ui_realloc(sb->buf,cap);
        if(buf==NULL){
            sb->ok=false;
            return;
        }
        sb->buf=buf;
        sb->cap=cap;
    }
}

static void lrc_sb_append(lrc_strbuf_t *sb,const char *s,size_t n){
    lrc_sb_reserve(sb,n);
    if(!sb->ok){
        return;
    }
    memcpy(sb->buf+sb->len,s,n);
    sb->len+=n;
    sb->buf[sb->len]='\0';
}

static char *lrc_trim_dup(const char *s,size_t len){
    while(len>0 && (s[0]==' ' || s[0]=='\t' || s[0]=='\r')){
        s++;
        len--;
    }
    while(len>0 && (s[len-1]==' ' || s[len-1]=='\t' || s[len-1]=='\r')){
        len--;
    }
    return lrc_strndup(s,len);
}

static size_t lrc_utf8_char_size(const char *s,size_t rem){
    unsigned char c=(unsigned char)s[0];
    size_t n=1;
    if(c>=0xF0 && c<0xF8){
        n=4;
    }else if(c>=0xE0){
        n=3;
    }else if(c>=0xC0){
        n=2;
    }
    if(n>rem){
        n=1;
    }
    return n;
}

//解析mm:ss.xxx时间标签
static bool lrc_parse_time_tag(const char *s,size_t len,uint32_t *out_ms){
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

//解析AWLRC词元<offset,dur>，返回相对行首的偏移
static bool lrc_parse_seg_tag(const char *s,size_t len,uint32_t *out_offset){
    size_t i=0;
    uint32_t offset=0;
    bool has_digit=false;

    while(i<len && isdigit((unsigned char)s[i])){
        offset=offset*10+(uint32_t)(s[i]-'0');
        i++;
        has_digit=true;
    }
    if(!has_digit || i>=len || s[i]!=','){
        return false;
    }
    i++;

    has_digit=false;
    while(i<len && isdigit((unsigned char)s[i])){
        i++;
        has_digit=true;
    }
    if(!has_digit || i!=len){
        return false;
    }

    *out_offset=offset;
    return true;
}

static bool lrc_mark_push(lrc_mark_t **marks,size_t *count,size_t *cap,
                          uint32_t time_ms,bool has_time,uint16_t char_index){
    if(*count>0 && (*marks)[*count-1].char_index==char_index){
        if(has_time || !(*marks)[*count-1].has_time){
            (*marks)[*count-1].time_ms=time_ms;
            (*marks)[*count-1].has_time=has_time;
        }
        return true;
    }

    if(*count>=*cap){
        size_t new_cap=(*cap==0) ? 32 : (*cap*2);
        lrc_mark_t *buf=(lrc_mark_t *)ui_realloc(*marks,new_cap*sizeof(lrc_mark_t));
        if(buf==NULL){
            return false;
        }
        *marks=buf;
        *cap=new_cap;
    }

    (*marks)[*count].time_ms=time_ms;
    (*marks)[*count].has_time=has_time;
    (*marks)[*count].char_index=char_index;
    (*count)++;
    return true;
}

static bool lrc_seg_push(lyrics_seg_t **segs,size_t *count,size_t *cap,
                         uint32_t start_ms,uint16_t char_index){
    if(*count>=*cap){
        size_t new_cap=(*cap==0) ? 16 : (*cap*2);
        lyrics_seg_t *buf=(lyrics_seg_t *)ui_realloc(*segs,new_cap*sizeof(lyrics_seg_t));
        if(buf==NULL){
            return false;
        }
        *segs=buf;
        *cap=new_cap;
    }

    (*segs)[*count].start_ms=start_ms;
    (*segs)[*count].char_index=char_index;
    (*count)++;
    return true;
}

static esp_err_t lrc_apply_segs(lyrics_line_t *line,const lrc_mark_t *marks,
                                size_t mark_count,uint32_t line_start,
                                uint32_t base_time,uint16_t char_count){
    if(line==NULL || marks==NULL || mark_count==0 || char_count==0){
        return ESP_OK;
    }

    bool has_inline=false;
    for(size_t i=0;i<mark_count;i++){
        if(marks[i].has_time){
            has_inline=true;
            break;
        }
    }
    if(!has_inline){
        return ESP_OK;
    }

    lyrics_seg_t *segs=(lyrics_seg_t *)ui_malloc(mark_count*sizeof(lyrics_seg_t));
    if(segs==NULL){
        return ESP_ERR_NO_MEM;
    }

    size_t n=0;
    for(size_t i=0;i<mark_count;i++){
        uint32_t start=line_start;
        if(marks[i].has_time){
            int64_t t=(int64_t)line_start+((int64_t)marks[i].time_ms-(int64_t)base_time);
            start=(t<(int64_t)line_start) ? line_start : (uint32_t)t;
        }
        if(n>0 && start<segs[n-1].start_ms){
            start=segs[n-1].start_ms;
        }
        segs[n].start_ms=start;
        segs[n].char_index=marks[i].char_index;
        n++;
    }

    line->segs=segs;
    line->seg_count=(uint16_t)n;
    line->char_count=char_count;
    return ESP_OK;
}

//同一时间戳的多行合并为原文+翻译
static void lrc_merge(lyrics_doc_t *doc){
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
            free(doc->lines[k].segs);
            doc->lines[k].segs=NULL;
            doc->lines[k].seg_count=0;
            if(extra==NULL){
                continue;
            }
            if(doc->lines[merged].translation==NULL){
                doc->lines[merged].translation=extra;
            }else{
                size_t a=strlen(doc->lines[merged].translation);
                size_t b=strlen(extra);
                char *both=(char *)ui_malloc(a+1+b+1);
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

static int lrc_base64_val(char c){
    if(c>='A' && c<='Z'){
        return c-'A';
    }
    if(c>='a' && c<='z'){
        return c-'a'+26;
    }
    if(c>='0' && c<='9'){
        return c-'0'+52;
    }
    if(c=='+'){
        return 62;
    }
    if(c=='/'){
        return 63;
    }
    return -1;
}

static bool lrc_base64_decode(const char *in,size_t len,uint8_t *out,size_t cap,
                              size_t *out_len){
    uint32_t acc=0;
    int bits=0;
    size_t o=0;

    for(size_t i=0;i<len;i++){
        char c=in[i];
        if(c=='='){
            break;
        }
        if(c==' ' || c=='\r' || c=='\n' || c=='\t'){
            continue;
        }
        int v=lrc_base64_val(c);
        if(v<0){
            return false;
        }
        acc=(acc << 6) | (uint32_t)v;
        bits+=6;
        if(bits>=8){
            bits-=8;
            if(o>=cap){
                return false;
            }
            out[o++]=(uint8_t)((acc >> bits) & 0xFF);
        }
    }

    *out_len=o;
    return true;
}

//解析AWLRC逐词payload：每行 [mm:ss.xxx]<offset,dur>文本<offset,dur>文本...
static esp_err_t lrc_parse_awlrc_text(lyrics_doc_t *doc,const char *text){
    const char *p=text;
    if((unsigned char)p[0]==0xEF && (unsigned char)p[1]==0xBB &&
       (unsigned char)p[2]==0xBF){
        p+=3;
    }

    while(*p!='\0'){
        const char *eol=strchr(p,'\n');
        if(eol==NULL){
            eol=p+strlen(p);
        }

        const char *t=p;
        uint32_t line_ms=0;
        bool timed=false;

        if(t<eol && *t=='['){
            const char *close=(const char *)memchr(t+1,']',(size_t)(eol-t-1));
            if(close!=NULL && lrc_parse_time_tag(t+1,(size_t)(close-t-1),&line_ms)){
                timed=true;
                t=close+1;
            }
        }

        if(timed){
            lrc_strbuf_t clean;
            lrc_sb_init(&clean);
            lyrics_seg_t *segs=NULL;
            size_t seg_count=0;
            size_t seg_cap=0;
            uint32_t char_index=0;
            bool ok=true;

            while(t<eol && ok){
                if(*t=='<'){
                    const char *close=(const char *)memchr(t+1,'>',(size_t)(eol-t-1));
                    if(close!=NULL){
                        uint32_t offset=0;
                        if(lrc_parse_seg_tag(t+1,(size_t)(close-t-1),&offset)){
                            uint16_t ci=(char_index>0xFFFFu) ? 0xFFFFu : (uint16_t)char_index;
                            ok=lrc_seg_push(&segs,&seg_count,&seg_cap,line_ms+offset,ci);
                            t=close+1;
                            continue;
                        }
                    }
                }

                size_t n=lrc_utf8_char_size(t,(size_t)(eol-t));
                lrc_sb_append(&clean,t,n);
                if(!clean.ok){
                    ok=false;
                    break;
                }
                if(char_index<0xFFFFu){
                    char_index++;
                }
                t+=n;
            }

            if(!ok){
                lrc_sb_free(&clean);
                free(segs);
                lyrics_doc_free(doc);
                return ESP_ERR_NO_MEM;
            }

            char *line_text=clean.buf;
            uint16_t char_count=(char_index>0xFFFFu) ? 0xFFFFu : (uint16_t)char_index;

            if(seg_count==0 || line_text==NULL){
                lrc_sb_free(&clean);
                free(segs);
            }else{
                clean.buf=NULL;
                lrc_sb_free(&clean);

                esp_err_t err=lyrics_doc_append(doc,line_ms,0,line_text,NULL);
                if(err!=ESP_OK){
                    free(line_text);
                    free(segs);
                    lyrics_doc_free(doc);
                    return err;
                }
                free(line_text);

                lyrics_line_t *line=&doc->lines[doc->count-1];
                line->segs=segs;
                line->seg_count=(uint16_t)seg_count;
                line->char_count=char_count;
            }
        }

        p=(*eol=='\n') ? eol+1 : eol;
    }

    if(doc->count==0){
        return ESP_ERR_NOT_FOUND;
    }

    lyrics_doc_sort(doc);
    lrc_merge(doc);
    lyrics_doc_finalize(doc);
    return ESP_OK;
}

//从[lrc:...]字段中取出AWLRC逐词payload并解析
static esp_err_t lrc_parse_awlrc(lyrics_doc_t *doc,const char *field){
    const char *open=field;
    const char *close=strchr(open+1,']');
    if(close==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    const char *inner=open+1;
    size_t inner_len=(size_t)(close-inner);

    const char *b64=NULL;
    size_t b64_len=0;

    for(size_t i=0;i+7<=inner_len;i++){
        if(memcmp(inner+i,",awlrc:",7)==0){
            b64=inner+i+7;
            b64_len=(size_t)(close-b64);
            break;
        }
    }
    if(b64==NULL && inner_len>6 && memcmp(inner,"awlrc:",6)==0){
        b64=inner+6;
        b64_len=inner_len-6;
    }
    if(b64==NULL || b64_len==0){
        return ESP_ERR_NOT_FOUND;
    }
    //带lrc:前缀的是普通LRC，不是逐词payload
    if(b64_len>=4 && memcmp(b64,"lrc:",4)==0){
        return ESP_ERR_NOT_FOUND;
    }

    size_t cap=(b64_len/4+1)*3;
    uint8_t *buf=(uint8_t *)ui_malloc(cap+1);
    if(buf==NULL){
        return ESP_ERR_NO_MEM;
    }

    size_t out_len=0;
    if(!lrc_base64_decode(b64,b64_len,buf,cap,&out_len) || out_len==0){
        free(buf);
        return ESP_FAIL;
    }
    buf[out_len]='\0';

    esp_err_t err=lrc_parse_awlrc_text(doc,(const char *)buf);
    free(buf);
    return err;
}

static esp_err_t lrc_parse_lines(lyrics_doc_t *doc,const char *lrc_utf8){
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
            if(lrc_parse_time_tag(q+1,tag_len,&t_ms)){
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

        char *raw=lrc_trim_dup(q,(size_t)(eol-q));
        if(raw==NULL){
            lyrics_doc_free(doc);
            return ESP_ERR_NO_MEM;
        }

        lrc_strbuf_t clean;
        lrc_sb_init(&clean);

        lrc_mark_t *marks=NULL;
        size_t mark_count=0;
        size_t mark_cap=0;
        uint32_t char_index=0;
        bool ok=lrc_mark_push(&marks,&mark_count,&mark_cap,0,false,0);

        size_t raw_len=strlen(raw);
        size_t ri=0;
        while(ok && ri<raw_len){
            if(raw[ri]=='<'){
                const char *close=(const char *)memchr(raw+ri+1,'>',raw_len-ri-1);
                if(close!=NULL){
                    size_t tag_len=(size_t)(close-(raw+ri+1));
                    uint32_t t_ms=0;
                    if(lrc_parse_time_tag(raw+ri+1,tag_len,&t_ms)){
                        uint16_t ci=(char_index>0xFFFFu) ? 0xFFFFu : (uint16_t)char_index;
                        ok=lrc_mark_push(&marks,&mark_count,&mark_cap,t_ms,true,ci);
                        ri=(size_t)(close-raw)+1;
                        continue;
                    }
                }
            }

            size_t n=lrc_utf8_char_size(raw+ri,raw_len-ri);
            lrc_sb_append(&clean,raw+ri,n);
            if(!clean.ok){
                ok=false;
                break;
            }
            if(char_index<0xFFFFu){
                char_index++;
            }
            ri+=n;
        }

        free(raw);

        if(!ok){
            lrc_sb_free(&clean);
            free(marks);
            lyrics_doc_free(doc);
            return ESP_ERR_NO_MEM;
        }

        char *text=clean.buf;
        clean.buf=NULL;
        lrc_sb_free(&clean);

        uint16_t char_count=(char_index>0xFFFFu) ? 0xFFFFu : (uint16_t)char_index;

        for(int i=0;i<time_count;i++){
            esp_err_t err=lyrics_doc_append(doc,times[i],0,text,NULL);
            if(err!=ESP_OK){
                free(text);
                free(marks);
                lyrics_doc_free(doc);
                return err;
            }
            if(char_count>0){
                lyrics_line_t *line=&doc->lines[doc->count-1];
                err=lrc_apply_segs(line,marks,mark_count,times[i],times[0],char_count);
                if(err!=ESP_OK){
                    free(text);
                    free(marks);
                    lyrics_doc_free(doc);
                    return err;
                }
            }
        }
        free(text);
        free(marks);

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
            if(doc->lines[i].segs!=NULL){
                for(size_t k=0;k<doc->lines[i].seg_count;k++){
                    int64_t sv=(int64_t)doc->lines[i].segs[k].start_ms+offset_ms;
                    doc->lines[i].segs[k].start_ms=(sv<0) ? 0 : (uint32_t)sv;
                }
            }
        }
    }

    lyrics_doc_sort(doc);
    lrc_merge(doc);
    lyrics_doc_finalize(doc);
    return ESP_OK;
}

static void lrc_attach_translations(lyrics_doc_t *doc,const char *text){
    if(doc==NULL || text==NULL || doc->count==0){
        return;
    }

    lyrics_doc_t temp;
    lyrics_doc_init(&temp);
    if(lrc_parse_lines(&temp,text)!=ESP_OK || temp.count==0){
        lyrics_doc_free(&temp);
        return;
    }

    //行数一致时按顺序对齐（最稳，不受offset影响）
    if(temp.count==doc->count){
        for(size_t i=0;i<doc->count;i++){
            const char *tr=temp.lines[i].translation;
            if(tr==NULL || tr[0]=='\0' || doc->lines[i].translation!=NULL){
                continue;
            }
            doc->lines[i].translation=lrc_strndup(tr,strlen(tr));
        }
    }else{
        for(size_t i=0;i<temp.count;i++){
            const char *tr=temp.lines[i].translation;
            if(tr==NULL || tr[0]=='\0'){
                continue;
            }
            for(size_t k=0;k<doc->count;k++){
                if(doc->lines[k].start_ms==temp.lines[i].start_ms){
                    if(doc->lines[k].translation==NULL){
                        doc->lines[k].translation=lrc_strndup(tr,strlen(tr));
                    }
                    break;
                }
            }
        }
    }

    lyrics_doc_free(&temp);
}

esp_err_t lrc_parse(lyrics_doc_t *doc,const char *lrc_utf8){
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

    //AWLRC只提供原文逐词时间，翻译仍从普通LRC同时间戳第二行补全
    const char *aw=strstr(p,"[awlrc:");
    if(aw!=NULL){
        if(lrc_parse_awlrc(doc,aw)==ESP_OK && doc->count>0){
            lrc_attach_translations(doc,p);
            ESP_LOGI(TAG,"歌词格式: 增强型(AWLRC,逐词), 共 %u 行",(unsigned)doc->count);
            return ESP_OK;
        }
        lyrics_doc_free(doc);
        lyrics_doc_init(doc);
    }

    esp_err_t err=lrc_parse_lines(doc,p);
    if(err!=ESP_OK){
        return err;
    }

    bool word_level=false;
    for(size_t i=0;i<doc->count;i++){
        if(doc->lines[i].segs!=NULL && doc->lines[i].seg_count>0){
            word_level=true;
            break;
        }
    }
    ESP_LOGI(TAG,"歌词格式: %s, 共 %u 行",
             word_level ? "增强型(A2,逐词)" : "普通(逐行)",
             (unsigned)doc->count);
    return ESP_OK;
}

esp_err_t lrc_parse_plain(lyrics_doc_t *doc,const char *text,uint32_t line_ms){
    if(doc==NULL || text==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    if(line_ms==0){
        line_ms=LRC_UNSYNCED_LINE_MS;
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

        char *line=lrc_trim_dup(p,(size_t)(eol-p));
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

esp_err_t lrc_parse_auto(lyrics_doc_t *doc,const char *utf8_text,uint32_t line_ms){
    if(doc==NULL || utf8_text==NULL){
        return ESP_ERR_INVALID_ARG;
    }
    if(line_ms==0){
        line_ms=LRC_UNSYNCED_LINE_MS;
    }

    esp_err_t err=lrc_parse(doc,utf8_text);
    if(err==ESP_OK && doc->count>0){
        return ESP_OK;
    }

    lyrics_doc_free(doc);
    lyrics_doc_init(doc);
    return lrc_parse_plain(doc,utf8_text,line_ms);
}

esp_err_t lrc_load_file(lyrics_doc_t *doc,const char *path){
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
    if(size<=0 || size>(long)LRC_MAX_BYTES){
        fclose(fp);
        return ESP_ERR_INVALID_SIZE;
    }
    if(fseek(fp,0,SEEK_SET)!=0){
        fclose(fp);
        return ESP_FAIL;
    }

    char *buf=(char *)ui_malloc((size_t)size+1);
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

    esp_err_t err=lrc_parse(doc,buf);
    free(buf);
    return err;
}

void lrc_sidecar_path(char *out,size_t cap,const char *media_path){
    if(out==NULL || cap==0){
        return;
    }
    out[0]='\0';
    if(media_path==NULL){
        return;
    }

    size_t len=strlen(media_path);
    size_t slash=0;
    for(size_t i=0;i<len;i++){
        if(media_path[i]=='/' || media_path[i]=='\\'){
            slash=i+1;
        }
    }

    size_t dot=0;
    for(size_t i=slash;i<len;i++){
        if(media_path[i]=='.'){
            dot=i;
        }
    }

    size_t base=(dot>slash) ? dot : len;
    if(base+4>=cap){
        return;
    }

    memcpy(out,media_path,base);
    memcpy(out+base,".lrc",4);
    out[base+4]='\0';
}

esp_err_t lrc_load_sidecar(lyrics_doc_t *doc,const char *media_path){
    if(doc==NULL || media_path==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    char lrc_path[640];
    lrc_sidecar_path(lrc_path,sizeof(lrc_path),media_path);
    if(lrc_path[0]=='\0'){
        return ESP_ERR_INVALID_ARG;
    }

    return lrc_load_file(doc,lrc_path);
}
