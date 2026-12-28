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

set(VERSION_META_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../common/metadata")
if(NOT EXISTS "${VERSION_META_DIR}/version_info.txt")
  set(VERSION_META_DIR "${CMAKE_CURRENT_LIST_DIR}/../../common/metadata")
endif()
set(VERSION_INFO_FILE "${VERSION_META_DIR}/version_info.txt")
file(STRINGS "${VERSION_INFO_FILE}" FW_VERSION LIMIT_COUNT 1)
string(STRIP "${FW_VERSION}" FW_VERSION)
set(GENERATED_VERSION_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
configure_file("${VERSION_META_DIR}/ota_version.h.in"
               "${GENERATED_VERSION_DIR}/ota_version.h" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${VERSION_INFO_FILE}")

if(NOT PYTHON)
  find_program(PYTHON NAMES python3 python REQUIRED)
endif()
set(ASSETS_CONTRACT_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/../../../tools/highboy/assets_contract.py")
set(ASSETS_CONTRACT_HEADER "${GENERATED_VERSION_DIR}/assets_contract.h")
set(ASSETS_CONTRACT_ARGS
    --header "${ASSETS_CONTRACT_HEADER}"
    "${CMAKE_CURRENT_LIST_DIR}/../../assets")
if(CMAKE_HOST_WIN32)
  list(APPEND ASSETS_CONTRACT_ARGS --extra
       "${CMAKE_CURRENT_LIST_DIR}/../../../tools/png_to_bin/png_conversor_to_bin.ps1")
else()
  list(APPEND ASSETS_CONTRACT_ARGS --extra
       "${CMAKE_CURRENT_LIST_DIR}/../../../tools/png_to_bin/png_conversor_to_bin.sh")
endif()
execute_process(
  COMMAND "${PYTHON}" "${ASSETS_CONTRACT_SCRIPT}" ${ASSETS_CONTRACT_ARGS}
  RESULT_VARIABLE ASSETS_CONTRACT_RESULT)
if(NOT ASSETS_CONTRACT_RESULT EQUAL 0)
  message(FATAL_ERROR "Could not generate the High Boy assets contract")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/app_runtime/trust_keys.cmake")

file(GLOB_RECURSE SD_CARD_SERVICE_SRCS "sd_card/*.c")
file(GLOB_RECURSE CONSOLE_SERVICE_SRCS "console/*.c")
file(GLOB_RECURSE CONSOLE_COMMANDS_SRCS "console/commands/*.c")
file(GLOB_RECURSE C5_FLASHER_SRCS "c5_flasher/*.c")
file(GLOB_RECURSE LVGL_SRCS "lvgl/*.c")
file(GLOB_RECURSE SPI_BRIDGE_SRCS "spi_bridge/*.c")
file(GLOB_RECURSE BRIDGE_MANAGER_SRCS "bridge_manager/*.c")
file(GLOB_RECURSE BT_SERVICE_SRCS "bluetooth/*.c")
file(GLOB_RECURSE HOST_LINK_SRCS "host_link/*.c")
file(GLOB_RECURSE APP_RUNTIME_SRCS "app_runtime/*.c")
file(GLOB_RECURSE STORAGE_API_SRCS "storage_api/*.c")
# storage_vfs/*.c includes usb_msc.c (expose the SD as a USB drive). NOTE: adding
# a new .c under storage_vfs requires a CMake reconfigure to re-run this glob.
file(GLOB_RECURSE STORAGE_VFS_SRCS "storage_vfs/*.c")
file(GLOB_RECURSE STORAGE_ASSETS_SRCS "storage_assets/*.c")

set(SCRIPT_JS_DIR "${CMAKE_CURRENT_LIST_DIR}/script_engine/mquickjs")
set(SCRIPT_LUA_DIR "${CMAKE_CURRENT_LIST_DIR}/script_engine/lua/src")
set(SCRIPT_LUA_SRCS
    lapi.c lcode.c lctype.c ldebug.c ldo.c ldump.c lfunc.c lgc.c llex.c
    lmem.c lobject.c lopcodes.c lparser.c lstate.c lstring.c ltable.c
    ltm.c lundump.c lvm.c lzio.c lauxlib.c lbaselib.c ltablib.c
    lstrlib.c lmathlib.c lutf8lib.c)
list(TRANSFORM SCRIPT_LUA_SRCS PREPEND "${SCRIPT_LUA_DIR}/")
set(SCRIPT_JS_SRCS
    "${SCRIPT_JS_DIR}/mquickjs.c" "${SCRIPT_JS_DIR}/dtoa.c"
    "${SCRIPT_JS_DIR}/libm.c" "${SCRIPT_JS_DIR}/cutils.c")
set(SCRIPT_ENGINE_SRCS
    "script_engine/script_engine.c" "script_engine/script_bindings.c"
    ${SCRIPT_LUA_SRCS} ${SCRIPT_JS_SRCS})

include("${CMAKE_CURRENT_LIST_DIR}/authenticator/sources.cmake")

idf_component_register(SRCS
  "authenticator/auth_crypto.c"
  "authenticator/auth_otp.c"
  "authenticator/auth_vault.c"
  "authenticator/auth_accounts.c"
  "authenticator/auth_fido.c"
  "authenticator/auth_service.c"
  ${AUTH_UPSTREAM_SOURCES}
  "nfc_emv/nfc_emv_service.c"
  "nfc_config/nfc_config_service.c"
  "nfc_profile/nfc_profile.c"
  "nfc_profile/nfc_profile_catalog.c"
  "nfc_p2p/nfc_p2p_service.c"
  "rfid_store/rfid_store.c"
  "rfid/rfid_reader.c"
  "rfid/rfid_em4100.c"
  "rfid/rfid_bits.c"
  "rfid/rfid_modem.c"
  "rfid/rfid_protocol.c"
  "rfid/rfid_program.c"
  "rfid/rfid_config.c"
  "rfid/rfid_timing.c"
  "rfid/rfid_text.c"
  "rfid/rfid_file.c"
  "rfid/rfid_favorites.c"
  "rfid/rfid_service.c"
  "rfid/protocols/rfid_awid.c"
  "rfid/protocols/rfid_electra.c"
  "rfid/protocols/rfid_em4100.c"
  "rfid/protocols/rfid_fdx_a.c"
  "rfid/protocols/rfid_fdx_b.c"
  "rfid/protocols/rfid_gallagher.c"
  "rfid/protocols/rfid_gproxii.c"
  "rfid/protocols/rfid_h10301.c"
  "rfid/protocols/rfid_hid_ex_generic.c"
  "rfid/protocols/rfid_hid_generic.c"
  "rfid/protocols/rfid_idteck.c"
  "rfid/protocols/rfid_indala224.c"
  "rfid/protocols/rfid_indala26.c"
  "rfid/protocols/rfid_insta_fob.c"
  "rfid/protocols/rfid_io_prox_xsf.c"
  "rfid/protocols/rfid_jablotron.c"
  "rfid/protocols/rfid_keri.c"
  "rfid/protocols/rfid_nexwatch.c"
  "rfid/protocols/rfid_noralsy.c"
  "rfid/protocols/rfid_pac_stanley.c"
  "rfid/protocols/rfid_paradox.c"
  "rfid/protocols/rfid_pyramid.c"
  "rfid/protocols/rfid_securakey.c"
  "rfid/protocols/rfid_viking.c"
  "media_player/media_player.c"
  "media_player/speaker_catalog.c"
  "media_player/audio_spectrum_math.c"
  "media_player/mic_recording_codec.c"
  "media_player/mic_recording_capture.c"
  "media_player/mic_recording_buffer.c"
  "media_player/mic_recording_playback.c"
  "media_player/mic_recording_store.c"
  "media_player/mp4_meta.c"
  "subghz_capture/subghz_capture.c"
  "wallpaper/wallpaper_codec.c"
  "wallpaper/wallpaper_stream.c"
  "rf_audio/rf_audio.c"
  "rf_audio/rf_audio_live.c"
  "wifi/wifi_ap_inspect.c"
  "wifi/wifi_signal_tracker.c"
  "usb_app_session/usb_app_session.c"
  "sdr_spectrum/sdr_spectrum.c"
  "sdr_spectrum/sdr_fft.c"
    "ethernet_share/ethernet_share.c"
  "frequency_analyzer/frequency_waterfall.c"
  "frequency_analyzer/frequency_waterfall_plan.c"
  "frequency_analyzer/frequency_waterfall_color.c"
  "frequency_analyzer/frequency_analyzer.c"
  "frequency_analyzer/frequency_analyzer_plan.c"
  "quartermaster/quartermaster_service.c"
  "quartermaster/quartermaster_radio.c"
  "quartermaster/quartermaster_node.c"
  "quartermaster/quartermaster_preferences.c"
  "quartermaster/quartermaster_upload.c"
  "../../../common/quartermaster/qm_logbook.c"
  "wardrive/wardrive.c"
  "wardrive/wardrive_gps.c"
  "imu/imu_motion.c"
  "imu/imu_orientation.c"
  "board_service/board_service.c"
  "haptic/haptic.c"
  ${SCRIPT_ENGINE_SRCS}
  "font/font.c"
  "icons/icons.c"
  "connection_settings/connection_settings.c"
  "port_scanner/port_scanner.c"
  "port_scanner/port_scanner_store.c"
  "wifi/wifi_service.c"
  "wifi/wifi_capture_queue.c"
  "wifi/mac_vendor.c"
  "boot_report/boot_report.c"
  "boot_sound/boot_sound.c"
  "muse/hb_muse_p4_service.c"
  "sys_time/sys_time.c"
  "sys_time/time_sync.c"
  "power_manager/power_manager.c"
  "power_manager/power_sleep.c"
  "power_manager/power_manager_usb.c"
  "power_manager/usb_power.c"

  ${STORAGE_API_SRCS}
  ${STORAGE_VFS_SRCS}
  ${STORAGE_ASSETS_SRCS}

  "ir/ir.c"
  "ir/ir_lease.c"
  "ir/ir_file.c"
  "ir/ir_store.c"
  "ir/ir_ac.c"
  "ir/ir_ac_coolix.c"
  "ir/ir_ac_gree.c"
  "ir/ir_ac_lg.c"
  "ir/ir_ac_midea.c"
  "ir/ir_ac_toshiba.c"
  "ir/ir_ac_haier.c"
  "ir/ir_protocol.c"
  "ir/ir_protocol_nec.c"
  "ir/ir_protocol_nec42.c"
  "ir/ir_protocol_samsung.c"
  "ir/ir_protocol_lg.c"
  "ir/ir_protocol_jvc.c"
  "ir/ir_protocol_denon.c"
  "ir/ir_protocol_panasonic.c"
  "ir/ir_protocol_rca.c"
  "ir/ir_protocol_pioneer.c"
  "ir/ir_protocol_rc6.c"
  "ir/ir_protocol_rc5.c"
  "ir/ir_protocol_sony.c"
  ${LVGL_SRCS}
  ${SD_CARD_SERVICE_SRCS}
  ${CONSOLE_SERVICE_SRCS}
  ${CONSOLE_COMMANDS_SRCS}
  ${C5_FLASHER_SRCS}
  ${SPI_BRIDGE_SRCS}
  ${BRIDGE_MANAGER_SRCS}
  ${BT_SERVICE_SRCS}
  ${HOST_LINK_SRCS}
  ${APP_RUNTIME_SRCS}

  "ota/ota_audit.c"
  "ota/ota_service.c"
  "ota/ota_online.c"

  PRIV_INCLUDE_DIRS ${AUTH_UPSTREAM_INCLUDES}
    "rfid"
  INCLUDE_DIRS
    "quartermaster/include"
  "${VERSION_META_DIR}"
    "authenticator/include"
    "rfid_store/include"
    "rfid/include"
    "media_player/include"
  "subghz_capture/include"
  "wallpaper/include"
  "rf_audio/include"
  "../../../common/rf_audio"
  "usb_app_session/include"
  "sdr_spectrum/include"
  "frequency_analyzer/include"
  "wardrive/include"
  "imu/include"
  "board_service/include"
  "script_engine/include"
  "font/include"
  "icons/include"
  "connection_settings/include"
  "port_scanner/include"
  "wifi/include"
  "boot_report/include"
  "boot_sound/include"
  "muse"
  "sys_time/include"
  "ethernet_share/include"
  "power_manager/include"
  "ir/include"
  "haptic/include"
  "storage_api/include"
  "storage_vfs/include"
  "storage_assets/include"
  "lvgl/include"
  "sd_card/include"
  "console/include"
  "spi_bridge/include"
  "host_link/include"
  "nfc_emv/include"
  "nfc_config/include"
  "nfc_profile/include"
  "nfc_p2p/include"
  "app_runtime/include"
  "c5_flasher/include"
  "bridge_manager/include"
  "bluetooth/include"
  "ota/include"
  "${GENERATED_VERSION_DIR}"




  REQUIRES qm_core qm_storage ota_migration spi_flash bootloader_support esp_rtl_sdr firmware_crypto
    sdmmc
    esp-dsp
    esp_driver_rmt
    esp_driver_sdmmc
    esp_driver_sdspi
    driver  
    vfs
    fatfs
    esp_timer
    esp_common
    Drivers
    Applications
    esp_http_server
    nvs_flash
    lvgl
    esp_lvgl_port
    esp_lcd
    littlefs
    cjson
    console
    argtable3
    app_update
    esp-serial-flasher
    esp_tinyusb
    mbedtls
    esp_hw_support
    espcoredump
    esp_pm
    esp_mm
    libsodium
    resource_mgr
    muse_port
    esp-libhelix-mp3
)

# C5 firmware is NOT embedded in the P4 binary anymore. c5_flasher.c streams the
# C5 app image from the micro-SD at /sdcard/c5/TentacleOS_C5.bin, which frees the
# whole C5 image (~1MB) from the P4 app slot. Both guards stay 0 on purpose; the
# ROM-recovery path (c5_rom_flasher.c) compiles to its graceful stub.
target_compile_definitions(${COMPONENT_LIB} PRIVATE C5_FIRMWARE_EMBEDDED=0)
target_compile_definitions(${COMPONENT_LIB} PRIVATE C5_ROM_IMAGES_EMBEDDED=0)

set_source_files_properties("muse/hb_muse_p4_service.c" PROPERTIES COMPILE_OPTIONS "-Os;-flto=2;-ffat-lto-objects")

# Size optimization and LTO keep both script engines in the existing OTA slots.
target_compile_options(${COMPONENT_LIB} PRIVATE -Os -flto=2 -ffat-lto-objects)

# The bounded port-scan coordinator favors size within the existing OTA slot.
set_source_files_properties("port_scanner/port_scanner.c" PROPERTIES COMPILE_OPTIONS "-Oz")
set_source_files_properties("port_scanner/port_scanner_store.c" PROPERTIES COMPILE_OPTIONS "-Oz")

set_source_files_properties("wifi/mac_vendor.c" PROPERTIES
    COMPILE_OPTIONS "-Oz" COMPILE_DEFINITIONS "MAC_VENDOR_ESPRESSIF_ONLY=1")

if(TOS_APP_HAS_CUSTOM_TRUST)
  target_compile_definitions(${COMPONENT_LIB} PRIVATE TOS_APP_HAS_CUSTOM_TRUST=1)
endif()

set_source_files_properties(${SCRIPT_ENGINE_SRCS} PROPERTIES
    COMPILE_OPTIONS "-I${SCRIPT_JS_DIR};-I${SCRIPT_JS_DIR}/generated;-I${SCRIPT_LUA_DIR};-fno-math-errno;-fno-trapping-math"
    COMPILE_DEFINITIONS "_GNU_SOURCE;LUAI_MAXCCALLS=32")
set_property(SOURCE ${SCRIPT_JS_SRCS} APPEND PROPERTY COMPILE_OPTIONS
    -include stddef.h -Wno-error=format -Wno-error=dangling-pointer)

include("${CMAKE_CURRENT_LIST_DIR}/../Drivers/usb_sdr/compat.cmake")
