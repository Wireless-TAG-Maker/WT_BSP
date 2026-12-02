idf_component_register(SRCS "wifi_iperf.c"
                       PRIV_REQUIRES wt_bsp esp_wifi esp_netif esp_event nvs_flash console log)
