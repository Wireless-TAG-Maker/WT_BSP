idf_component_register(SRCS "esp_gsp_dsi.c" PRIV_REQUIRES wt_bsp esp_driver_i2c log espressif__esp-gsp)

gsp_add_bundle(${COMPONENT_LIB} SCENES "../scenes/brightness.json" PIXEL_FORMAT rgb888)
