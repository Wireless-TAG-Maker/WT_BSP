idf_component_register(
    SRCS "esp_hosted_ap.c"
    PRIV_REQUIRES wt_bsp esp_wifi esp_event esp_netif esp_hw_support nvs_flash log
)
