idf_component_register(SRCS "display.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_lcd
                       PRIV_REQUIRES board esp_driver_ledc esp_driver_ppa esp_hw_support esp_mm)
