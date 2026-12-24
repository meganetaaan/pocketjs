idf_component_register(SRCS "cores3.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_lcd esp_driver_i2c
    PRIV_REQUIRES esp_driver_spi esp_driver_gpio)
