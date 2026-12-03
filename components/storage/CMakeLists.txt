idf_component_register(SRCS "storage_sd.c" "storage_flash.c" "storage_nvs.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_driver_sdmmc sdmmc fatfs
                       PRIV_REQUIRES board nvs_flash esp_partition joltwallet__littlefs)
