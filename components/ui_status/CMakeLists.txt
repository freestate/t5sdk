idf_component_register(SRCS "gfx.c" "status_screen.c" "ui_dialog.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_lcd
                       PRIV_REQUIRES board probes kbd display esp_driver_ppa nvs_flash esp_driver_ledc esp_hw_support esp_mm
                                     esp_timer esp_app_format)
