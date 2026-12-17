#include "net_wifi.h"

#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "string.h"
#include "lwip/ip4_addr.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "notify/notify.h"

static const char *TAG="NET_WIFI";

static SemaphoreHandle_t g_sta_start_sem;

#define NET_SCAN_MAX 15
#define NET_SCAN_TIMEOUT 30000
#define NET_CONN_TIMEOUT 10000
#define NET_CONN_MAX_RETRY 5
#define NET_CONN_AUTH_RETRY 2
#define NET_CONN_AUTH_RETRY_MS 2000
#define NET_DHCP_TIMEOUT 5000

#define NET_NAMESPACE "net"
#define NET_CRED_VERSION 1
#define NET_SSID_MAX 32
#define NET_PASS_MAX 64

typedef struct{
    uint8_t ver;
    uint8_t ssid_len;
    uint8_t pass_len;
    uint8_t auto_connect;
    char ssid[NET_SSID_MAX+1];
    char pass[NET_PASS_MAX+1];
} net_cred_t;

static portMUX_TYPE g_lock=portMUX_INITIALIZER_UNLOCKED;
static net_scan_state_t g_state=NET_SCAN_IDLE;
static net_wifi_ap_t g_aps[NET_SCAN_MAX];
static size_t g_ap_n;
static bool g_has_new;
static esp_timer_handle_t g_timeout;

static net_conn_state_t g_conn=NET_CONN_OFF;
static bool g_conn_dirty=false;
static bool g_user_disconnect=false;
static uint8_t g_retry=0;
static bool g_have_target;
static char g_ip[16]="";
static char g_cur_ssid[33]="";
static esp_timer_handle_t g_retry_timer=NULL; 

static esp_timer_handle_t g_dhcp_timer;

static net_cred_t g_cred;
static bool g_cred_valid;
static char g_pending_ssid[NET_SSID_MAX+1];
static char g_pending_pwd[NET_PASS_MAX+1];
static bool g_pending_save;

static inline void set_conn_state(net_conn_state_t state){
    portENTER_CRITICAL(&g_lock);
    g_conn=state;
    g_conn_dirty=true;
    portEXIT_CRITICAL(&g_lock);
}

static inline net_conn_state_t get_conn_state(void){
    portENTER_CRITICAL(&g_lock);
    net_conn_state_t state=g_conn;
    portEXIT_CRITICAL(&g_lock);
    return state;
}

static void scan_finish(net_scan_state_t state,const net_wifi_ap_t *aps,size_t n){
    if(g_timeout){
        esp_timer_stop(g_timeout);
    }
    portENTER_CRITICAL(&g_lock);
    g_state=state;
    if(aps!=NULL && n>0){
        memcpy(g_aps,aps,n*sizeof(*aps));
        g_ap_n=n;
    }else{
        g_ap_n=0;
    }
    g_has_new=true;
    portEXIT_CRITICAL(&g_lock);
}

static inline void wifi_event_handle_scan_done(void){
    uint16_t num=0;
    esp_wifi_scan_get_ap_num(&num);
    if(num==0){
        scan_finish(NET_SCAN_DONE,NULL,0);
        return;
    }
    if(num>=NET_SCAN_MAX){
        num=NET_SCAN_MAX;
    }
    wifi_ap_record_t *recs=calloc(num,sizeof(wifi_ap_record_t));
    if(!recs){
        scan_finish(NET_SCAN_FAILED,NULL,0);
        return;
    }

    uint16_t got=num;
    if(esp_wifi_scan_get_ap_records(&got,recs)!=ESP_OK){
        free(recs);
        scan_finish(NET_SCAN_FAILED,NULL,0);
        return;
    }

    net_wifi_ap_t aps[NET_SCAN_MAX];
    uint16_t n=0;
    for(uint16_t i=0;i<got && n<NET_SCAN_MAX;i++){
        const wifi_ap_record_t *r=&recs[i];
        bool has=false;
        for(uint16_t a=0;a<n;a++){
            if(strncmp(aps[a].ssid,(const char*)r->ssid,sizeof(aps[0].ssid))==0){
                has=true;
                break;
            }
        }
        if(has){
            continue;
        }

        net_wifi_ap_t *ap=&aps[n++];
        memset(ap,0,sizeof(*ap));
        strlcpy(ap->ssid,(const char*)r->ssid,sizeof(ap->ssid));
        ap->rssi=r->rssi;
        ap->channel=r->primary;
        ap->secure=(r->authmode!=WIFI_AUTH_OPEN);
        ap->authmode=(uint8_t)r->authmode;
    }

    free(recs);
    scan_finish(NET_SCAN_DONE,aps,n);
}

