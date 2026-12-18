idf_component_register(SRCS "color_node.c"
                       INCLUDE_DIRS "."
                       REQUIRES wt_pipeline
                       PRIV_REQUIRES esp_timer log)
