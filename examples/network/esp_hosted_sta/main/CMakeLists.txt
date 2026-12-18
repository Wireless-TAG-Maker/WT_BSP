idf_component_register(
    SRCS "esp_hosted_sta.c"
    PRIV_REQUIRES wt_bsp esp_wifi esp_event esp_netif nvs_flash log
)
