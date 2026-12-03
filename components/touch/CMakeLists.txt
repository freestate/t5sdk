idf_component_register(SRCS "st712x_touch.c"
                       INCLUDE_DIRS "include"
                       REQUIRES board
                       PRIV_REQUIRES esp_driver_gpio)
