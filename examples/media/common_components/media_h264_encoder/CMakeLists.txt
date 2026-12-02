idf_component_register(SRCS "h264_encoder.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_common wt_pipeline
                       REQUIRED_IDF_TARGETS esp32p4)
