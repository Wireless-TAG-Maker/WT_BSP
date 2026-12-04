idf_component_register(SRCS "dvp_to_uvc.c" "pipeline.c"
                       PRIV_REQUIRES wt_bsp wt_pipeline esp_psram freertos log)
