idf_component_register(SRCS "wt_bsp_i2c.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_common esp_driver_i2c
                       PRIV_REQUIRES esp_driver_gpio soc)
