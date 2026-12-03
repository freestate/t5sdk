# Tab5 diagnostics — power-on self-test (POST) app built on the tm5os SDK components
cmake_minimum_required(VERSION 3.16)

# SDK components (board, display, touch, kbd, imu, audio, camera, net, systime, tab5_lvgl)
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../components")

# PROJECT_VER comes from `git describe` (e.g. v0.1.0 on a release tag).
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(tm5os)
