idf_component_register(SRCS "main.c" "debug_console.c" "storage_check.c"
                       INCLUDE_DIRS "."
                       REQUIRES board storage sd_manage post probes ui_status display imu touch tests esp_app_format esp_timer nvs_flash hal systime esp_wifi)
