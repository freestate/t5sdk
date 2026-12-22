# wifi_ntp — Wi-Fi through the ESP32-C6, network time, RTC. LVGL status page.
cmake_minimum_required(VERSION 3.16)
set(SDK "${CMAKE_CURRENT_LIST_DIR}/../../components")
set(EXTRA_COMPONENT_DIRS ${SDK}/board ${SDK}/display ${SDK}/touch ${SDK}/imu ${SDK}/kbd ${SDK}/systime
                         ${SDK}/tab5 ${SDK}/tab5_lvgl ${SDK}/net ${SDK}/storage)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(wifi_ntp)
