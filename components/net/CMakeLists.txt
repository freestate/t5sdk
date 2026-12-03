idf_component_register(SRCS "net_wifi.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_wifi esp_netif esp_event
                       PRIV_REQUIRES board esp_driver_gpio nvs_flash esp_timer lwip espressif__esp_wifi_remote espressif__esp_hosted)
