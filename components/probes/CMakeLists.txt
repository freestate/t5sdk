idf_component_register(SRCS "post_report.c" "post_runner.c"
                            "probe_core.c" "probe_i2c.c" "probe_c6.c" "probe_optional.c" "probe_imu.c" "probe_board.c" "probe_live.c"
                       INCLUDE_DIRS "include"
                       REQUIRES board
                       PRIV_REQUIRES imu touch kbd esp_driver_tsens esp_partition esp_app_format esp_psram esp_mm spi_flash esp_timer esp_driver_sdmmc sdmmc
                                     esp_driver_gpio esp_driver_i2c esp_hw_support efuse)