static const char *wifi_reason_text(int reason){
    if(reason==WIFI_REASON_NO_AP_FOUND){
        return "找不到AP";
    }
    if(reason==WIFI_REASON_AUTH_FAIL){
        return "认证失败";
    }
    if(reason==WIFI_REASON_ASSOC_FAIL){
        return "关联失败";
    }
    if(reason==WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT){
        return "密码错误/握手超时";
    }
    if(reason==WIFI_REASON_HANDSHAKE_TIMEOUT){
        return "握手超时";
    }
    if(reason==WIFI_REASON_BEACON_TIMEOUT){
        return "连接超时";
    }
    if(reason==WIFI_REASON_CONNECTION_FAIL){
        return "连接失败";
    }
    if(reason==WIFI_REASON_AUTH_EXPIRE){
        return "认证超时";
    }
    if(reason==WIFI_REASON_ASSOC_LEAVE){
        return "已断开";
    }
    return NULL;
}

static void wifi_notify_fail(int reason){
    char body[96];
    const char *r=wifi_reason_text(reason);
    const char *ssid=(g_cur_ssid[0]!='\0') ? g_cur_ssid : "WiFi";
    if(r!=NULL){
        snprintf(body,sizeof(body),"%s: %s",ssid,r);
    }else{
        snprintf(body,sizeof(body),"%s: reason=%d",ssid,reason);
    }
    notify_post(NOTIFY_SRC_WIFI,NOTIFY_PRIO_HIGH,0,"wifi","WiFi连接失败",body);
}

static void wifi_event_cb(void *arg,esp_event_base_t base,
                          int32_t id,void *data){
    if(base==WIFI_EVENT){
        if(id==WIFI_EVENT_STA_START){
            set_conn_state(NET_CONN_READY);
            if(g_sta_start_sem!=NULL){
                xSemaphoreGive(g_sta_start_sem);
            }
        }
        if(id==WIFI_EVENT_SCAN_DONE){
            esp_timer_stop(g_timeout);
            wifi_event_handle_scan_done();
        }
        if(id==WIFI_EVENT_STA_CONNECTED){
            set_conn_state(NET_CONN_WAIT_IP);
            esp_timer_stop(g_dhcp_timer);
            esp_timer_start_once(g_dhcp_timer,(uint64_t)NET_DHCP_TIMEOUT*1000);
        }
        if(id==WIFI_EVENT_STA_DISCONNECTED){
            wifi_event_sta_disconnected_t *dis=data;
            if(!g_user_disconnect){
                ESP_LOGW(TAG,"WiFi断开 reason=%d",dis->reason);
            }
            set_conn_state(NET_CONN_FAILED);
            esp_timer_stop(g_dhcp_timer);
            if(!g_user_disconnect && g_have_target){
                bool final_fail=false;
                if(dis->reason==WIFI_REASON_AUTH_FAIL ||
                    dis->reason==WIFI_REASON_ASSOC_FAIL){
                    if(g_retry<NET_CONN_AUTH_RETRY){
                        g_retry++;
                        ESP_LOGI(TAG,"认证/关联失败，重试 %u/%u",(unsigned)g_retry,(unsigned)NET_CONN_AUTH_RETRY);
                        esp_timer_start_once(g_retry_timer,(uint64_t)NET_CONN_AUTH_RETRY_MS*1000);
                    }else{
                        ESP_LOGW(TAG,"认证失败，停止重试");
                        g_retry=NET_CONN_MAX_RETRY;
                        final_fail=true;
                    }
                }else if(dis->reason==WIFI_REASON_NO_AP_FOUND){
                    g_retry=NET_CONN_MAX_RETRY;
                    final_fail=true;
                }else if(g_retry<NET_CONN_MAX_RETRY){
                    g_retry++;
                    esp_timer_start_once(g_retry_timer,(uint64_t)NET_CONN_TIMEOUT*1000);
                }else{
                    final_fail=true;
                }
                if(final_fail){
                    wifi_notify_fail(dis->reason);
                }
            }
        }
    }    
    
    if(base==IP_EVENT && id==IP_EVENT_STA_GOT_IP){
        ip_event_got_ip_t *event=data;
        const esp_netif_ip_info_t *ip_info=&event->ip_info;
        snprintf(g_ip,sizeof(g_ip),IPSTR,IP2STR(&ip_info->ip));
        esp_timer_stop(g_dhcp_timer);
        set_conn_state(NET_CONN_CONNECTED);
        g_retry=0;

        char notify_body[96];
        if(g_cur_ssid[0]!='\0'){
            snprintf(notify_body,sizeof(notify_body),"%s %s",g_cur_ssid,g_ip);
        }else{
            snprintf(notify_body,sizeof(notify_body),"%s",g_ip);
        }
        notify_post(NOTIFY_SRC_WIFI,NOTIFY_PRIO_NORMAL,0,"wifi","WiFi已连接",notify_body);

        char ssid_copy[NET_SSID_MAX+1];
        char pwd_copy[NET_PASS_MAX+1];
        bool do_save=false;
        portENTER_CRITICAL(&g_lock);
        if(g_pending_save){
            memcpy(ssid_copy,g_pending_ssid,sizeof(ssid_copy));
            memcpy(pwd_copy,g_pending_pwd,sizeof(pwd_copy));
            g_pending_save=false;
            do_save=true;
        }
        portEXIT_CRITICAL(&g_lock);

        if(do_save){
            bool same=(g_cred_valid &&
                       strcmp(g_cred.ssid,ssid_copy)==0 &&
                       strcmp(g_cred.pass,pwd_copy)==0);
            if(same){
                ESP_LOGI(TAG,"WiFi凭证未变: %s",ssid_copy);
            }else{
                esp_err_t save_err=net_wifi_cred_save(ssid_copy,pwd_copy,true);
                if(save_err!=ESP_OK){
                    ESP_LOGW(TAG,"保存WiFi凭证失败: %s",esp_err_to_name(save_err));
                }else{
                    ESP_LOGI(TAG,"已保存WiFi: %s pwd_len=%u",ssid_copy,(unsigned)strlen(pwd_copy));
                }
            }
        }
    }

}

