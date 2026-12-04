idf_component_register(SRCS "sdcard_sink.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_common freertos wt_pipeline
                       PRIV_REQUIRES esp_timer)
