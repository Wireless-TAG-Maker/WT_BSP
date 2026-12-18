idf_component_register(SRCS "ppa.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_driver_ppa wt_pipeline
                       REQUIRED_IDF_TARGETS esp32p4)