static void scan_timeout_cb(void *arg){
    (void)arg;
    portENTER_CRITICAL(&g_lock);
    if(g_state==NET_SCAN_RUNNING){
        g_state=NET_SCAN_FAILED;
        g_has_new=true;
    }
    portEXIT_CRITICAL(&g_lock);
}

static void conn_timeout_cb(void *arg){
    (void)arg;
    if(get_conn_state()==NET_CONN_FAILED && !g_user_disconnect && g_retry<NET_CONN_MAX_RETRY){
        ESP_LOGI(TAG,"重试连接WiFi (%u/%u)",(unsigned)g_retry,(unsigned)NET_CONN_MAX_RETRY);
        set_conn_state(NET_CONN_CONNECTING);
        esp_wifi_connect();
    }
}

static void dhcp_timeout_cb(void *arg){
    (void)arg;
    if(get_conn_state()==NET_CONN_WAIT_IP && !g_user_disconnect){
        set_conn_state(NET_CONN_FAILED);
        if(g_retry<NET_CONN_MAX_RETRY){
            g_retry++;
            esp_timer_start_once(g_retry_timer,(uint64_t)NET_CONN_TIMEOUT*1000);
        }
    }
}

static esp_err_t net_cred_load_nvs(void){
    nvs_handle_t handle;
    esp_err_t err=nvs_open(NET_NAMESPACE,NVS_READONLY,&handle);
    if(err!=ESP_OK){
        g_cred_valid=false;
        return err;
    }

    uint8_t ver=0;
    err=nvs_get_u8(handle,"ver",&ver);
    if(err==ESP_OK && ver==NET_CRED_VERSION){
        net_cred_t cred;
        size_t len=sizeof(cred);
        err=nvs_get_blob(handle,"cred",&cred,&len);
        if(err==ESP_OK && len==sizeof(cred) &&
           cred.ssid_len>0 && cred.ssid_len<=NET_SSID_MAX &&
           cred.pass_len<=NET_PASS_MAX){
            cred.ssid[cred.ssid_len]='\0';
            cred.pass[cred.pass_len]='\0';
            g_cred=cred;
            g_cred_valid=true;
        }else{
            err=ESP_ERR_INVALID_SIZE;
        }
    }
    nvs_close(handle);

    if(!g_cred_valid){
        return err;
    }

    ESP_LOGI(TAG,"载入已保存WiFi: %s",g_cred.ssid);
    return ESP_OK;
}

