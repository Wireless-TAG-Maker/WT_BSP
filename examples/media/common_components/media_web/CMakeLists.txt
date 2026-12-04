idf_component_register(SRCS "web_output.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_http_server freertos wt_pipeline
                       PRIV_REQUIRES lwip log)
