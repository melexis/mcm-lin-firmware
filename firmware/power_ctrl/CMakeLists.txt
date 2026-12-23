idf_component_register(
    SRCS "vn7040astr.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_gpio
             esp_adc
    PRIV_REQUIRES
)
