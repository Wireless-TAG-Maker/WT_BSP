idf_component_register(SRCS "wt_bsp_dsi.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_common esp_lcd esp_hw_support
                       PRIV_REQUIRES esp_driver_gpio esp_driver_ledc freertos log
                       REQUIRED_IDF_TARGETS esp32p4)
