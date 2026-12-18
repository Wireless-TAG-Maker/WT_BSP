idf_component_register(SRCS "avi_muxer.c"
                       INCLUDE_DIRS "."
                       REQUIRES wt_pipeline
                       PRIV_REQUIRES esp_timer)
