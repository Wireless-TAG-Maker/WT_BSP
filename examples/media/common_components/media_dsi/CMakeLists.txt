idf_component_register(SRCS "dsi.c"
                       INCLUDE_DIRS "."
                       REQUIRES freertos wt_bsp wt_pipeline
                       PRIV_REQUIRES esp_lcd log
                       REQUIRED_IDF_TARGETS esp32p4)
