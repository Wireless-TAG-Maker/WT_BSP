file(GLOB wt_bsp_dvp_sensor_sources "sensors/*/*.c")

idf_component_register(
    SRCS "wt_bsp_dvp.c" ${wt_bsp_dvp_sensor_sources}
    INCLUDE_DIRS "include"
    REQUIRES esp_common esp_driver_cam esp_driver_i2c esp_pm freertos
    PRIV_REQUIRES esp_driver_gpio esp_hal_cam esp_rom esp_hw_support esp_mm esp_timer heap log soc
    REQUIRED_IDF_TARGETS esp32s31
)
