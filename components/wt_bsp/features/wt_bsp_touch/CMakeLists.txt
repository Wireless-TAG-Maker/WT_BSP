idf_component_register(SRCS "wt_bsp_touch.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_common esp_driver_i2c esp_lcd
                       PRIV_REQUIRES log)
