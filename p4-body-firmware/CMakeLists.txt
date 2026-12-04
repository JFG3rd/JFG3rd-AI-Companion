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

# esp_ipa: strip the stale dummy sensor-tuning object (from SpectraLab-P4). The prebuilt
# libesp_ipa.a ships an esp_video_ipa_config.c.obj from Espressif's test JSON that wins the link
# over the one tools/generate_esp_ipa_config.py makes for our sensors: then the ISP gets no tuning,
# white balance is never set and VIDIOC_STREAMON fails. Must run after project(): the component
# manager restores managed_components/ during configure. Check after a build:
#   grep esp_ipa_pipeline_get_config .pio/build/<env>/firmware.map   (must be libespressif__esp_ipa.a)
file(GLOB _ipa_prebuilt_libs
     "${CMAKE_SOURCE_DIR}/managed_components/espressif__esp_ipa/lib/*/*/libesp_ipa.a")
foreach(_ipa_lib ${_ipa_prebuilt_libs})
    execute_process(COMMAND "${CMAKE_AR}" t "${_ipa_lib}"
                    OUTPUT_VARIABLE _ipa_members ERROR_QUIET)
    if(_ipa_members MATCHES "esp_video_ipa_config\\.c\\.obj")
        execute_process(COMMAND "${CMAKE_AR}" d "${_ipa_lib}" esp_video_ipa_config.c.obj)
        message(STATUS "esp_ipa: stripped stale esp_video_ipa_config.c.obj from ${_ipa_lib}")
    endif()
endforeach()
