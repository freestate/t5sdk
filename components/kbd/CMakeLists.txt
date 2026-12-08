idf_component_register(SRCS "kbd.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_driver_i2c
                       PRIV_REQUIRES board esp_driver_gpio esp_timer)
