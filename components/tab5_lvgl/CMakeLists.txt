idf_component_register(SRCS "tab5_lvgl.c"
                       INCLUDE_DIRS "include"
                       REQUIRES lvgl display
                       PRIV_REQUIRES touch kbd imu esp_timer esp_mm)
