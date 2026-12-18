idf_component_register(SRCS "dvp.c"
                       INCLUDE_DIRS "."
                       REQUIRES wt_bsp wt_pipeline
                       REQUIRED_IDF_TARGETS esp32s31)
