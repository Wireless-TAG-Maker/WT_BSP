idf_component_register(SRCS "csi_save_mjpeg.c" "pipeline.c"
                       PRIV_REQUIRES wt_bsp wt_pipeline esp_psram esp_timer log)
