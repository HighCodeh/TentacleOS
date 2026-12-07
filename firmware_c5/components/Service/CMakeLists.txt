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

file(GLOB_RECURSE SPI_BRIDGE_SRCS "spi_bridge/*.c")
file(GLOB_RECURSE SD_CARD_SRCS "sd_card/*.c")
file(GLOB_RECURSE MESHTASTIC_SRCS "meshtastic/*.c")
file(GLOB_RECURSE MESHCORE_SRCS "meshcore/*.c")
file(GLOB_RECURSE HOST_LINK_SRCS "host_link/*.c")


idf_component_register(SRCS
  "ethernet_router/ethernet_router.c"
  "board_service/board_service.c"
  "power_manager/power_manager.c"
  "ir_remote/ir_remote.c"
  "mqtt_bridge/mqtt_bridge.c"
  "wifi/wifi_service.c"
  "wifi/wifi_host_probe.c"
  "wifi/wifi_udp_scan.c"
  "wifi/mac_vendor.c"
  "grok_wifi/grok_wifi.c"
  "grok_wifi/grok_wifi_core.c"
  "http_server/http_server_service.c"
  "dns_server/dns_server.c"
  "bluetooth/bluetooth_service.c"

  "storage_api/storage_impl.c"
  "storage_api/storage_init.c"
  "storage_api/storage_read.c"
  "storage_api/storage_write.c"
  "storage_api/storage_mkdir.c"
  "storage_vfs/vfs_auto.c"
  "storage_vfs/vfs_core.c"
  "storage_vfs/vfs_littlefs.c"
  "storage_vfs/vfs_sdcard.c"
  "storage_assets/storage_assets.c"

  "esp_now/service_esp_now.c"
  "ota/ota_service.c"
  "ota/ota_http.c"
  "ota/ota_migration_rpc.c"
  ${SPI_BRIDGE_SRCS}
  ${SD_CARD_SRCS}
  ${MESHTASTIC_SRCS}
  ${MESHCORE_SRCS}
  ${HOST_LINK_SRCS}
  INCLUDE_DIRS
  "ethernet_router/include"
  "board_service/include"
  "power_manager/include"
  "ir_remote/include"
  "mqtt_bridge/include"
  "wifi/include"
  "grok_wifi/include"
  "http_server/include"
  "dns_server/include"
  "bluetooth/include"
  "storage_api/include"
  "storage_vfs/include"
  "storage_assets/include"
  "esp_now/include"
  "spi_bridge/include"
  "sd_card/include"
  "meshtastic/include"
  "meshcore/include"
  "host_link/include"
  "ota/include"
  "${GENERATED_VERSION_DIR}"




  REQUIRES ota_migration spi_flash bootloader_support esp_http_client
    mqtt
    sdmmc
    driver
    esp_driver_rmt
    esp_driver_uart
    muse_port
    vfs
    fatfs
    esp_timer
    esp_common
    esp_netif
    esp-tls
    mbedtls
    esp_app_format
    app_update
    Drivers
    Applications
    esp_http_server
    nvs_flash
    lvgl
    littlefs
    cjson
    mdns
)

# Keep the remote IR backend and service code within the existing OTA slot.
# Hardware Drivers retain their existing optimization and memory policy.
target_compile_options(${COMPONENT_LIB} PRIVATE -Os)

# Preserve the reviewed radio/Muse compilation boundary checked by build evidence.
set_property(SOURCE "spi_bridge/hb_muse_c5_service.c" "wifi/wifi_service.c"
             APPEND PROPERTY COMPILE_OPTIONS "-Og")
