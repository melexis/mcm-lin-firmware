idf_component_register(SRCS bus_manager.c
                       INCLUDE_DIRS include
                       REQUIRES esp_driver_gpio
                                ppm_bootloader
                                mlx_loader
                                lin_master)
