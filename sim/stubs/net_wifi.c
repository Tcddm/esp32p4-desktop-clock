#include "net/net_wifi.h"

#include <string.h>

#include "compat.h"
#include "lvgl.h"

#define SIM_WIFI_SCAN_MS 800
#define SIM_WIFI_CONNECT_MS 700

static const net_wifi_ap_t g_aps[]={
    {"HomeWiFi",-45,6,true,3},
    {"CoffeeShop",-62,11,false,0},
    {"PhoneHotspot",-71,1,true,3},
};

static net_scan_state_t g_scan=NET_SCAN_IDLE;
static uint32_t g_scan_tick;
static net_conn_state_t g_conn=NET_CONN_OFF;
static uint32_t g_conn_tick;
static char g_ssid[33];
static bool g_conn_dirty;

static char g_saved_ssid[33];
static char g_saved_pwd[65];
static bool g_has_cred;

static void sim_net_wifi_set_state(net_conn_state_t state){
    if(g_conn!=state){
        g_conn=state;
        g_conn_dirty=true;
    }
}

esp_err_t net_wifi_init(void){
    return ESP_OK;
}

esp_err_t net_wifi_scan_start(void){
    g_scan=NET_SCAN_RUNNING;
    g_scan_tick=lv_tick_get();
    return ESP_OK;
}

net_scan_state_t net_wifi_scan_state(void){
    if(g_scan==NET_SCAN_RUNNING &&
       (lv_tick_get()-g_scan_tick)>=SIM_WIFI_SCAN_MS){
        g_scan=NET_SCAN_DONE;
    }
    return g_scan;
}

bool net_wifi_scan_take(net_wifi_ap_t *out,size_t max,size_t *count){
    if(out==NULL || count==NULL){
        return false;
    }
    *count=0;
    if(net_wifi_scan_state()!=NET_SCAN_DONE){
        return false;
    }

    size_t n=sizeof(g_aps)/sizeof(g_aps[0]);
    if(n>max){
        n=max;
    }
    memcpy(out,g_aps,n*sizeof(g_aps[0]));
    *count=n;
    return true;
}

bool net_wifi_cred_exists(void){
    return g_has_cred;
}

esp_err_t net_wifi_cred_save(const char *ssid,const char *pwd,bool auto_connect){
    (void)auto_connect;
    if(ssid==NULL || ssid[0]=='\0'){
        return ESP_ERR_INVALID_ARG;
    }

    strlcpy(g_saved_ssid,ssid,sizeof(g_saved_ssid));
    strlcpy(g_saved_pwd,(pwd!=NULL) ? pwd : "",sizeof(g_saved_pwd));
    g_has_cred=true;
    return ESP_OK;
}

esp_err_t net_wifi_cred_load(char *ssid,size_t ssid_cap,char *pwd,size_t pwd_cap,
                             bool *auto_connect){
    if(!g_has_cred){
        return ESP_ERR_NOT_FOUND;
    }
    if(ssid!=NULL && ssid_cap>0){
        strlcpy(ssid,g_saved_ssid,ssid_cap);
    }
    if(pwd!=NULL && pwd_cap>0){
        strlcpy(pwd,g_saved_pwd,pwd_cap);
    }
    if(auto_connect!=NULL){
        *auto_connect=true;
    }
    return ESP_OK;
}

esp_err_t net_wifi_cred_clear(void){
    g_has_cred=false;
    g_saved_ssid[0]='\0';
    g_saved_pwd[0]='\0';
    return ESP_OK;
}

esp_err_t net_wifi_connect(const char *ssid,const char *pwd){
    (void)pwd;
    if(ssid==NULL || ssid[0]=='\0'){
        return ESP_ERR_INVALID_ARG;
    }

    strlcpy(g_ssid,ssid,sizeof(g_ssid));
    g_conn_tick=lv_tick_get();
    sim_net_wifi_set_state(NET_CONN_CONNECTING);
    return ESP_OK;
}

void net_wifi_disconnect(void){
    g_ssid[0]='\0';
    sim_net_wifi_set_state(NET_CONN_OFF);
}

net_conn_state_t net_wifi_conn_state(void){
    if(g_conn==NET_CONN_CONNECTING &&
       (lv_tick_get()-g_conn_tick)>=SIM_WIFI_CONNECT_MS){
        sim_net_wifi_set_state(NET_CONN_CONNECTED);
    }
    return g_conn;
}

bool net_wifi_conn_dirty_take(net_wifi_conn_t *out){
    if(out==NULL || !g_conn_dirty){
        return false;
    }

    out->conn_state=g_conn;
    out->retry_cnt=0;
    out->have_target=g_ssid[0]!='\0';
    g_conn_dirty=false;
    return true;
}

bool net_wifi_get_ip(char *buf,size_t cap){
    if(buf==NULL || cap==0){
        return false;
    }
    if(net_wifi_conn_state()!=NET_CONN_CONNECTED){
        buf[0]='\0';
        return false;
    }

    strlcpy(buf,"192.168.1.23",cap);
    return true;
}

bool net_wifi_current_ssid(char *buf,size_t cap){
    if(buf==NULL || cap==0){
        return false;
    }
    if(g_ssid[0]=='\0'){
        buf[0]='\0';
        return false;
    }

    strlcpy(buf,g_ssid,cap);
    return true;
}
