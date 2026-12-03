idf_component_register(SRCS "kbd.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES board esp_driver_i2c esp_driver_gpio esp_timer)
