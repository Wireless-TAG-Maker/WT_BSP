idf_component_register(SRCS "dvp_to_web.c" "pipeline.c"
                       PRIV_REQUIRES wt_bsp wt_pipeline esp_event esp_netif esp_wifi
                                     esp_psram freertos log nvs_flash)

# 使用示例专属的链接符号，避免其他组件嵌入同名页面时发生冲突。
configure_file("web/index.html" "dvp_preview.html" COPYONLY)
target_add_binary_data(${COMPONENT_LIB} "${CMAKE_CURRENT_BINARY_DIR}/dvp_preview.html" BINARY)
