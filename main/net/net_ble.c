#include "net_ble.h"

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_bt_main.h"
#include "esp_bt_device.h"
#include "esp_gap_ble_api.h"
#include "esp_gatts_api.h"
#include "esp_gatt_common_api.h"
#include "esp_hosted_bt_host_stack.h"
#include "esp_check.h"
#include "sdkconfig.h"

static const char *TAG="NET_BLE";

#define BLE_DEV_NAME "P4-Clock"
#define BLE_NOTIFY_MS 1000
#define BLE_APP_ID 0x55
#define BLE_SVC_INST 0

static const uint8_t g_svc_uuid[16]={
    0xfb,0x34,0x9b,0x5f,0x80,0x00,0x00,0x80,
    0x00,0x10,0x00,0x00,0xCC,0x00,0x00,0x00,
};

enum{
    IDX_SVC,
    IDX_RW_DECL,IDX_RW_VAL,
    IDX_NTF_DECL,IDX_NTF_VAL,IDX_NTF_CCC,
    IDX_NB
};
static uint16_t g_handles[IDX_NB];

static const uint16_t UUID_PRI_SVC=ESP_GATT_UUID_PRI_SERVICE;
static const uint16_t UUID_CHAR_DECL=ESP_GATT_UUID_CHAR_DECLARE;
static const uint16_t UUID_CCC=ESP_GATT_UUID_CHAR_CLIENT_CONFIG;
static const uint16_t UUID_RW=0xFF01;
static const uint16_t UUID_NTF=0xFF02;
static const uint8_t PROP_RW=ESP_GATT_CHAR_PROP_BIT_READ|ESP_GATT_CHAR_PROP_BIT_WRITE;
static const uint8_t PROP_NTF=ESP_GATT_CHAR_PROP_BIT_NOTIFY;
static const uint8_t RW_VAL[4]={0xDE,0xAD,0xBE,0xEF};
static const uint8_t CCC_VAL[2]={0x00,0x00};

static const esp_gatts_attr_db_t g_db[IDX_NB]={
    [IDX_SVC]={{ESP_GATT_AUTO_RSP},
        {ESP_UUID_LEN_16,(uint8_t *)&UUID_PRI_SVC,ESP_GATT_PERM_READ,
         sizeof(g_svc_uuid),sizeof(g_svc_uuid),(uint8_t *)g_svc_uuid}},
    [IDX_RW_DECL]={{ESP_GATT_AUTO_RSP},
        {ESP_UUID_LEN_16,(uint8_t *)&UUID_CHAR_DECL,ESP_GATT_PERM_READ,
         1,1,(uint8_t *)&PROP_RW}},
    [IDX_RW_VAL]={{ESP_GATT_AUTO_RSP},
        {ESP_UUID_LEN_16,(uint8_t *)&UUID_RW,
         ESP_GATT_PERM_READ|ESP_GATT_PERM_WRITE,
         32,sizeof(RW_VAL),(uint8_t *)RW_VAL}},
    [IDX_NTF_DECL]={{ESP_GATT_AUTO_RSP},
        {ESP_UUID_LEN_16,(uint8_t *)&UUID_CHAR_DECL,ESP_GATT_PERM_READ,
         1,1,(uint8_t *)&PROP_NTF}},
    [IDX_NTF_VAL]={{ESP_GATT_AUTO_RSP},
        {ESP_UUID_LEN_16,(uint8_t *)&UUID_NTF,0,
         8,0,NULL}},
    [IDX_NTF_CCC]={{ESP_GATT_AUTO_RSP},
        {ESP_UUID_LEN_16,(uint8_t *)&UUID_CCC,
         ESP_GATT_PERM_READ|ESP_GATT_PERM_WRITE,
         sizeof(CCC_VAL),sizeof(CCC_VAL),(uint8_t *)CCC_VAL}},
};

static esp_ble_adv_data_t g_adv_data={
    .set_scan_rsp=false,
    .include_name=true,
    .include_txpower=true,
    .min_interval=0x20,
    .max_interval=0x40,
    .service_uuid_len=sizeof(g_svc_uuid),
    .p_service_uuid=(uint8_t *)g_svc_uuid,
    .flag=(ESP_BLE_ADV_FLAG_GEN_DISC|ESP_BLE_ADV_FLAG_BREDR_NOT_SPT),
};
static esp_ble_adv_params_t g_adv_params={
    .adv_int_min=0x40,
    .adv_int_max=0x40,
    .adv_type=ADV_TYPE_IND,
    .own_addr_type=BLE_ADDR_TYPE_PUBLIC,
    .channel_map=ADV_CHNL_ALL,
    .adv_filter_policy=ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY,
};

static uint16_t g_gatts_if=ESP_GATT_IF_NONE;
static uint16_t g_conn_id=0xFFFF;
static bool g_ntf_on=false;

