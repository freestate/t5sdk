# camera_view — camera live view drawn straight into the frame buffer (no LVGL).
cmake_minimum_required(VERSION 3.16)
set(SDK "${CMAKE_CURRENT_LIST_DIR}/../../components")
# tab5 needs board, display, touch, imu, kbd and systime; camera is the one this example adds,
# storage only for storage_nvs_init() (the camera's white balance lives in NVS)
set(EXTRA_COMPONENT_DIRS ${SDK}/board ${SDK}/display ${SDK}/touch ${SDK}/imu ${SDK}/kbd ${SDK}/systime
                         ${SDK}/tab5 ${SDK}/camera ${SDK}/storage)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(camera_view)
