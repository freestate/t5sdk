idf_component_register(SRCS "test_audio.c" "test_camera.c"
                       INCLUDE_DIRS "include"
                       REQUIRES probes
                       PRIV_REQUIRES audio camera ui_status esp_timer nvs_flash)