bool net_wifi_cred_exists(void){
    return g_cred_valid;
}

esp_err_t net_wifi_cred_save(const char *ssid,const char *pwd,bool auto_connect){
    if(ssid==NULL || ssid[0]=='\0'){
        return ESP_ERR_INVALID_ARG;
    }

    size_t ssid_len=strlen(ssid);
    size_t pass_len=(pwd!=NULL) ? strlen(pwd) : 0;
    if(ssid_len>NET_SSID_MAX || pass_len>NET_PASS_MAX){
        return ESP_ERR_INVALID_SIZE;
    }

    net_cred_t cred;
    memset(&cred,0,sizeof(cred));
    cred.ver=NET_CRED_VERSION;
    cred.ssid_len=(uint8_t)ssid_len;
    cred.pass_len=(uint8_t)pass_len;
    cred.auto_connect=auto_connect ? 1 : 0;
    memcpy(cred.ssid,ssid,ssid_len);
    if(pass_len>0){
        memcpy(cred.pass,pwd,pass_len);
    }

    nvs_handle_t handle;
    esp_err_t err=nvs_open(NET_NAMESPACE,NVS_READWRITE,&handle);
    if(err!=ESP_OK){
        return err;
    }

    err=nvs_set_u8(handle,"ver",NET_CRED_VERSION);
    if(err==ESP_OK){
        err=nvs_set_blob(handle,"cred",&cred,sizeof(cred));
    }
    if(err==ESP_OK){
        err=nvs_commit(handle);
    }
    nvs_close(handle);

    if(err==ESP_OK){
        g_cred=cred;
        g_cred_valid=true;
    }
    return err;
}

esp_err_t net_wifi_cred_load(char *ssid,size_t ssid_cap,char *pwd,size_t pwd_cap,
                             bool *auto_connect){
    if(!g_cred_valid){
        return ESP_ERR_NOT_FOUND;
    }

    if(ssid!=NULL && ssid_cap>0){
        size_t need=(size_t)g_cred.ssid_len+1;
        if(need>ssid_cap){
            return ESP_ERR_INVALID_SIZE;
        }
        memcpy(ssid,g_cred.ssid,need);
    }

    if(pwd!=NULL && pwd_cap>0){
        size_t need=(size_t)g_cred.pass_len+1;
        if(need>pwd_cap){
            return ESP_ERR_INVALID_SIZE;
        }
        memcpy(pwd,g_cred.pass,need);
    }

    if(auto_connect!=NULL){
        *auto_connect=(g_cred.auto_connect!=0);
    }
    return ESP_OK;
}

esp_err_t net_wifi_cred_clear(void){
    nvs_handle_t handle;
    esp_err_t err=nvs_open(NET_NAMESPACE,NVS_READWRITE,&handle);
    if(err==ESP_ERR_NVS_NOT_FOUND){
        memset(&g_cred,0,sizeof(g_cred));
        g_cred_valid=false;
        return ESP_OK;
    }
    if(err!=ESP_OK){
        return err;
    }

    err=nvs_erase_key(handle,"cred");
    if(err==ESP_ERR_NVS_NOT_FOUND){
        err=ESP_OK;
    }
    if(err==ESP_OK){
        err=nvs_commit(handle);
    }
    nvs_close(handle);

    if(err==ESP_OK){
        memset(&g_cred,0,sizeof(g_cred));
        g_cred_valid=false;
    }
    return err;
}

