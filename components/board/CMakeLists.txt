idf_component_register(SRCS "board_i2c.c" "pi4ioe5v6408.c" "board_power.c" "board_rtc.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_driver_i2c esp_driver_gpio
                       PRIV_REQUIRES esp_timer)