static void ble_notify_task(void *arg){
    uint32_t cnt=0;
    while(1){
        vTaskDelay(pdMS_TO_TICKS(BLE_NOTIFY_MS));
        if(g_ntf_on && g_gatts_if!=ESP_GATT_IF_NONE && g_conn_id!=0xFFFF){
            cnt++;
            esp_ble_gatts_send_indicate(g_gatts_if,g_conn_id,g_handles[IDX_NTF_VAL],
                                        sizeof(cnt),(uint8_t *)&cnt,false);
        }
    }
}

static void ble_gap_cb(esp_gap_ble_cb_event_t event,esp_ble_gap_cb_param_t *param){
    if(event==ESP_GAP_BLE_ADV_DATA_SET_COMPLETE_EVT){
        esp_ble_gap_start_advertising(&g_adv_params);
    }else if(event==ESP_GAP_BLE_ADV_START_COMPLETE_EVT){
        if(param->adv_start_cmpl.status!=ESP_BT_STATUS_SUCCESS){
            ESP_LOGE(TAG,"广播失败: 0x%x",param->adv_start_cmpl.status);
        }else{
            ESP_LOGI(TAG,"BLE广播: %s",BLE_DEV_NAME);
        }
    }
}

static void ble_gatts_cb(esp_gatts_cb_event_t event,esp_gatt_if_t gatts_if,
                         esp_ble_gatts_cb_param_t *param){
    if(event==ESP_GATTS_REG_EVT){
        g_gatts_if=gatts_if;
        ESP_ERROR_CHECK(esp_ble_gap_set_device_name(BLE_DEV_NAME));
        ESP_ERROR_CHECK(esp_ble_gap_config_adv_data(&g_adv_data));
        ESP_ERROR_CHECK(esp_ble_gatts_create_attr_tab(g_db,gatts_if,IDX_NB,BLE_SVC_INST));
    }else if(event==ESP_GATTS_CREAT_ATTR_TAB_EVT){
        if(param->add_attr_tab.status!=ESP_GATT_OK){
            ESP_LOGE(TAG,"GATT表创建失败: 0x%x",param->add_attr_tab.status);
            return;
        }
        memcpy(g_handles,param->add_attr_tab.handles,sizeof(g_handles));
        esp_ble_gatts_start_service(g_handles[IDX_SVC]);
        ESP_LOGI(TAG,"GATT服务已启动");
    }else if(event==ESP_GATTS_CONNECT_EVT){
        g_conn_id=param->connect.conn_id;
        ESP_LOGI(TAG,"BLE已连接: conn_id=%u",g_conn_id);
    }else if(event==ESP_GATTS_DISCONNECT_EVT){
        ESP_LOGI(TAG,"BLE断开: 0x%x",param->disconnect.reason);
        g_conn_id=0xFFFF;
        g_ntf_on=false;
        esp_ble_gap_start_advertising(&g_adv_params);
    }else if(event==ESP_GATTS_WRITE_EVT){
        if(param->write.handle==g_handles[IDX_NTF_CCC] && param->write.len==2){
            uint16_t v=param->write.value[0]|(param->write.value[1]<<8);
            g_ntf_on=(v==0x0001);
            ESP_LOGI(TAG,"通知订阅: %d",g_ntf_on);
        }
        if(param->write.need_rsp){
            esp_ble_gatts_send_response(gatts_if,param->write.conn_id,
                                        param->write.trans_id,ESP_GATT_OK,NULL);
        }
    }
}

void net_ble_init(void){
    esp_hosted_bt_host_stack_cfg_t cfg=ESP_HOSTED_BT_HOST_STACK_CONFIG_DEFAULT();
    esp_err_t ret=esp_hosted_bt_host_stack_setup(&cfg);
    if(ret!=ESP_OK){
        ESP_LOGE(TAG,"hosted BT初始化失败: %s",esp_err_to_name(ret));
        return;
    }
    esp_bluedroid_config_t bd=BT_BLUEDROID_INIT_CONFIG_DEFAULT();
    ret=esp_bluedroid_init_with_cfg(&bd);
    if(ret!=ESP_OK){
        ESP_LOGE(TAG,"Bluedroid初始化失败: %s",esp_err_to_name(ret));
        return;
    }
    ret=esp_bluedroid_enable();
    if(ret!=ESP_OK){
        ESP_LOGE(TAG,"Bluedroid使能失败: %s",esp_err_to_name(ret));
        return;
    }
    ESP_ERROR_CHECK(esp_ble_gap_register_callback(ble_gap_cb));
    ESP_ERROR_CHECK(esp_ble_gatts_register_callback(ble_gatts_cb));
    ESP_ERROR_CHECK(esp_ble_gatts_app_register(BLE_APP_ID));
    ESP_ERROR_CHECK(esp_ble_gatt_set_local_mtu(247));
    xTaskCreate(ble_notify_task,"ble_ntf",3072,NULL,5,NULL);
    ESP_LOGI(TAG,"BLE初始化完成");
}
