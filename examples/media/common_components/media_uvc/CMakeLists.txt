idf_component_register(SRCS "uvc_output.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_common freertos wt_pipeline
                       PRIV_REQUIRES esp_hw_support)

# usb_device_uvc 1.3.1 requests the legacy internal PHY even in high-speed mode.
target_link_options(${COMPONENT_LIB} INTERFACE "LINKER:--wrap=usb_new_phy")
