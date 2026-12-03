idf_component_register(SRCS "bmi270_accel.c" "orientation.c"
                       INCLUDE_DIRS "include"
                       REQUIRES board
                       PRIV_REQUIRES esp_timer)
