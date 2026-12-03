set(srcs)
set(priv_reqs board esp_timer nvs_flash)
if(CONFIG_CAMERA_BACKEND_ESP_VIDEO)
    list(APPEND srcs "camera_esp_video.c")
    list(APPEND priv_reqs espressif__esp_video espressif__esp_cam_sensor)
else()
    list(APPEND srcs "camera_native.c")
endif()
idf_component_register(SRCS ${srcs}
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES ${priv_reqs})
