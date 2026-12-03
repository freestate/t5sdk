# audio_loop — tone, record, play back: blocking audio in a worker task, LVGL UI.
cmake_minimum_required(VERSION 3.16)
set(SDK "${CMAKE_CURRENT_LIST_DIR}/../../components")
set(EXTRA_COMPONENT_DIRS ${SDK}/board ${SDK}/display ${SDK}/touch ${SDK}/imu ${SDK}/kbd ${SDK}/systime
                         ${SDK}/tab5 ${SDK}/tab5_lvgl ${SDK}/audio)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(audio_loop)
