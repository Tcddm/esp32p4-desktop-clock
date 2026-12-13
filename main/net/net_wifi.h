#pragma once

#include "esp_err.h"
#include <stdint.h>
#include <stdbool.h>

typedef enum{
    NET_SCAN_IDLE=0,
    NET_SCAN_RUNNING,
    NET_SCAN_DONE,
    NET_SCAN_FAILED
} net_scan_state_t;

typedef enum{
    NET_CONN_OFF,
    NET_CONN_READY,
    NET_CONN_CONNECTING,
    NET_CONN_CONNECTED,
    NET_CONN_WAIT_IP,
    NET_CONN_FAILED 
} net_conn_state_t;

typedef struct{
    char ssid[33];
    int8_t rssi;
    uint8_t channel;
    bool secure;
    uint8_t authmode;
} net_wifi_ap_t;

typedef struct{
    net_conn_state_t conn_state;
    uint8_t retry_cnt;
    bool have_target;
} net_wifi_conn_t;

esp_err_t net_wifi_init(void);

esp_err_t net_wifi_scan_start(void);
net_scan_state_t net_wifi_scan_state(void);
bool net_wifi_scan_take(net_wifi_ap_t *out,size_t max,size_t *count);

bool net_wifi_cred_exists(void);
esp_err_t net_wifi_cred_save(const char *ssid,const char *pwd,bool auto_connect);
esp_err_t net_wifi_cred_load(char *ssid,size_t ssid_cap,char *pwd,size_t pwd_cap,
                             bool *auto_connect);
esp_err_t net_wifi_cred_clear(void);

esp_err_t net_wifi_connect(const char *ssid,const char *pwd);
void net_wifi_disconnect(void);

net_conn_state_t net_wifi_conn_state(void);
bool net_wifi_conn_dirty_take(net_wifi_conn_t *out);
bool net_wifi_get_ip(char *buf,size_t cap);
bool net_wifi_current_ssid(char *buf,size_t cap);