esp_err_t net_wifi_init(void){
    esp_err_t err=ESP_FAIL;

    err=esp_netif_init();
    if(err!=ESP_OK){
        return err;
    }

    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg=WIFI_INIT_CONFIG_DEFAULT();
    err=esp_wifi_init(&cfg);
    if(err!=ESP_OK){
        return err;
    }

    err=esp_event_handler_instance_register(WIFI_EVENT,ESP_EVENT_ANY_ID,&wifi_event_cb,NULL,NULL);
    if(err!=ESP_OK){
        return err;
    }

    err=esp_event_handler_instance_register(IP_EVENT,IP_EVENT_STA_GOT_IP,&wifi_event_cb,NULL,NULL);
    if(err!=ESP_OK){
        return err;
    }

    err=esp_wifi_set_mode(WIFI_MODE_STA);
    if(err!=ESP_OK){
        return err;
    }

    const esp_timer_create_args_t config={
        .callback=scan_timeout_cb,
        .arg=NULL,
        .name="scan_timeout",
        .dispatch_method=ESP_TIMER_TASK
    };
    err=esp_timer_create(&config,&g_timeout);
    if(err!=ESP_OK){
        return err;
    }

    const esp_timer_create_args_t conn_config={
        .callback=conn_timeout_cb,
        .arg=NULL,
        .name="conn_timeout",
        .dispatch_method=ESP_TIMER_TASK
    };
    err=esp_timer_create(&conn_config,&g_retry_timer);
    if(err!=ESP_OK){
        return err;
    }

    const esp_timer_create_args_t dhcp_config={
        .callback=dhcp_timeout_cb,
        .arg=NULL,
        .name="dhcp_timeout",
        .dispatch_method=ESP_TIMER_TASK
    };
    err=esp_timer_create(&dhcp_config,&g_dhcp_timer);
    if(err!=ESP_OK){
        return err;
    }

    if(g_sta_start_sem==NULL){
        g_sta_start_sem=xSemaphoreCreateBinary();
        if(g_sta_start_sem==NULL){
            return ESP_ERR_NO_MEM;
        }
    }

    err=esp_wifi_start();
    if(err!=ESP_OK){
        return err;
    }

    if(g_sta_start_sem!=NULL &&
       xSemaphoreTake(g_sta_start_sem,pdMS_TO_TICKS(2000))!=pdTRUE){
        ESP_LOGW(TAG,"等待STA_START超时");
    }
    set_conn_state(NET_CONN_READY);

    net_cred_load_nvs();

    return ESP_OK;
}

esp_err_t net_wifi_scan_start(void){
    portENTER_CRITICAL(&g_lock);
    if(g_state==NET_SCAN_RUNNING){
        portEXIT_CRITICAL(&g_lock);
        return ESP_ERR_INVALID_STATE;
    }
    g_state=NET_SCAN_RUNNING;
    portEXIT_CRITICAL(&g_lock);
    if(esp_wifi_scan_start(NULL,false)!=ESP_OK){
        portENTER_CRITICAL(&g_lock);
        g_state=NET_SCAN_FAILED;
        portEXIT_CRITICAL(&g_lock);
        return ESP_FAIL;
    }

    esp_timer_stop(g_timeout);
    esp_timer_start_once(g_timeout,(uint64_t)NET_SCAN_TIMEOUT*1000);
    return ESP_OK;
}

net_scan_state_t net_wifi_scan_state(void){
    portENTER_CRITICAL(&g_lock);
    net_scan_state_t state=g_state;
    portEXIT_CRITICAL(&g_lock);
    return state;
}

bool net_wifi_scan_take(net_wifi_ap_t *out,size_t max,size_t *count){
    portENTER_CRITICAL(&g_lock);
    if(out==NULL || count==NULL || g_state!=NET_SCAN_DONE || g_has_new!=true){
        portEXIT_CRITICAL(&g_lock);
        return false;
    }
    size_t n=g_ap_n; 
    if(n>max){
        n=max;
    }
    memcpy(out,g_aps,n*sizeof(*out));
    *count=n;
    g_has_new=false;
    g_state=NET_SCAN_IDLE;
    portEXIT_CRITICAL(&g_lock);
    return true;
}

static inline bool is_ready(void){
    return ((get_conn_state()==NET_CONN_READY) || (get_conn_state()==NET_CONN_FAILED));
}

