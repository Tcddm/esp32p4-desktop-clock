#include "notify.h"

#include <stdbool.h>
#include <string.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "esp_log.h"
#include "net/net_time.h"

#define NOTIFY_MAX 16

static const char *TAG="NOTIFY";

typedef struct{
    notify_msg_t items[NOTIFY_MAX]; //旧→新
    uint8_t count;
    uint32_t next_id;
    volatile uint32_t version;
    SemaphoreHandle_t lock;
} notify_ctx_t;

static notify_ctx_t ctx={0};

void notify_init(void){
    if(ctx.lock!=NULL){
        return;
    }
    ctx.lock=xSemaphoreCreateMutex();
    if(ctx.lock==NULL){
        ESP_LOGE(TAG,"创建锁失败");
        return;
    }
    ctx.count=0;
    ctx.next_id=1;
    ctx.version=0;
    ESP_LOGI(TAG,"通知系统初始化 max=%d",NOTIFY_MAX);
}

static void notify_remove_at(int idx){
    if(idx<0 || idx>=ctx.count){
        return;
    }
    if(idx<ctx.count-1){
        memmove(&ctx.items[idx],&ctx.items[idx+1],
                (ctx.count-1-idx)*sizeof(notify_msg_t));
    }
    ctx.count--;
}

static int notify_find_key(uint8_t src,const char *key){
    if(key==NULL || key[0]=='\0'){
        return -1;
    }
    for(int i=0;i<ctx.count;i++){
        if(ctx.items[i].src==src &&
           strncmp(ctx.items[i].key,key,sizeof(ctx.items[i].key))==0){
            return i;
        }
    }
    return -1;
}

static int notify_find_id(uint32_t id){
    for(int i=0;i<ctx.count;i++){
        if(ctx.items[i].id==id){
            return i;
        }
    }
    return -1;
}

static int notify_pick_victim(uint8_t incoming_prio){
    int best=-1;
    for(int i=0;i<ctx.count;i++){
        if(ctx.items[i].prio==NOTIFY_PRIO_CRIT){
            continue;
        }
        //数组旧→新，同优先级保留先找到的（更旧）
        if(best<0 || ctx.items[i].prio<ctx.items[best].prio){
            best=i;
        }
    }
    if(best<0){
        //全是CRIT
        if(incoming_prio!=NOTIFY_PRIO_CRIT){
            return -1; //丢弃新消息
        }
        return 0; //淘汰最旧的CRIT
    }
    if(incoming_prio<ctx.items[best].prio){
        return -1; //新消息优先级太低，丢弃新消息
    }
    return best;
}

static uint32_t notify_purge_expired(uint32_t now){
    if(now==0){
        return 0; //未校时不判TTL
    }
    uint32_t removed=0;
    for(int i=0;i<ctx.count;){
        uint32_t end=ctx.items[i].ts+ctx.items[i].ttl_s;
        if(ctx.items[i].ttl_s>0 && ctx.items[i].ts>0 && now>=end){
            notify_remove_at(i);
            removed++;
        }else{
            i++;
        }
    }
    if(removed>0){
        ctx.version++;
    }
    return removed;
}

static bool notify_same_content(const notify_msg_t *a,const notify_msg_t *b){
    return a->prio==b->prio &&
           a->ttl_s==b->ttl_s &&
           strncmp(a->title,b->title,sizeof(a->title))==0 &&
           strncmp(a->body,b->body,sizeof(a->body))==0;
}

uint32_t notify_push(const notify_msg_t *msg){
    if(msg==NULL){
        return 0;
    }
    if(ctx.lock==NULL){
        ESP_LOGE(TAG,"通知服务未初始化");
        return 0;
    }

    xSemaphoreTake(ctx.lock,portMAX_DELAY);

    uint32_t now=net_time_synced() ? (uint32_t)time(NULL) : 0;
    uint32_t purged=notify_purge_expired(now);

    notify_msg_t m=*msg;
    m.ts=now;
    m.flags&=~NOTIFY_FLAG_READ; //新/更新=未读

    uint32_t out_id=0;
    uint32_t victim_id=0;
    int action=0; //0新建 1更新 2忽略 3丢弃

    int index=notify_find_key(m.src,m.key);
    if(index>=0){
        notify_msg_t *old=&ctx.items[index];
        bool same=notify_same_content(&m,old);
        bool was_read=(old->flags&NOTIFY_FLAG_READ)!=0;
        if(same && !was_read){
            out_id=old->id;
            action=2;
        }else{
            out_id=old->id;
            notify_remove_at(index);
            m.id=out_id;
            ctx.items[ctx.count++]=m;
            ctx.version++;
            action=1;
        }
    }else{
        if(ctx.count>=NOTIFY_MAX){
            int victim=notify_pick_victim(m.prio);
            if(victim<0){
                action=3;
            }else{
                victim_id=ctx.items[victim].id;
                notify_remove_at(victim);
                m.id=ctx.next_id++;
                ctx.items[ctx.count++]=m;
                ctx.version++;
                out_id=m.id;
                action=0;
            }
        }else{
            m.id=ctx.next_id++;
            ctx.items[ctx.count++]=m;
            ctx.version++;
            out_id=m.id;
            action=0;
        }
    }

    uint8_t count_now=ctx.count;
    xSemaphoreGive(ctx.lock);

    if(purged>0){
        ESP_LOGD(TAG,"过期清理 %u 条",(unsigned)purged);
    }
    if(action==2){
        ESP_LOGD(TAG,"忽略重复 src=%u key=%.15s id=%u",
                 (unsigned)m.src,m.key,(unsigned)out_id);
    }else if(action==3){
        ESP_LOGW(TAG,"丢弃 src=%u prio=%u key=%.15s 队列=%u",
                 (unsigned)m.src,(unsigned)m.prio,m.key,(unsigned)count_now);
    }else if(action==1){
        ESP_LOGI(TAG,"更新 id=%u src=%u prio=%u key=%.15s",
                 (unsigned)out_id,(unsigned)m.src,(unsigned)m.prio,m.key);
    }else{
        if(victim_id!=0){
            ESP_LOGI(TAG,"淘汰 id=%u -> 新增 id=%u src=%u prio=%u key=%.15s",
                     (unsigned)victim_id,(unsigned)out_id,
                     (unsigned)m.src,(unsigned)m.prio,m.key);
        }else{
            ESP_LOGI(TAG,"新增 id=%u src=%u prio=%u key=%.15s",
                     (unsigned)out_id,(unsigned)m.src,(unsigned)m.prio,m.key);
        }
    }
    return out_id;
}

