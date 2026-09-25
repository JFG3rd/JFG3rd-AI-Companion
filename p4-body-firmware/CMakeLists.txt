cmake_minimum_required(VERSION 3.16.0)

# PlatformIO drives this build (see platformio.ini); it finds components/ and
# src/ on its own, and adds the PlatformIO libraries (lib/, ../shared/firmware,
# ArduinoJson) to the src component. A plain `idf.py build` is not supported:
# it would not see those libraries.

# Firmware version reported by esp_app_get_description()->version.
# Keep in step with config::FIRMWARE_VERSION in include/Config.h.
set(PROJECT_VER "0.1.0")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(p4-body-firmware)
