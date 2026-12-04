idf_component_register(SRCS "wt_bsp_csi.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_common esp_driver_i2c
                       PRIV_REQUIRES esp_driver_gpio esp_hw_support log
                       REQUIRED_IDF_TARGETS esp32p4)
