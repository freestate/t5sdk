# tm5os — M5Stack Tab5 power-on self-test (POST) firmware
cmake_minimum_required(VERSION 3.16)

# PROJECT_VER comes from `git describe` (e.g. v0.1.0 on a release tag).
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(tm5os)