uint32_t notify_post(uint8_t src,uint8_t prio,uint16_t ttl,
                     const char *key,const char *title,const char *body){
    notify_msg_t m={0};
    m.src=src;
    m.prio=prio;
    m.ttl_s=ttl;
    if(key){
        strlcpy(m.key,key,sizeof(m.key));
    }
    if(title){
        strlcpy(m.title,title,sizeof(m.title));
    }
    if(body){
        strlcpy(m.body,body,sizeof(m.body));
    }
    return notify_push(&m);
}

bool notify_mark_read(uint32_t id){
    if(ctx.lock==NULL){
        return false;
    }
    bool changed=false;

    xSemaphoreTake(ctx.lock,portMAX_DELAY);
    int idx=notify_find_id(id);
    if(idx>=0 && (ctx.items[idx].flags&NOTIFY_FLAG_READ)==0){
        ctx.items[idx].flags|=NOTIFY_FLAG_READ;
        ctx.version++;
        changed=true;
    }
    xSemaphoreGive(ctx.lock);

    if(changed){
        ESP_LOGI(TAG,"已读 id=%u",(unsigned)id);
    }
    return changed;
}

bool notify_dismiss(uint32_t id){
    if(ctx.lock==NULL){
        return false;
    }
    bool ok=false;

    xSemaphoreTake(ctx.lock,portMAX_DELAY);
    int idx=notify_find_id(id);
    if(idx>=0){
        notify_remove_at(idx);
        ctx.version++;
        ok=true;
    }
    xSemaphoreGive(ctx.lock);

    if(ok){
        ESP_LOGI(TAG,"删除 id=%u",(unsigned)id);
    }
    return ok;
}

void notify_clear(void){
    if(ctx.lock==NULL){
        return;
    }
    uint8_t n=0;

    xSemaphoreTake(ctx.lock,portMAX_DELAY);
    n=ctx.count;
    if(n>0){
        ctx.count=0;
        ctx.version++;
    }
    xSemaphoreGive(ctx.lock);

    if(n>0){
        ESP_LOGI(TAG,"清空 %u 条",(unsigned)n);
    }
}

void notify_tick(void){
    if(ctx.lock==NULL){
        return;
    }
    uint32_t purged=0;

    xSemaphoreTake(ctx.lock,portMAX_DELAY);
    uint32_t now=net_time_synced() ? (uint32_t)time(NULL) : 0;
    purged=notify_purge_expired(now);
    xSemaphoreGive(ctx.lock);

    if(purged>0){
        ESP_LOGD(TAG,"过期清理 %u 条",(unsigned)purged);
    }
}

uint32_t notify_unread(void){
    if(ctx.lock==NULL){
        return 0;
    }
    uint32_t n=0;

    xSemaphoreTake(ctx.lock,portMAX_DELAY);
    for(int i=0;i<ctx.count;i++){
        if((ctx.items[i].flags&NOTIFY_FLAG_READ)==0){
            n++;
        }
    }
    xSemaphoreGive(ctx.lock);
    return n;
}

size_t notify_snapshot(notify_msg_t *out,size_t max){
    if(out==NULL || max==0 || ctx.lock==NULL){
        return 0;
    }
    xSemaphoreTake(ctx.lock,portMAX_DELAY);
    size_t n=ctx.count<max ? ctx.count : max;
    for(size_t i=0;i<n;i++){
        out[i]=ctx.items[ctx.count-1-i]; //新→旧
    }
    xSemaphoreGive(ctx.lock);
    return n;
}

uint32_t notify_version(void){
    return ctx.version;
}
