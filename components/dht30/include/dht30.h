#pragma once

#include "esp_err.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DHT30_I2C_ADDR 0x38
#define DHT30_CMD_TRIGGER 0xAC
#define DHT30_CMD_ARG1 0x33
#define DHT30_CMD_ARG2 0x00

typedef struct {
    float temperature_c;
    float humidity_rh;
    uint8_t status;
} dht30_data_t;

esp_err_t dht30_init(i2c_master_bus_handle_t bus,i2c_master_dev_handle_t *dev_handle);

esp_err_t dht30_read(i2c_master_dev_handle_t dev_handle,dht30_data_t *out);

#ifdef __cplusplus
}
#endif