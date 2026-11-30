idf_component_register(SRCS "wt_bsp_sdmmc.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_common sdmmc vfs
                       PRIV_REQUIRES esp_driver_gpio esp_driver_sdmmc esp_hal_sd fatfs log)
