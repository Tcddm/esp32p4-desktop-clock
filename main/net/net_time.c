#include "net_time.h"

#include <stdbool.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>

#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "notify/notify.h"

static const char *TAG="NET_TIME";

static bool s_inited;
static volatile bool s_synced;

static void net_time_sync_cb(struct timeval *tv){
    time_t now=(time_t)tv->tv_sec;
    struct tm tm_now;
    localtime_r(&now,&tm_now);

    char buf[32];
    strftime(buf,sizeof(buf),"%Y-%m-%d %H:%M:%S",&tm_now);
    s_synced=true;
    ESP_LOGI(TAG,"NTP同步: %s",buf);
    notify_post(NOTIFY_SRC_TIME,NOTIFY_PRIO_LOW,15,"ntp","时间已同步",buf);
}

esp_err_t net_time_init(void){
    if(s_inited){
        return ESP_OK;
    }

    esp_sntp_config_t cfg=ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(2,
        ESP_SNTP_SERVER_LIST("ntp.aliyun.com","pool.ntp.org"));
    cfg.wait_for_sync=false;
    cfg.sync_cb=net_time_sync_cb;

    esp_err_t err=esp_netif_sntp_init(&cfg);
    if(err!=ESP_OK){
        ESP_LOGW(TAG,"SNTP初始化失败: %s",esp_err_to_name(err));
        return err;
    }

    s_inited=true;
    ESP_LOGI(TAG,"SNTP已启动: ntp.aliyun.com / pool.ntp.org");
    return ESP_OK;
}

bool net_time_synced(void){
    return s_synced;
}
