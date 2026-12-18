idf_component_register(SRCS "jpeg_decoder.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_driver_jpeg wt_pipeline
                       REQUIRED_IDF_TARGETS esp32p4)
