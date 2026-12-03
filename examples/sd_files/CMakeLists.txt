# sd_files — microSD (FAT) and internal flash (LittleFS) through the storage component.
cmake_minimum_required(VERSION 3.16)
set(SDK "${CMAKE_CURRENT_LIST_DIR}/../../components")
set(EXTRA_COMPONENT_DIRS ${SDK}/board ${SDK}/display ${SDK}/touch ${SDK}/imu ${SDK}/kbd ${SDK}/systime
                         ${SDK}/tab5 ${SDK}/storage)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(sd_files)
