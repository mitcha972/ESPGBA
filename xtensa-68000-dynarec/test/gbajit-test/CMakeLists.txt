# Standalone ESP32-S3 gpSP frontend. Keep the existing Xtensa dynarec enabled
# for ordinary builds too; its core and cache configuration remain unchanged.
cmake_minimum_required(VERSION 3.16)
set(ENV{GBAJIT} "1")
# Build only this application and its dependencies. PSRAM's startup hooks must
# remain included even though the frontend allocates it through heap APIs.
set(COMPONENTS main esp_psram)
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../components/xjit" "${CMAKE_CURRENT_LIST_DIR}/components")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(gbajit-test)
