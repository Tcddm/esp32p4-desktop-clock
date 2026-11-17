idf_component_register(
    SRCS "dht30.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_i2c
)