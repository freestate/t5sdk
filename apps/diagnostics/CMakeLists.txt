# Tab5 diagnostics — power-on self-test (POST) app built on the t5sdk SDK components
cmake_minimum_required(VERSION 3.16)

# SDK components used by the diagnostics app (explicit list: each one brings its
# managed dependencies into the build)
set(SDK "${CMAKE_CURRENT_LIST_DIR}/../../components")
set(EXTRA_COMPONENT_DIRS ${SDK}/board ${SDK}/display ${SDK}/touch ${SDK}/imu ${SDK}/kbd ${SDK}/systime
                         ${SDK}/audio ${SDK}/camera ${SDK}/net ${SDK}/storage ${SDK}/sd_manage)

# PROJECT_VER comes from `git describe` (e.g. v0.1.0 on a release tag).
# build only what main needs (otherwise every SDK component - and esp_hosted
# with its boot-time constructor - would be linked into every app)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(t5sdk_diagnostics)
