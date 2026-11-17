#include "dht30.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define DHT30_READ_LEN 7
#define DHT30_MEAS_MS 80

static uint8_t crc8(const uint8_t *data,size_t len){
    uint8_t crc=0xFF;
    for(size_t byte=0;byte<len;byte++){
        crc ^= data[byte];
        for(int i=8;i>0;--i){
            if(crc & 0x80){
                crc=(crc << 1) ^ 0x31;
            }else{
                crc <<= 1;
            }
        }
    }
    return crc;
}

esp_err_t dht30_init(i2c_master_bus_handle_t bus,i2c_master_dev_handle_t *dev_handle){
    i2c_device_config_t dev_cfg={
        .dev_addr_length=I2C_ADDR_BIT_LEN_7,
        .device_address=DHT30_I2C_ADDR,
        .scl_speed_hz=100000
    };
    return i2c_master_bus_add_device(bus,&dev_cfg,dev_handle);
}

esp_err_t dht30_read(i2c_master_dev_handle_t dev_handle,dht30_data_t *out){
    uint8_t cmd[]={DHT30_CMD_TRIGGER,DHT30_CMD_ARG1,DHT30_CMD_ARG2};

    if(out==NULL){
        return ESP_ERR_INVALID_ARG;
    }

    //开始测量
    esp_err_t ret=i2c_master_transmit(dev_handle,cmd,sizeof(cmd),100);
    if(ret!=ESP_OK){
        return ret;
    }

    //等待测量完成
    vTaskDelay(pdMS_TO_TICKS(DHT30_MEAS_MS));

    //读取7字节（status+SRH[19:0]+ST[19:0]+crc）
    uint8_t buf[DHT30_READ_LEN]={0};
    ret=i2c_master_receive(dev_handle,buf,sizeof(buf),100);
    if(ret!=ESP_OK){
        return ret;
    }

    //crc校验
    if(crc8(buf,DHT30_READ_LEN-1)!=buf[DHT30_READ_LEN-1]){
        return ESP_ERR_INVALID_CRC;
    }

    //取出原始温湿度
    uint32_t srh=((uint32_t)buf[1] << 12) | 
                ((uint32_t)buf[2] << 4) | 
                ((uint32_t)buf[3] >> 4);

    uint32_t st=((uint32_t)(buf[3] & 0x0F) << 16) |
                ((uint32_t)buf[4] << 8) |
                ((uint32_t)buf[5]);

    //返回
    out->status=buf[0];
    out->humidity_rh=((float)srh/1048576.0f)*100.0f;
    out->temperature_c=((float)st/1048576.0f)*200.0f-50.0f;

    return ESP_OK;
}