esp_err_t net_wifi_connect(const char *ssid,const char *pwd){
    if(ssid==NULL || !is_ready()){
        return ESP_ERR_INVALID_ARG;
    }

    wifi_config_t wc={0};
    size_t ssid_len=strlen(ssid);
    if(ssid_len>sizeof(wc.sta.ssid)){
        ssid_len=sizeof(wc.sta.ssid);
    }
    memcpy(wc.sta.ssid,ssid,ssid_len);

    size_t pwd_len=(pwd!=NULL) ? strlen(pwd) : 0;
    if(pwd_len>sizeof(wc.sta.password)){
        pwd_len=sizeof(wc.sta.password);
    }
    if(pwd_len>0){
        memcpy(wc.sta.password,pwd,pwd_len);
    }

    bool open=(pwd==NULL || pwd[0]=='\0');
    wc.sta.threshold.authmode=open ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
    wc.sta.sae_pwe_h2e=WPA3_SAE_PWE_BOTH;
    wc.sta.pmf_cfg.capable=true;
    wc.sta.pmf_cfg.required=false;

    portENTER_CRITICAL(&g_lock);
    g_user_disconnect=false;
    g_retry=0;
    g_pending_save=false;
    portEXIT_CRITICAL(&g_lock);

    set_conn_state(NET_CONN_CONNECTING);
    g_have_target=true;

    esp_err_t err=esp_wifi_set_config(WIFI_IF_STA,&wc);
    if(err!=ESP_OK){
        ESP_LOGW(TAG,"设置WiFi配置失败: %s",esp_err_to_name(err));
        set_conn_state(NET_CONN_FAILED);
        return err;
    }

    char ssid_copy[NET_SSID_MAX+1];
    char pwd_copy[NET_PASS_MAX+1];
    strlcpy(ssid_copy,ssid,sizeof(ssid_copy));
    strlcpy(pwd_copy,(pwd!=NULL) ? pwd : "",sizeof(pwd_copy));

    portENTER_CRITICAL(&g_lock);
    memcpy(g_pending_ssid,ssid_copy,sizeof(g_pending_ssid));
    memcpy(g_pending_pwd,pwd_copy,sizeof(g_pending_pwd));
    memcpy(g_cur_ssid,ssid_copy,sizeof(g_cur_ssid));
    g_pending_save=true;
    portEXIT_CRITICAL(&g_lock);

    ESP_LOGI(TAG,"连接WiFi: %s pwd_len=%u open=%d",ssid_copy,(unsigned)strlen(pwd_copy),open ? 1 : 0);

    err=esp_wifi_connect();
    if(err!=ESP_OK){
        ESP_LOGW(TAG,"esp_wifi_connect失败: %s",esp_err_to_name(err));
        set_conn_state(NET_CONN_FAILED);
        return err;
    }

    return ESP_OK;
}

void net_wifi_disconnect(void){
    g_user_disconnect=true;
    g_have_target=false;
    portENTER_CRITICAL(&g_lock);
    g_pending_save=false;
    memset(g_cur_ssid,0,sizeof(g_cur_ssid));
    portEXIT_CRITICAL(&g_lock);
    if(g_retry_timer){
        esp_timer_stop(g_retry_timer);
    }
    if(g_dhcp_timer){
        esp_timer_stop(g_dhcp_timer);
    }
    esp_wifi_disconnect();
    memset(g_ip,0,sizeof(g_ip));
    set_conn_state(NET_CONN_READY);
}

net_conn_state_t net_wifi_conn_state(void){
    return get_conn_state();
}

bool net_wifi_conn_dirty_take(net_wifi_conn_t *out){
    if(out==NULL){
        return false;
    }

    portENTER_CRITICAL(&g_lock);
    bool dirty=g_conn_dirty;
    if(dirty){
        out->conn_state=g_conn;
        out->have_target=g_have_target;
        out->retry_cnt=g_retry;
        g_conn_dirty=false;
    }
    portEXIT_CRITICAL(&g_lock);
    return dirty;
}

bool net_wifi_get_ip(char *buf,size_t cap){
    if(buf==NULL || cap==0){
        return false;
    }

    portENTER_CRITICAL(&g_lock);
    strncpy(buf,g_ip,cap);
    buf[cap-1]='\0';
    portEXIT_CRITICAL(&g_lock);

    return buf[0]!='\0';
}

bool net_wifi_current_ssid(char *buf,size_t cap){
    if(buf==NULL || cap==0){
        return false;
    }

    portENTER_CRITICAL(&g_lock);
    strncpy(buf,g_cur_ssid,cap);
    buf[cap-1]='\0';
    portEXIT_CRITICAL(&g_lock);

    return buf[0]!='\0';
}
