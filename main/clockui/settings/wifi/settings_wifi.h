#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"
#include "net/net_wifi.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef net_wifi_ap_t settings_wifi_ap_t;
typedef net_wifi_conn_t settings_wifi_conn_t;

esp_err_t settings_wifi_boot(void);

esp_err_t settings_wifi_scan_start(void);
net_scan_state_t settings_wifi_scan_state(void);
bool settings_wifi_scan_take(settings_wifi_ap_t *out,size_t max,size_t *count);

esp_err_t settings_wifi_connect(const char *ssid,const char *pwd);
void settings_wifi_disconnect(void);
esp_err_t settings_wifi_forget(void);

net_conn_state_t settings_wifi_conn_state(void);
bool settings_wifi_conn_take(settings_wifi_conn_t *out);
bool settings_wifi_ip(char *buf,size_t cap);
bool settings_wifi_current_ssid(char *buf,size_t cap);

#ifdef __cplusplus
}
#endif
