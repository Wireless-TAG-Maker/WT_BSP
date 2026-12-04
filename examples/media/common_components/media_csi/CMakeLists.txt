idf_component_register(SRCS "csi.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_driver_i2c wt_bsp wt_pipeline
                       PRIV_REQUIRES log
                       REQUIRED_IDF_TARGETS esp32p4)
