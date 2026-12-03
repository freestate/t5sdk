idf_component_register(SRCS "test_audio.c" "test_camera.c" "test_wifi.c" "test_keys.c"
                       INCLUDE_DIRS "include"
                       REQUIRES probes
                       PRIV_REQUIRES board audio camera net systime ui_status esp_timer nvs_flash)
