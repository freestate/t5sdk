# hello_lvgl — minimal LVGL app on the Tab5 SDK: tap, type (touch or Tab5 Keyboard), rotate.
cmake_minimum_required(VERSION 3.16)
# SDK components this app uses (list only what you need: each component brings its
# managed dependencies, e.g. net -> esp_hosted, which runs at boot once linked)
set(SDK "${CMAKE_CURRENT_LIST_DIR}/../../components")
set(EXTRA_COMPONENT_DIRS ${SDK}/board ${SDK}/display ${SDK}/touch ${SDK}/imu ${SDK}/kbd ${SDK}/systime
                         ${SDK}/tab5 ${SDK}/tab5_lvgl)
# build only what main needs (otherwise every SDK component - and esp_hosted
# with its boot-time constructor - would be linked into every app)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(hello_lvgl)
