idf_component_register(
    SRCS "esp_hosted_provisioning.c"
    PRIV_REQUIRES wt_bsp wt_wifi_provisioning esp_timer esp_event esp_netif
                  freertos log nvs_flash
)
