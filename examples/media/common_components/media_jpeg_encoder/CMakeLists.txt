idf_component_register(SRCS "jpeg_encoder.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_common esp_driver_jpeg wt_pipeline)
