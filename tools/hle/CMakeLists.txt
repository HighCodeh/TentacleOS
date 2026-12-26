# Copyright (c) 2025 HIGH CODE LLC
#
# TentacleOS is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# TentacleOS is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

cmake_minimum_required(VERSION 3.16)
project(TentacleOS_HLE C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(FIRMWARE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(HLE_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include")
set(HLE_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")
set(HLE_ASSETS_DIR "${FIRMWARE_ROOT}/firmware_p4/temp")
set(HLE_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")

set(HLE_VERSION_INFO_FILE "${FIRMWARE_ROOT}/common/metadata/version_info.txt")
file(STRINGS "${HLE_VERSION_INFO_FILE}" FW_VERSION LIMIT_COUNT 1)
string(STRIP "${FW_VERSION}" FW_VERSION)
configure_file("${FIRMWARE_ROOT}/common/metadata/ota_version.h.in"
               "${HLE_GENERATED_DIR}/ota_version.h" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${HLE_VERSION_INFO_FILE}")

# ── Collect firmware component include dirs ───────────────────────────────────
function(collect_firmware_includes TARGET_DIR OUTPUT_VAR)
    set(_includes "")
    file(GLOB_RECURSE _dirs CONFIGURE_DEPENDS LIST_DIRECTORIES true
        "${TARGET_DIR}/components/*/include")
    foreach(_dir ${_dirs})
        list(APPEND _includes ${_dir})
    endforeach()
    set(${OUTPUT_VAR} ${_includes} PARENT_SCOPE)
endfunction()
collect_firmware_includes("${FIRMWARE_ROOT}/firmware_c5" C5_INCLUDES)
collect_firmware_includes("${FIRMWARE_ROOT}/firmware_p4" P4_INCLUDES)
# flipper_subghz keeps its upstream headers private (blocks/math.h would shadow <math.h>).
set(P4_FLIPPER_SUBGHZ_DIR "${FIRMWARE_ROOT}/firmware_p4/components/Service/flipper_subghz")
list(FILTER P4_INCLUDES EXCLUDE REGEX "/Service/flipper_subghz/(compat|upstream)(/.*)?$")
include_directories(SYSTEM
    "${FIRMWARE_ROOT}/common/crypto"
    "${FIRMWARE_ROOT}/common/metadata"
    "${FIRMWARE_ROOT}/common/ota_recovery"
    "${FIRMWARE_ROOT}/common/rf_audio")

function(collect_firmware_sources TARGET_DIR PATTERN OUTPUT_VAR)
    file(GLOB_RECURSE _sources CONFIGURE_DEPENDS "${TARGET_DIR}/${PATTERN}")
    set(${OUTPUT_VAR} ${_sources} PARENT_SCOPE)
endfunction()

# ── C5 firmware sources ──────────────────────────────────────────────────────
collect_firmware_sources("${FIRMWARE_ROOT}/firmware_c5" "components/Core/*.c" C5_CORE_SRC)
collect_firmware_sources("${FIRMWARE_ROOT}/firmware_c5" "main/*.c" C5_MAIN_SRC)
collect_firmware_sources("${FIRMWARE_ROOT}/firmware_c5" "components/Drivers/*.c" C5_DRV)
collect_firmware_sources("${FIRMWARE_ROOT}/firmware_c5" "components/Service/*.c" C5_SVC)
collect_firmware_sources("${FIRMWARE_ROOT}/firmware_c5" "components/Drivers/*/*.c" C5_DRV_DEEP)
collect_firmware_sources("${FIRMWARE_ROOT}/firmware_c5" "components/Service/*/*.c" C5_SVC_DEEP)

# ── P4 firmware sources ──────────────────────────────────────────────────────
collect_firmware_sources("${FIRMWARE_ROOT}/firmware_p4" "components/Core/*.c" P4_CORE_SRC)
collect_firmware_sources("${FIRMWARE_ROOT}/firmware_p4" "main/*.c" P4_MAIN_SRC)
collect_firmware_sources("${FIRMWARE_ROOT}/firmware_p4" "components/Drivers/*.c" P4_DRV)
collect_firmware_sources("${FIRMWARE_ROOT}/firmware_p4" "components/Drivers/*/*.c" P4_DRV_DEEP)
collect_firmware_sources("${FIRMWARE_ROOT}/firmware_p4" "components/Service/*.c" P4_SVC)
collect_firmware_sources("${FIRMWARE_ROOT}/firmware_p4" "components/Service/*/*.c" P4_SVC_DEEP)
collect_firmware_sources("${FIRMWARE_ROOT}/firmware_p4" "components/Applications/*.c" P4_APP)
collect_firmware_sources("${FIRMWARE_ROOT}/firmware_p4" "components/Applications/*/*.c" P4_APP_DEEP)
collect_firmware_sources("${FIRMWARE_ROOT}/firmware_p4" "components/Applications/*/*/*.c" P4_APP_DEEP2)

# ── Dependencies ─────────────────────────────────────────────────────────────
include(FetchContent)

file(GLOB_RECURSE HLE_ASSET_SOURCES CONFIGURE_DEPENDS "${FIRMWARE_ROOT}/firmware_p4/assets/*")
set(HLE_ASSETS_STAMP "${HLE_ASSETS_DIR}/.hle_assets_stamp")
add_custom_command(
    OUTPUT ${HLE_ASSETS_STAMP}
    COMMAND bash "${FIRMWARE_ROOT}/tools/png_to_bin/png_conversor_to_bin.sh"
    COMMAND ${CMAKE_COMMAND} -E touch ${HLE_ASSETS_STAMP}
    WORKING_DIRECTORY "${FIRMWARE_ROOT}/firmware_p4"
    DEPENDS ${HLE_ASSET_SOURCES} "${FIRMWARE_ROOT}/tools/png_to_bin/png_conversor_to_bin.sh"
    COMMENT "Generating HLE LVGL assets"
)
add_custom_target(hle_assets DEPENDS ${HLE_ASSETS_STAMP})

# cJSON
set(ENABLE_CJSON_TEST OFF CACHE BOOL "Build cJSON tests" FORCE)
set(ENABLE_CJSON_UNINSTALL OFF CACHE BOOL "Create cJSON uninstall target" FORCE)
set(ENABLE_TARGET_EXPORT OFF CACHE BOOL "Export cJSON CMake targets" FORCE)
set(CJSON_OVERRIDE_BUILD_SHARED_LIBS ON CACHE BOOL "Override cJSON library type" FORCE)
set(CJSON_BUILD_SHARED_LIBS OFF CACHE BOOL "Build cJSON as a shared library" FORCE)
FetchContent_Declare(cjson GIT_REPOSITORY https://github.com/DaveGamble/cJSON.git GIT_TAG c859b25da02955fef659d658b8f324b5cde87be3) # v1.7.19
# cJSON 1.7.19 still declares a 3.0 minimum, predating CMake 4's removal of pre-3.5 compatibility.
set(_hle_saved_policy_minimum "${CMAKE_POLICY_VERSION_MINIMUM}")
if(NOT DEFINED CMAKE_POLICY_VERSION_MINIMUM OR CMAKE_POLICY_VERSION_MINIMUM VERSION_LESS 3.5)
    set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
endif()
FetchContent_MakeAvailable(cjson)
if(_hle_saved_policy_minimum STREQUAL "")
    unset(CMAKE_POLICY_VERSION_MINIMUM)
else()
    set(CMAKE_POLICY_VERSION_MINIMUM "${_hle_saved_policy_minimum}")
endif()
unset(_hle_saved_policy_minimum)

FetchContent_Declare(googletest GIT_REPOSITORY https://github.com/google/googletest.git GIT_TAG v1.14.0)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

set(LV_BUILD_CONF_DIR "${HLE_INCLUDE_DIR}" CACHE PATH "Directory containing the HLE lv_conf.h" FORCE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "Build LVGL demos" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "Build LVGL examples" FORCE)
set(CONFIG_LV_USE_THORVG_INTERNAL OFF CACHE BOOL "Build LVGL's internal ThorVG" FORCE)
FetchContent_Declare(lvgl GIT_REPOSITORY https://github.com/lvgl/lvgl.git GIT_TAG v9.4.0)
FetchContent_MakeAvailable(lvgl)

option(HLE_BUILD_INTERACTIVE "Build the SDL2 High Boy simulator" ON)
if(HLE_BUILD_INTERACTIVE)
    find_package(SDL2 REQUIRED)
    find_package(OpenSSL REQUIRED COMPONENTS Crypto)
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()
add_compile_definitions(HLE_BUILD)
add_compile_options(-Wall -Wextra -Wno-unused-parameter -Wno-unused-variable
    -Wno-sign-compare -Wno-missing-field-initializers -fno-strict-aliasing)
set(HLE_FS_WRAP_OPTIONS
    -Wl,--wrap=fopen
    -Wl,--wrap=stat
    -Wl,--wrap=opendir
    -Wl,--wrap=mkdir
    -Wl,--wrap=access
    -Wl,--wrap=remove
    -Wl,--wrap=rename
    -Wl,--wrap=unlink
)

# ── Libraries ────────────────────────────────────────────────────────────────
file(GLOB_RECURSE HLE_SRC CONFIGURE_DEPENDS "${HLE_SRC_DIR}/*.cpp")
list(FILTER HLE_SRC EXCLUDE REGEX ".*main\\.cpp$")        # main is for interactive only
list(FILTER HLE_SRC EXCLUDE REGEX ".*lv_port.*\\.cpp$")   # lv_port needs display context
list(FILTER HLE_SRC EXCLUDE REGEX ".*hle_kernel.*\\.cpp$") # kernel needs LVGL + bridge
add_library(hle_shims STATIC ${HLE_SRC})
target_include_directories(hle_shims PUBLIC ${HLE_INCLUDE_DIR} ${P4_INCLUDES})
target_compile_options(hle_shims PRIVATE -Wno-pmf-conversions)
target_compile_definitions(hle_shims PRIVATE HLE_ASSETS_DIR="${HLE_ASSETS_DIR}")

add_library(firmware_c5 STATIC
    ${C5_CORE_SRC} ${C5_MAIN_SRC} ${C5_DRV} ${C5_DRV_DEEP} ${C5_SVC} ${C5_SVC_DEEP}
)

# C5 hardware transports and network services require ESP-IDF/NimBLE/lwIP stacks.
# HLE provides its own in-memory SPI bridge and compiles P4 proxy clients instead.
get_target_property(_c5_srcs firmware_c5 SOURCES)
list(FILTER _c5_srcs EXCLUDE REGEX ".*/host_link/host_web\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/captive_portal/.*\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/network_time/.*\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/spi_bridge/bt_dispatcher\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/firmware_c5/main/.*\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*bluetooth_service\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*wifi_service\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/host_link/host_link_gatt\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/spi_bridge/spi_bridge\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/ota/.*\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/console/.*\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/dns_server/.*\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/esp_now/.*\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/http_server/.*\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/meshtastic/.*\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/meshcore/.*\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/sd_card/.*\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/storage_vfs/vfs_sdcard\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/spi_slave/spi_slave_driver\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/spi_bridge/hb_muse_c5_service\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/spi_bridge/wifi_dispatcher\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/muse_port/.*\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/ethernet_router/.*\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/grok_wifi/.*\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/mqtt_bridge/.*\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/wifi/wifi_host_probe\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/wifi/wifi_udp_scan\\.c$")
# Not part of the C5 firmware build since the High Boy V2.03 pin map.
list(FILTER _c5_srcs EXCLUDE REGEX ".*/Drivers/buttons_gpio/.*\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/Drivers/i2c_init/.*\\.c$")
list(FILTER _c5_srcs EXCLUDE REGEX ".*/Drivers/spi/.*\\.c$")
set_target_properties(firmware_c5 PROPERTIES SOURCES "${_c5_srcs}")
target_include_directories(firmware_c5 SYSTEM PRIVATE ${HLE_INCLUDE_DIR} ${C5_INCLUDES} ${cjson_SOURCE_DIR} ${HLE_GENERATED_DIR})
target_compile_options(firmware_c5 PRIVATE -Wno-implicit-function-declaration)

add_library(firmware_p4 STATIC
    ${P4_CORE_SRC} ${P4_MAIN_SRC}
    ${P4_DRV} ${P4_DRV_DEEP} ${P4_SVC} ${P4_SVC_DEEP}
    ${P4_APP} ${P4_APP_DEEP} ${P4_APP_DEEP2}
)
target_include_directories(firmware_p4 SYSTEM PRIVATE ${HLE_INCLUDE_DIR} ${P4_INCLUDES} ${HLE_GENERATED_DIR}
    "${FIRMWARE_ROOT}/common/crypto")
target_include_directories(firmware_p4 SYSTEM PRIVATE ${cjson_SOURCE_DIR} ${lvgl_SOURCE_DIR}/src)
target_compile_options(firmware_p4 PRIVATE -Wno-implicit-function-declaration)
target_link_libraries(firmware_p4 PUBLIC lvgl)

# P4: exclude hardware drivers and transports that need deep external stacks
get_target_property(_p4_srcs firmware_p4 SOURCES)
list(FILTER _p4_srcs EXCLUDE REGEX ".*spi_bridge_phy.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*c5_flasher.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*bad_usb.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/Service/host_link/.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/Drivers/usb_app_host/.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/Service/sdr_spectrum/.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/Service/media_player/.*\\.c$")
list(APPEND _p4_srcs
    "${FIRMWARE_ROOT}/firmware_p4/components/Service/media_player/mp4_meta.c"
    "${FIRMWARE_ROOT}/firmware_p4/components/Service/media_player/speaker_catalog.c")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/Service/authenticator/.*\\.c$")
# WiFi application backends (need esp_wifi/lwIP) and their UI screens
list(FILTER _p4_srcs EXCLUDE REGEX ".*/Applications/wifi/.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/ui/screens/wifi/.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/ui/screens/connect_wifi/.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*tusb.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/nfc/.*/nfc_crypto\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/nfc/.*/mf_desfire\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/nfc/.*/mf_ultralight\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/nfc/.*/t2t_emu\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/Service/port_scanner/.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/tusb_desc/tusb_desc\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*ys_rfid2.*hal.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*storage_vfs/vfs_sdcard.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*storage_vfs/vfs_spiffs.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*storage_vfs/vfs_littlefs.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*storage_vfs/vfs_ramfs.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*console/.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*ota/.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*sd_card/sd_card_(init|info)\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*lv_port_disp\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*lv_port_touch\\.c$")
# SoC-register, I2S, PCNT, USB, codec and native app-loader code; hle_stub_platform.c reports it absent.
list(FILTER _p4_srcs EXCLUDE REGEX ".*/Drivers/pins/board_pins\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/Drivers/st25r3916/hal/hb_nfc_(spi|v_rx)\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/Drivers/qmi8658a/.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/Drivers/lf_rfid/.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/Drivers/audio_i2s/.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/Drivers/usb_ethernet/usb_ethernet\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/power_manager/power_manager_usb\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/storage_vfs/usb_msc\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/boot_sound/boot_sound\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/ui/screens/audio/(mp3_player|spectrum)_ui\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/ui/screens/badusb/usb_mouse_ui\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/ui/screens/video/media_thumb\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/app_runtime/tos_elf\\.c$")
# Not part of the P4 firmware build: unused driver and the mquickjs host generator.
list(FILTER _p4_srcs EXCLUDE REGEX ".*/Drivers/drv2605l/.*\\.c$")
list(FILTER _p4_srcs EXCLUDE REGEX ".*/mquickjs/mqjs_stdlib\\.c$")
set_target_properties(firmware_p4 PROPERTIES SOURCES "${_p4_srcs}")
set(_p4_gameboy_srcs ${_p4_srcs})
list(FILTER _p4_gameboy_srcs INCLUDE REGEX "/Applications/gameboy/")
set_property(SOURCE ${_p4_gameboy_srcs} APPEND PROPERTY COMPILE_DEFINITIONS
    ENABLE_SOUND=1 MINIGB_APU_AUDIO_FORMAT_S16SYS)
set(_p4_app_runtime_srcs ${_p4_srcs})
list(FILTER _p4_app_runtime_srcs INCLUDE REGEX "/Service/app_runtime/")
set_property(SOURCE ${_p4_app_runtime_srcs} APPEND PROPERTY COMPILE_DEFINITIONS ESP_PLATFORM)
set(_p4_flipper_srcs ${_p4_srcs})
list(FILTER _p4_flipper_srcs INCLUDE REGEX "/Service/flipper_subghz/")
set_property(SOURCE ${_p4_flipper_srcs} APPEND PROPERTY INCLUDE_DIRECTORIES
    "${P4_FLIPPER_SUBGHZ_DIR}/compat"
    "${P4_FLIPPER_SUBGHZ_DIR}/upstream"
    "${P4_FLIPPER_SUBGHZ_DIR}/upstream/lib/subghz")

# ── Tests ────────────────────────────────────────────────────────────────────
enable_testing()
file(GLOB_RECURSE TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
add_executable(hle_tests ${TEST_SOURCES})
target_link_libraries(hle_tests PRIVATE hle_shims GTest::gtest_main pthread)
target_include_directories(hle_tests PRIVATE ${HLE_INCLUDE_DIR})
target_link_options(hle_tests PRIVATE ${HLE_FS_WRAP_OPTIONS})
include(GoogleTest)
gtest_discover_tests(hle_tests)

# ── Interactive ──────────────────────────────────────────────────────────────
if(HLE_BUILD_INTERACTIVE)
    set(INTERACTIVE_SRC
        "${HLE_SRC_DIR}/main.cpp"
        "${HLE_SRC_DIR}/hal/lv_port_disp_hle.cpp"
        "${HLE_SRC_DIR}/hal/hle_kernel.cpp"
        "${HLE_SRC_DIR}/hal/hle_stub_system.cpp"
        "${HLE_SRC_DIR}/hal/hle_stub_ui_wifi.cpp"
        "${HLE_SRC_DIR}/hal/hle_stub_dispatchers.cpp"
        "${HLE_SRC_DIR}/hal/hle_stub_platform.c"
        "${HLE_SRC_DIR}/hal/hle_stub_unavailable.c"
    )
    add_executable(hle_interactive ${INTERACTIVE_SRC})
    set_property(SOURCE "${HLE_SRC_DIR}/hal/hle_stub_platform.c" "${HLE_SRC_DIR}/hal/hle_stub_unavailable.c"
        APPEND PROPERTY COMPILE_DEFINITIONS ESP_PLATFORM)
    set(HLE_LISTENING_GIF "${FIRMWARE_ROOT}/firmware_p4/assets/animations/subghz_listening.gif")
    set_property(SOURCE "${HLE_SRC_DIR}/hal/hle_stub_platform.c" APPEND PROPERTY COMPILE_DEFINITIONS
        HLE_LISTENING_GIF="${HLE_LISTENING_GIF}")
    set_property(SOURCE "${HLE_SRC_DIR}/hal/hle_stub_platform.c" APPEND PROPERTY OBJECT_DEPENDS "${HLE_LISTENING_GIF}")
    target_include_directories(hle_interactive PRIVATE ${HLE_INCLUDE_DIR} ${HLE_GENERATED_DIR})
    target_include_directories(hle_interactive SYSTEM PRIVATE ${P4_INCLUDES} ${lvgl_SOURCE_DIR} ${lvgl_SOURCE_DIR}/src
        "${FIRMWARE_ROOT}/common/crypto" "${FIRMWARE_ROOT}/common/metadata" "${FIRMWARE_ROOT}/common/ota_recovery")
    target_compile_definitions(hle_interactive PRIVATE HLE_ASSETS_DIR="${HLE_ASSETS_DIR}")
    target_link_options(hle_interactive PRIVATE ${HLE_FS_WRAP_OPTIONS})
    target_link_libraries(hle_interactive PRIVATE firmware_p4 firmware_c5 hle_shims lvgl SDL2::SDL2 pthread cjson
        OpenSSL::Crypto)
    add_dependencies(hle_interactive hle_assets)
    message(STATUS "SDL2 found — hle_interactive enabled")
endif()
