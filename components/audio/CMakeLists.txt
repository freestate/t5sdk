set(srcs)
set(priv_reqs board esp_driver_i2s esp_driver_i2c)
if(CONFIG_AUDIO_BACKEND_CODEC_DEV)
    list(APPEND srcs "audio_codec_dev.c")
    list(APPEND priv_reqs espressif__esp_codec_dev)
else()
    list(APPEND srcs "audio_native.c")
endif()
idf_component_register(SRCS ${srcs}
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES ${priv_reqs})
