idf_component_register(SRCS "sd_manage.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_common
                       PRIV_REQUIRES storage fatfs sdmmc esp_timer heap)
