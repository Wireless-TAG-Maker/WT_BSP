idf_component_register(SRCS "wt_bsp_esp_hosted.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_common
                       PRIV_REQUIRES esp_driver_gpio log
                       REQUIRED_IDF_TARGETS esp32p4)

# ESP-Hosted 3.1.0 omits the C61 target alias used by its SDIO register header.
if(CONFIG_ESP_HOSTED_HOST_TRANSPORT_BUS_SDIO AND CONFIG_ESP_HOSTED_CP_TARGET_ESP32C61)
    target_compile_definitions(eh_host_mcu_transport PRIVATE EH_HOST_CP_TARGET_ESP32C61=1)
    target_compile_definitions(eh_host_port_idf PRIVATE EH_HOST_CP_TARGET_ESP32C61=1)
endif()
