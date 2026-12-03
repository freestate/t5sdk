idf_component_register(SRCS "main.c"
                       INCLUDE_DIRS "."
                       REQUIRES board probes ui_status imu esp_app_format esp_timer)
