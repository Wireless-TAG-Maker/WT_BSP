idf_component_register(SRCS "wt_bsp_sdmmc.c" "wt_bsp_sdmmc_write_stop.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_common sdmmc vfs
                       PRIV_REQUIRES esp_driver_gpio esp_driver_sdmmc esp_hal_sd esp_mm esp_pm fatfs log)

# Keep the write and its explicit CMD12 together across the shared host.
target_link_options(${COMPONENT_LIB} INTERFACE
    "LINKER:--wrap=sdmmc_write_sectors"
    "LINKER:--wrap=sd_host_slot_sdmmc_do_transaction"
    "LINKER:--wrap=sd_host_slot_start_command")
