idf_component_register(SRCS "wt_wifi_provisioning.c" "provision_store.c" "provision_http.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_common esp_event esp_http_server esp_netif esp_wifi freertos
                       PRIV_REQUIRES esp_app_format esp_hw_support esp_system esp_timer heap log
                                     lwip mbedtls nvs_flash spi_flash esp_psram espressif__cjson
                       EMBED_FILES "web/index.html")
