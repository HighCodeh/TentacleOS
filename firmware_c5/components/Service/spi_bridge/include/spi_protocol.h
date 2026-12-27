// Copyright (c) 2025 HIGH CODE LLC
//
// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// TentacleOS is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

#ifndef SPI_PROTOCOL_H
#define SPI_PROTOCOL_H

// This file is the P4<->C5 wire contract and MUST stay byte-identical to its twin
// in the other firmware (firmware_p4 and firmware_c5 each keep a copy at
// components/Service/spi_bridge/include/spi_protocol.h). Both chips parse the same
// bytes, so any id/struct edited on one side has to be copied to the other or the
// two ends interpret the same frame differently. The P4 is the superset: ops it
// owns but the C5 does not implement (screen share, port scan, ...) still reserve
// their number here, so a given id never means two different things across the bus.

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "esp_rom_crc.h"

#define SPI_SYNC_BYTE 0xAA
// Capped at 255: the header's `length` field is a uint8_t, so 256 was never
// representable ((uint8_t)256 == 0). For a RESPONSE, `length` also counts the
// status byte, so its data maxes at 254 (SPI_MAX_PAYLOAD - SPI_RESP_STATUS_SIZE).
#define SPI_MAX_PAYLOAD      255
#define SPI_RESP_STATUS_SIZE 1

// Wire-protocol version. Bump for incompatible framing/structure changes.
// Additive Ethernet whole-packet operations are explicitly capability-gated. The P4 reads the C5's
// value at bridge init via SPI_ID_SYSTEM_PROTO_VERSION and flags a mismatch loudly, so two copies
// of this header that drifted are caught at boot instead of silently misparsing frames.
#define SPI_PROTOCOL_VERSION 2

#define SPI_BT_SPAM_ITEM_LEN                    32
#define SPI_BT_SPAM_LIST_MAX                    64
#define SPI_WIFI_SNIFFER_FILENAME_MAX           96
#define SPI_WIFI_EVIL_TWIN_TMPL_MAX_SIZE        65535U
#define SPI_WIFI_EVIL_TWIN_TMPL_INDEX           0U
#define SPI_WIFI_EVIL_TWIN_TMPL_THANKS          1U
#define SPI_WIFI_EVIL_TWIN_TMPL_ALL             2U
#define SPI_WIFI_EVIL_TWIN_PAYLOAD_VERSION      1U
#define SPI_WIFI_EVIL_TWIN_BSSID_LEN            6U
#define SPI_WIFI_EVIL_TWIN_CHANNEL_LEN          1U
#define SPI_WIFI_EVIL_TWIN_SUBMISSION_META_SIZE 3U
#define SPI_WIFI_EVIL_TWIN_SUBMISSION_CHUNK_MAX \
  (SPI_MAX_PAYLOAD - SPI_RESP_STATUS_SIZE - SPI_WIFI_EVIL_TWIN_SUBMISSION_META_SIZE)
#define SPI_WIFI_AP_CLIENT_MAX 8U

// Special indices for SPI_ID_SYSTEM_DATA
#define SPI_DATA_INDEX_COUNT        0xFFFF
#define SPI_DATA_INDEX_STATS        0xEEEE
#define SPI_DATA_INDEX_DEAUTH_COUNT 0xDDDD

#define SPI_MQTT_URI_MAX           128
#define SPI_MQTT_CREDENTIAL_MAX    64
#define SPI_MQTT_TOPIC_MAX         96
#define SPI_MQTT_PACKET_MAX        512
#define SPI_MQTT_CHUNK_HEADER_SIZE 8
#define SPI_MQTT_CHUNK_MAX    (SPI_MAX_PAYLOAD - SPI_RESP_STATUS_SIZE - SPI_MQTT_CHUNK_HEADER_SIZE)
#define SPI_MQTT_STATUS_SIZE  13
#define SPI_MQTT_FLAG_RUNNING 0x01
#define SPI_MQTT_FLAG_CONNECTED  0x02
#define SPI_MQTT_FLAG_SUBSCRIBED 0x04
#define SPI_MQTT_FLAG_ERROR      0x08
#define SPI_MQTT_FIELD_URI       1
#define SPI_MQTT_FIELD_USERNAME  2
#define SPI_MQTT_FIELD_PASSWORD  3
#define SPI_MQTT_FIELD_SUBSCRIBE 4
#define SPI_MQTT_FIELD_PUBLISH   5

#define SPI_WARD_SCAN_CONNECTED 0x80U

#define SPI_HTTP_URL_SIZE  224
#define SPI_HTTP_DATA_SIZE 224
#define SPI_HTTP_REVISION  1
#define SPI_HTTP_FLAG_DONE 1

typedef struct __attribute__((packed)) {
  uint32_t token;
  uint32_t limit;
  char url[SPI_HTTP_URL_SIZE];
} spi_http_begin_t;
typedef struct __attribute__((packed)) {
  uint32_t token;
  uint32_t offset;
} spi_http_read_t;
typedef struct __attribute__((packed)) {
  uint32_t token;
  uint32_t offset;
  uint32_t total;
  int32_t error;
  uint16_t length;
  uint8_t flags;
  uint8_t data[SPI_HTTP_DATA_SIZE];
} spi_http_reply_t;
typedef struct __attribute__((packed)) {
  uint32_t revision;
  uint32_t slot_size;
  uint8_t partition_sha256[32];
  uint8_t elf_sha256[32];
  uint32_t boot_state;
  char version[32];
} spi_update_info_t;

#define SPI_MIGRATION_TABLE       1U
#define SPI_MIGRATION_IMAGE       2U
#define SPI_MIGRATION_STATE_TABLE 1U
#define SPI_MIGRATION_STATE_BUSY  2U
#define SPI_MIGRATION_STATE_IMAGE 3U
#define SPI_MIGRATION_STATE_DONE  4U
#define SPI_MIGRATION_STATE_ERROR 5U

typedef struct __attribute__((packed)) {
  uint32_t revision;
  uint32_t flash_size;
  uint32_t recovery_state;
} spi_migration_info_t;
typedef struct __attribute__((packed)) {
  uint32_t token;
  uint32_t size;
  uint8_t sha256[32];
} spi_migration_begin_t;
typedef struct __attribute__((packed)) {
  uint32_t token;
  uint32_t offset;
  uint16_t length;
  uint8_t phase;
  uint8_t data[SPI_HTTP_DATA_SIZE];
} spi_migration_data_t;
typedef struct __attribute__((packed)) {
  uint32_t token;
  uint32_t received;
  uint32_t written;
  int32_t error;
  uint8_t state;
} spi_migration_status_t;

/**
 * @brief SPI message types.
 */

#define SPI_GATT_RECORD_MAX     48
#define SPI_GATT_VALUE_MAX      64
#define SPI_GATT_UUID_MAX       16
#define SPI_GATT_PROPERTY_READ  0x02
#define SPI_GATT_SERVICE        1
#define SPI_GATT_CHARACTERISTIC 2

typedef enum {
  SPI_GATT_IDLE = 0,
  SPI_GATT_CONNECTING,
  SPI_GATT_DISCOVERING,
  SPI_GATT_READY,
  SPI_GATT_READING,
  SPI_GATT_STOPPING,
  SPI_GATT_ERROR,
  SPI_GATT_STATE_COUNT
} spi_gatt_state_t;

typedef struct __attribute__((packed)) {
  uint8_t kind;
  uint8_t uuid_type;
  uint8_t properties;
  uint16_t start_handle;
  uint16_t end_handle;
  uint16_t value_handle;
  uint8_t uuid[SPI_GATT_UUID_MAX];
} spi_gatt_record_t;

typedef struct __attribute__((packed)) {
  uint8_t state;
  uint8_t count;
  uint8_t is_truncated;
  uint16_t error;
  uint16_t value_handle;
  uint8_t value_length;
  uint8_t value[SPI_GATT_VALUE_MAX];
} spi_gatt_status_t;

typedef enum { SPI_TYPE_CMD = 0x01, SPI_TYPE_RESP = 0x02, SPI_TYPE_STREAM = 0x03 } spi_type_t;

/**
 * @brief Bridge handshake mode (physical layer only; the wire protocol is the
 * same in both). IRQ: the C5 pulses a GPIO when a response/stream frame is
 * armed (default; needs the IRQ trace). POLL: no IRQ line, so the P4 re-clocks
 * the bus until the slave answers with a valid frame.
 */
typedef enum { SPI_BRIDGE_MODE_IRQ = 0, SPI_BRIDGE_MODE_POLL = 1 } spi_bridge_mode_t;

/**
 * @brief SPI command categories (subsystems).
 *
 * Carried as the `category` byte of the frame header. The C5 routes a command
 * to a dispatcher by this byte alone; the `op` byte selects the operation
 * within the category.
 */
typedef enum {
  SPI_CAT_SYSTEM = 0x00,
  SPI_CAT_WIFI = 0x01,
  SPI_CAT_BT = 0x02,
  SPI_CAT_LORA = 0x03,
  SPI_CAT_MESH = 0x04,     // Meshtastic phone bridge
  SPI_CAT_MCORE = 0x05,    // MeshCore phone bridge
  SPI_CAT_HOST = 0x06,     // Companion host-link BLE relay
  SPI_CAT_SCREEN = 0x07,   // P4-native screen sharing over the host link (USB)
  SPI_CAT_IR = 0x08,       // P4-native IR TX/RX/torch over the host link (USB)
  SPI_CAT_SUBGHZ = 0x09,   // P4-native Sub-GHz (CC1101) over the host link
  SPI_CAT_AUDIO = 0x0A,    // P4-native audio (speaker/tone/chime) over the host link
  SPI_CAT_LED = 0x0B,      // P4-native RGB status LED over the host link
  SPI_CAT_BADUSB = 0x0C,   // P4-native BadUSB (USB-HID); companion host-link only
  SPI_CAT_LORACFG = 0x0D,  // P4-native LoRa radio config; companion host-link only
  SPI_CAT_LORACHAT = 0x0E, // P4-native LoRa chat; companion host-link only
  // Category 0x0F is reserved and must not be reused.
  SPI_CAT_GROK = 0x10,     // Explicitly started, paired TLS LAN voice transport
  SPI_CAT_MUSE = 0x11,     // Existing integrated Muse RPC category
  SPI_CAT_NFC = 0x12,      // P4-local companion NFC capture
  SPI_CAT_RFID = 0x13,     // P4-local companion LF RFID capture
  SPI_CAT_MQTT = 0x14,     // C5-owned on-demand MQTT network bridge
  SPI_CAT_ETHERNET = 0x15, // USB Ethernet uplink carried by the P4
  SPI_CAT_TIME = 0x17,     // Shared clock preferences and C5 SNTP
  SPI_CAT_AUTH = 0x16,     // P4-local persistent OTP/FIDO authenticator management
  SPI_CAT_SESSION = 0xFF
} spi_cat_t;

/** Pack a (category, op) pair into a 16-bit command identifier. */
#define SPI_CMD(cat, op) ((uint16_t)(((uint8_t)(cat) << 8) | (uint8_t)(op)))
/** Extract the category byte from a packed command identifier. */
#define SPI_CMD_CAT(cmd) ((uint8_t)((cmd) >> 8))
/** Extract the op byte from a packed command identifier. */
#define SPI_CMD_OP(cmd) ((uint8_t)((cmd) & 0xFF))

/**
 * @brief SPI function/command identifiers.
 *
 * Each value packs its category (high byte) and op (low byte) via SPI_CMD().
 */
typedef enum {
  SPI_ID_TIME_STATUS = SPI_CMD(SPI_CAT_TIME, 0x01),
  SPI_ID_TIME_SAVE = SPI_CMD(SPI_CAT_TIME, 0x02),
  SPI_ID_TIME_SYNC = SPI_CMD(SPI_CAT_TIME, 0x03),
  SPI_ID_TIME_CATALOG = SPI_CMD(SPI_CAT_TIME, 0x04),
  SPI_ID_TIME_RELOAD = SPI_CMD(SPI_CAT_TIME, 0x05),
  SPI_ID_TIME_NTP_CONFIG = SPI_CMD(SPI_CAT_TIME, 0x10),
  SPI_ID_TIME_NTP_STATUS = SPI_CMD(SPI_CAT_TIME, 0x11),
  SPI_ID_AUTH_OPEN = SPI_CMD(SPI_CAT_AUTH, 0x01),
  SPI_ID_AUTH_STATUS = SPI_CMD(SPI_CAT_AUTH, 0x02),
  // Account control: NEXT=1, ADD=2, CODE=3, HOTP=4, DELETE=5, USB_START=6, USB_STOP=7, PREVIOUS=8.
  // Vault control: PASSWORD=9, BACKUP=10, ERASE=11. Owner: native=0, Companion=1, console=2.
  SPI_ID_AUTH_CONTROL = SPI_CMD(SPI_CAT_AUTH, 0x03),
  SPI_ID_AUTH_CLOSE = SPI_CMD(SPI_CAT_AUTH, 0x04),
  SPI_ID_ETHERNET_START = SPI_CMD(SPI_CAT_ETHERNET, 0x01),
  SPI_ID_ETHERNET_STOP = SPI_CMD(SPI_CAT_ETHERNET, 0x02),
  SPI_ID_ETHERNET_STATUS = SPI_CMD(SPI_CAT_ETHERNET, 0x03),
  SPI_ID_ETHERNET_RX = SPI_CMD(SPI_CAT_ETHERNET, 0x04),
  SPI_ID_ETHERNET_TX = SPI_CMD(SPI_CAT_ETHERNET, 0x05),
  SPI_ID_ETHERNET_CAPABILITIES = SPI_CMD(SPI_CAT_ETHERNET, 0x06),
  SPI_ID_ETHERNET_EXCHANGE = SPI_CMD(SPI_CAT_ETHERNET, 0x07),
  SPI_ID_ETHERNET_START_COMPANION = SPI_CMD(SPI_CAT_ETHERNET, 0x08),
  SPI_ID_HOST_ETHERNET_START = SPI_CMD(SPI_CAT_ETHERNET, 0x80),
  SPI_ID_HOST_ETHERNET_STATUS = SPI_CMD(SPI_CAT_ETHERNET, 0x81),
  SPI_ID_HOST_ETHERNET_STOP = SPI_CMD(SPI_CAT_ETHERNET, 0x82),
  SPI_ID_MQTT_CONFIG = SPI_CMD(SPI_CAT_MQTT, 0x01),
  SPI_ID_MQTT_START = SPI_CMD(SPI_CAT_MQTT, 0x02),
  SPI_ID_MQTT_STOP = SPI_CMD(SPI_CAT_MQTT, 0x03),
  SPI_ID_MQTT_STATUS = SPI_CMD(SPI_CAT_MQTT, 0x04),
  SPI_ID_MQTT_PUBLISH = SPI_CMD(SPI_CAT_MQTT, 0x05),
  SPI_ID_MQTT_RECEIVE = SPI_CMD(SPI_CAT_MQTT, 0x06),
  SPI_ID_MQTT_ACK = SPI_CMD(SPI_CAT_MQTT, 0x07),
  // System
  SPI_ID_SYSTEM_PING = SPI_CMD(SPI_CAT_SYSTEM, 0x01),
  SPI_ID_SYSTEM_STATUS = SPI_CMD(SPI_CAT_SYSTEM, 0x02),
  SPI_ID_SYSTEM_REBOOT = SPI_CMD(SPI_CAT_SYSTEM, 0x03),
  SPI_ID_SYSTEM_VERSION = SPI_CMD(SPI_CAT_SYSTEM, 0x04),
  SPI_ID_SYSTEM_DATA = SPI_CMD(SPI_CAT_SYSTEM, 0x05),
  SPI_ID_SYSTEM_STREAM = SPI_CMD(SPI_CAT_SYSTEM, 0x06),
  SPI_ID_SYSTEM_LOG = SPI_CMD(SPI_CAT_SYSTEM, 0x07), // C5→P4 stream: log lines [level u8][utf-8]
  SPI_ID_SYSTEM_ENTER_DOWNLOAD =
      SPI_CMD(SPI_CAT_SYSTEM, 0x08), // P4→C5: reboot into ROM download mode (serial-flash recovery)
  SPI_ID_SYSTEM_OTA_BEGIN =
      SPI_CMD(SPI_CAT_SYSTEM,
              0x09), // P4→C5: begin app OTA. Payload = spi_ota_begin_t (u32 size + u8
                     // transport). C5 erases; bytes then arrive over SPI (OTA_DATA) or UART.
  SPI_ID_SYSTEM_OTA_STATUS = SPI_CMD(
      SPI_CAT_SYSTEM, 0x0A), // P4→C5: poll OTA progress. Response payload = spi_ota_status_t.
  SPI_ID_SYSTEM_OTA_DATA = SPI_CMD(
      SPI_CAT_SYSTEM, 0x0B), // P4→C5: one firmware chunk (SPI transport). Written sequentially; the
                             // C5 finalizes and reboots once bytes_written reaches the image size.
  SPI_ID_SYSTEM_INFO =
      SPI_CMD(SPI_CAT_SYSTEM, 0x0C), // P4→C5: read chip info. Response payload = spi_sys_info_t.
  SPI_ID_SYSTEM_PROTO_VERSION = SPI_CMD(
      SPI_CAT_SYSTEM, 0x0D), // P4→C5: read the C5's SPI_PROTOCOL_VERSION. Response payload = u16.

  SPI_ID_BOARD_NEGOTIATE = SPI_CMD(SPI_CAT_SYSTEM, 0x0E),
  SPI_ID_BOARD_STATE = SPI_CMD(SPI_CAT_SYSTEM, 0x0F),
  SPI_ID_BOARD_SET = SPI_CMD(SPI_CAT_SYSTEM, 0x10),
  SPI_ID_IR_REMOTE = SPI_CMD(SPI_CAT_SYSTEM, 0x11),

  SPI_ID_SYSTEM_HTTP_BEGIN = SPI_CMD(SPI_CAT_SYSTEM, 0x12),
  SPI_ID_SYSTEM_HTTP_READ = SPI_CMD(SPI_CAT_SYSTEM, 0x13),
  SPI_ID_SYSTEM_HTTP_CLOSE = SPI_CMD(SPI_CAT_SYSTEM, 0x14),
  SPI_ID_QM_UPLOAD_BEGIN = SPI_CMD(SPI_CAT_SYSTEM, 0x1c),
  SPI_ID_QM_UPLOAD_KEY = SPI_CMD(SPI_CAT_SYSTEM, 0x1d),
  SPI_ID_QM_UPLOAD_OPEN = SPI_CMD(SPI_CAT_SYSTEM, 0x1e),
  SPI_ID_QM_UPLOAD_DATA = SPI_CMD(SPI_CAT_SYSTEM, 0x1f),
  SPI_ID_QM_UPLOAD_STATUS = SPI_CMD(SPI_CAT_SYSTEM, 0x20),
  SPI_ID_QM_UPLOAD_CANCEL = SPI_CMD(SPI_CAT_SYSTEM, 0x21),

  SPI_ID_SYSTEM_UPDATE_INFO = SPI_CMD(SPI_CAT_SYSTEM, 0x15),
  SPI_ID_SYSTEM_MIGRATION_INFO = SPI_CMD(SPI_CAT_SYSTEM, 0x16),
  SPI_ID_SYSTEM_FLASH_READ = SPI_CMD(SPI_CAT_SYSTEM, 0x17),
  SPI_ID_SYSTEM_MIGRATION_BEGIN = SPI_CMD(SPI_CAT_SYSTEM, 0x18),
  SPI_ID_SYSTEM_MIGRATION_DATA = SPI_CMD(SPI_CAT_SYSTEM, 0x19),
  SPI_ID_SYSTEM_MIGRATION_STATUS = SPI_CMD(SPI_CAT_SYSTEM, 0x1a),
  SPI_ID_SYSTEM_MIGRATION_COMMIT = SPI_CMD(SPI_CAT_SYSTEM, 0x1b),

  // Companion file ops. P4-local host-link commands (the P4 owns flash + SD);
  // listed here only so the app and P4 share one id space. Never relayed to C5.
  SPI_ID_FILE_LIST = SPI_CMD(SPI_CAT_SYSTEM, 0x40),
  SPI_ID_FILE_STAT = SPI_CMD(SPI_CAT_SYSTEM, 0x41),
  SPI_ID_FILE_READ = SPI_CMD(SPI_CAT_SYSTEM, 0x42),
  SPI_ID_FILE_WRITE = SPI_CMD(SPI_CAT_SYSTEM, 0x43),
  SPI_ID_FILE_DELETE = SPI_CMD(SPI_CAT_SYSTEM, 0x44),
  SPI_ID_FILE_MKDIR = SPI_CMD(SPI_CAT_SYSTEM, 0x45),

  // Companion device state + settings + console exec. Also P4-local host-link
  // commands (never relayed to C5); ids shared so the app and P4 agree.
  SPI_ID_SYSTEM_DEVICE_STATE = SPI_CMD(SPI_CAT_SYSTEM, 0x46),
  SPI_ID_SYSTEM_CONSOLE_EXEC = SPI_CMD(SPI_CAT_SYSTEM, 0x47),
  SPI_ID_SYSTEM_GET_SETTINGS = SPI_CMD(SPI_CAT_SYSTEM, 0x48),
  SPI_ID_SYSTEM_SET_SETTINGS = SPI_CMD(SPI_CAT_SYSTEM, 0x49),
  // P4→C5: {state, revision}; idle sleep never changes radio preferences.
  SPI_ID_SYSTEM_POWER_STATE = SPI_CMD(SPI_CAT_SYSTEM, 0x4A),
  // Config cache: the P4 (master) pushes config files to the C5, hash-gated so an
  // unchanged file is never re-sent. Config ids are spi_cfg_id_t.
  SPI_ID_SYSTEM_CFG_HASH =
      SPI_CMD(SPI_CAT_SYSTEM, 0x50), // P4→C5: read C5's stored hash [id u8]→[hash u32]
  SPI_ID_SYSTEM_CFG_BEGIN = SPI_CMD(SPI_CAT_SYSTEM, 0x51), // P4→C5: begin push (spi_cfg_begin_t)
  SPI_ID_SYSTEM_CFG_CHUNK = SPI_CMD(SPI_CAT_SYSTEM, 0x52), // P4→C5: [id u8][offset u32][bytes]
  SPI_ID_SYSTEM_CFG_COMMIT =
      SPI_CMD(SPI_CAT_SYSTEM, 0x53), // P4→C5: [id u8] finalize (write + store hash)
  // P4-local companion op: switch the active UI theme by name (never relayed).
  SPI_ID_SYSTEM_SET_THEME = SPI_CMD(SPI_CAT_SYSTEM, 0x4C),
  // P4-local companion settings: structured per-section get/set of the device
  // config (tos_config), applied live. Payload begins with a spi_config_section_t.
  SPI_ID_SYSTEM_CONFIG_GET = SPI_CMD(SPI_CAT_SYSTEM, 0x4B),
  SPI_ID_SYSTEM_CONFIG_SET = SPI_CMD(SPI_CAT_SYSTEM, 0x4D),
  SPI_ID_SYSTEM_PC_MONITOR = SPI_CMD(SPI_CAT_SYSTEM, 0x4E),

  // P4-local app manager over the companion link (host_link). Payload is the app
  // name (bytes) unless noted; see docs/host_link/app-commands.md.
  SPI_ID_APP_LIST = SPI_CMD(SPI_CAT_SYSTEM, 0x54),    // -> [count u8] then per app
  SPI_ID_APP_INSTALL = SPI_CMD(SPI_CAT_SYSTEM, 0x55), // validate /sdcard/apps/<name>.hb
  SPI_ID_APP_START = SPI_CMD(SPI_CAT_SYSTEM, 0x56),   // start <name>
  SPI_ID_APP_STOP = SPI_CMD(SPI_CAT_SYSTEM, 0x57),    // stop <name>
  SPI_ID_APP_REMOVE = SPI_CMD(SPI_CAT_SYSTEM, 0x58),  // delete <name>.hb + clear grant
  SPI_ID_APP_GRANT = SPI_CMD(SPI_CAT_SYSTEM, 0x59),   // approve <name>'s requested caps

  // P4-local online updater, shared with the on-device OTA screen.
  SPI_ID_HOST_UPDATE_START = SPI_CMD(SPI_CAT_SYSTEM, 0x5A),
  SPI_ID_HOST_UPDATE_STATUS = SPI_CMD(SPI_CAT_SYSTEM, 0x5B),
  SPI_ID_HOST_UPDATE_CANCEL = SPI_CMD(SPI_CAT_SYSTEM, 0x5C),

  // P4-local Lua/JavaScript runner; authenticated Companion only.
  SPI_ID_HOST_SCRIPT_START = SPI_CMD(SPI_CAT_SYSTEM, 0x5D),
  SPI_ID_HOST_SCRIPT_STATUS = SPI_CMD(SPI_CAT_SYSTEM, 0x5E),
  SPI_ID_HOST_SCRIPT_STOP = SPI_CMD(SPI_CAT_SYSTEM, 0x5F),
  SPI_ID_HOST_SCRIPT_AUTHORIZE = SPI_CMD(SPI_CAT_SYSTEM, 0x60),
  // Empty: v1 metrics; byte 2: v2 metrics with valid P4 die temperature.
  SPI_ID_HOST_DIAGNOSTICS = SPI_CMD(SPI_CAT_SYSTEM, 0x61),
  SPI_ID_HOST_BOOT_MAP = SPI_CMD(SPI_CAT_SYSTEM, 0x62),
  SPI_ID_HOST_LAST_CRASH = SPI_CMD(SPI_CAT_SYSTEM, 0x63),
  // P4-local: ticket u32 -> pending u8, result i32 (LE).
  SPI_ID_SYSTEM_THEME_STATUS = SPI_CMD(SPI_CAT_SYSTEM, 0x64),
  SPI_ID_HOST_BATTERY_STATUS = SPI_CMD(SPI_CAT_SYSTEM, 0x65),
  SPI_ID_SYSTEM_CONFIG_STATUS = SPI_CMD(SPI_CAT_SYSTEM, 0x66),
  // P4-local external header; schematic V2.03 pin numbering.
  SPI_ID_HOST_GPIO_INFO = SPI_CMD(SPI_CAT_SYSTEM, 0x67),
  SPI_ID_HOST_GPIO_OPEN = SPI_CMD(SPI_CAT_SYSTEM, 0x68),
  SPI_ID_HOST_GPIO_SET = SPI_CMD(SPI_CAT_SYSTEM, 0x69),
  SPI_ID_HOST_GPIO_CLOSE = SPI_CMD(SPI_CAT_SYSTEM, 0x6A),
  SPI_ID_HOST_HEADER_SPI_OPEN = SPI_CMD(SPI_CAT_SYSTEM, 0x6B),
  SPI_ID_HOST_HEADER_SPI_TRANSFER = SPI_CMD(SPI_CAT_SYSTEM, 0x6C),
  SPI_ID_HOST_HEADER_SPI_CONTROL = SPI_CMD(SPI_CAT_SYSTEM, 0x6D),
  SPI_ID_HOST_HEADER_SPI_CLOSE = SPI_CMD(SPI_CAT_SYSTEM, 0x6E),
  SPI_ID_HOST_HEADER_SPI_STATUS = SPI_CMD(SPI_CAT_SYSTEM, 0x6F),

  SPI_ID_HOST_WALLPAPER_GET = SPI_CMD(SPI_CAT_SYSTEM, 0x70),
  SPI_ID_HOST_WALLPAPER_SET = SPI_CMD(SPI_CAT_SYSTEM, 0x71),
  SPI_ID_HOST_WALLPAPER_STATUS = SPI_CMD(SPI_CAT_SYSTEM, 0x72),
  SPI_ID_HOST_WALLPAPER_CANCEL = SPI_CMD(SPI_CAT_SYSTEM, 0x73),

  SPI_ID_HOST_STORAGE_INFO = SPI_CMD(SPI_CAT_SYSTEM, 0x74),
  SPI_ID_HOST_STORAGE_TEST_START = SPI_CMD(SPI_CAT_SYSTEM, 0x75),
  SPI_ID_HOST_STORAGE_TEST_STATUS = SPI_CMD(SPI_CAT_SYSTEM, 0x76),
  SPI_ID_HOST_STORAGE_TEST_STOP = SPI_CMD(SPI_CAT_SYSTEM, 0x77),
  SPI_ID_HOST_CHARGE_REQUEST = SPI_CMD(SPI_CAT_SYSTEM, 0x78),
  SPI_ID_HOST_IDENTITY = SPI_CMD(SPI_CAT_SYSTEM, 0x79),
  SPI_ID_HOST_STORAGE_EJECT = SPI_CMD(SPI_CAT_SYSTEM, 0x7A),
  SPI_ID_HOST_STORAGE_REMOUNT = SPI_CMD(SPI_CAT_SYSTEM, 0x7B),
  SPI_ID_HOST_STORAGE_FORMAT_START = SPI_CMD(SPI_CAT_SYSTEM, 0x7C),
  SPI_ID_HOST_STORAGE_FORMAT_STATUS = SPI_CMD(SPI_CAT_SYSTEM, 0x7D),
  SPI_ID_HOST_STORAGE_FORMAT_STOP = SPI_CMD(SPI_CAT_SYSTEM, 0x7E),
  SPI_ID_HOST_MOTION_START = SPI_CMD(SPI_CAT_SYSTEM, 0x7F),
  SPI_ID_HOST_MOTION_STATUS = SPI_CMD(SPI_CAT_SYSTEM, 0x80),
  SPI_ID_HOST_MOTION_STOP = SPI_CMD(SPI_CAT_SYSTEM, 0x81),
  SPI_ID_HOST_MOTION_CONTROL = SPI_CMD(SPI_CAT_SYSTEM, 0x82),
  SPI_ID_HOST_POWER_REGISTERS = SPI_CMD(SPI_CAT_SYSTEM, 0x83),
  SPI_ID_HOST_I2C_SCAN = SPI_CMD(SPI_CAT_SYSTEM, 0x84),
  SPI_ID_HOST_SUPPLY_STATUS = SPI_CMD(SPI_CAT_SYSTEM, 0x85),
  // One byte after cleanup: 0 cancel, 1 P4 restart, 2 sleep, 3 power off,
  // 4 C5 sync, 5 C5 restart, 6 C5 ROM boot, 7 native C5 log console, 8 C5 SD update.
  SPI_ID_HOST_SESSION_RESTART = SPI_CMD(SPI_CAT_SYSTEM, 0x86),
  SPI_ID_HOST_USB_ROUTE_SET = SPI_CMD(SPI_CAT_SYSTEM, 0x87),
  SPI_ID_HOST_USB_ROUTE_STATUS = SPI_CMD(SPI_CAT_SYSTEM, 0x88),

  // P4-local account in NVS, available to authenticated BLE/USB/Web clients.
  SPI_ID_HOST_WEB_ACCOUNT_GET = SPI_CMD(SPI_CAT_SYSTEM, 0x89),
  SPI_ID_HOST_WEB_ACCOUNT_SET = SPI_CMD(SPI_CAT_SYSTEM, 0x8A),
  // P4-local Quartermaster service, shared by authenticated BLE/USB/Web clients.
  SPI_ID_HOST_QUARTERMASTER_CONTROL = SPI_CMD(SPI_CAT_SYSTEM, 0x8B),
  SPI_ID_HOST_QUARTERMASTER_STATUS = SPI_CMD(SPI_CAT_SYSTEM, 0x8C),

  // WiFi Basic
  SPI_ID_WIFI_SCAN = SPI_CMD(SPI_CAT_WIFI, 0x10),
  SPI_ID_WIFI_SCAN_STATUS = SPI_CMD(SPI_CAT_WIFI, 0x50), // P4 polls this: 1 = scan running
  SPI_ID_WIFI_CONNECT = SPI_CMD(SPI_CAT_WIFI, 0x11),
  SPI_ID_WIFI_DISCONNECT = SPI_CMD(SPI_CAT_WIFI, 0x12),
  SPI_ID_WIFI_GET_STA_INFO = SPI_CMD(SPI_CAT_WIFI, 0x13),
  SPI_ID_WIFI_SET_AP = SPI_CMD(SPI_CAT_WIFI, 0x14),
  SPI_ID_WIFI_START = SPI_CMD(SPI_CAT_WIFI, 0x15),
  SPI_ID_WIFI_STOP = SPI_CMD(SPI_CAT_WIFI, 0x16),
  SPI_ID_WIFI_SAVE_AP_CONFIG = SPI_CMD(SPI_CAT_WIFI, 0x17),
  SPI_ID_WIFI_SET_ENABLED = SPI_CMD(SPI_CAT_WIFI, 0x18),
  SPI_ID_WIFI_SET_AP_PASSWORD = SPI_CMD(SPI_CAT_WIFI, 0x19),
  SPI_ID_WIFI_SET_AP_MAX_CONN = SPI_CMD(SPI_CAT_WIFI, 0x1A),
  SPI_ID_WIFI_SET_AP_IP = SPI_CMD(SPI_CAT_WIFI, 0x1B),
  SPI_ID_WIFI_PROMISC_START = SPI_CMD(SPI_CAT_WIFI, 0x1C),
  SPI_ID_WIFI_PROMISC_STOP = SPI_CMD(SPI_CAT_WIFI, 0x1D),
  SPI_ID_WIFI_CH_HOP_START = SPI_CMD(SPI_CAT_WIFI, 0x1E),
  SPI_ID_WIFI_CH_HOP_STOP = SPI_CMD(SPI_CAT_WIFI, 0x1F),

  // WiFi Applications & Attacks
  SPI_ID_WIFI_APP_SCAN_AP = SPI_CMD(SPI_CAT_WIFI, 0x20),
  SPI_ID_WIFI_APP_SCAN_CLIENT = SPI_CMD(SPI_CAT_WIFI, 0x21),
  SPI_ID_WIFI_APP_BEACON_SPAM = SPI_CMD(SPI_CAT_WIFI, 0x22),
  SPI_ID_WIFI_APP_DEAUTHER = SPI_CMD(SPI_CAT_WIFI, 0x23),
  SPI_ID_WIFI_APP_FLOOD = SPI_CMD(SPI_CAT_WIFI, 0x24),
  SPI_ID_WIFI_APP_SNIFFER = SPI_CMD(SPI_CAT_WIFI, 0x25),
  SPI_ID_WIFI_APP_EVIL_TWIN = SPI_CMD(SPI_CAT_WIFI, 0x26),
  SPI_ID_WIFI_APP_DEAUTH_DET = SPI_CMD(SPI_CAT_WIFI, 0x27),
  SPI_ID_WIFI_APP_PROBE_MON = SPI_CMD(SPI_CAT_WIFI, 0x28),
  SPI_ID_WIFI_APP_SIGNAL_MON = SPI_CMD(SPI_CAT_WIFI, 0x29),
  SPI_ID_WIFI_APP_SCAN_AP_DETAIL = SPI_CMD(SPI_CAT_WIFI, 0x2A),
  SPI_ID_WIFI_SNIFFER_SET_SNAPLEN = SPI_CMD(SPI_CAT_WIFI, 0x2B),
  SPI_ID_WIFI_SNIFFER_SET_VERBOSE = SPI_CMD(SPI_CAT_WIFI, 0x2C),
  SPI_ID_WIFI_SNIFFER_SAVE_FLASH = SPI_CMD(SPI_CAT_WIFI, 0x2D),
  SPI_ID_WIFI_SNIFFER_SAVE_SD = SPI_CMD(SPI_CAT_WIFI, 0x2E),
  SPI_ID_WIFI_SNIFFER_FREE_BUFFER = SPI_CMD(SPI_CAT_WIFI, 0x2F),
  SPI_ID_WIFI_SNIFFER_STREAM_SD = SPI_CMD(SPI_CAT_WIFI, 0x30),
  SPI_ID_WIFI_SNIFFER_CLEAR_PMKID = SPI_CMD(SPI_CAT_WIFI, 0x31),
  SPI_ID_WIFI_SNIFFER_GET_PMKID_BSSID = SPI_CMD(SPI_CAT_WIFI, 0x32),
  SPI_ID_WIFI_SNIFFER_CLEAR_HANDSHAKE = SPI_CMD(SPI_CAT_WIFI, 0x33),
  SPI_ID_WIFI_SNIFFER_GET_HANDSHAKE_BSSID = SPI_CMD(SPI_CAT_WIFI, 0x34),
  SPI_ID_WIFI_DEAUTH_STATUS = SPI_CMD(SPI_CAT_WIFI, 0x35),
  SPI_ID_WIFI_DEAUTH_SEND_RAW = SPI_CMD(SPI_CAT_WIFI, 0x36),
  SPI_ID_WIFI_ASSOC_REQUEST = SPI_CMD(SPI_CAT_WIFI, 0x37),
  SPI_ID_WIFI_DEAUTH_SEND_FRAME = SPI_CMD(SPI_CAT_WIFI, 0x38),
  SPI_ID_WIFI_DEAUTH_SEND_BROADCAST = SPI_CMD(SPI_CAT_WIFI, 0x39),
  SPI_ID_WIFI_TARGET_SCAN_START = SPI_CMD(SPI_CAT_WIFI, 0x3A),
  SPI_ID_WIFI_TARGET_SCAN_STATUS = SPI_CMD(SPI_CAT_WIFI, 0x3B),
  SPI_ID_WIFI_TARGET_SAVE_FLASH = SPI_CMD(SPI_CAT_WIFI, 0x3C),
  SPI_ID_WIFI_TARGET_SAVE_SD = SPI_CMD(SPI_CAT_WIFI, 0x3D),
  SPI_ID_WIFI_TARGET_FREE = SPI_CMD(SPI_CAT_WIFI, 0x3E),
  SPI_ID_WIFI_PROBE_SAVE_FLASH = SPI_CMD(SPI_CAT_WIFI, 0x3F),
  SPI_ID_WIFI_PROBE_SAVE_SD = SPI_CMD(SPI_CAT_WIFI, 0x40),
  SPI_ID_WIFI_EVIL_TWIN_TEMPLATE = SPI_CMD(SPI_CAT_WIFI, 0x41),
  SPI_ID_WIFI_EVIL_TWIN_GET_SUBMISSION_COUNT = SPI_CMD(SPI_CAT_WIFI, 0x42),
  SPI_ID_WIFI_EVIL_TWIN_GET_SUBMISSION = SPI_CMD(SPI_CAT_WIFI, 0x43),
  // P4-local SD capture, current AP/STA channel. START [filter u8] -> ticket u32.
  // Filters: 0 RAW (default), 1 beacon, 2 probe, 3 EAPOL, 4 PMKID.
  // STATUS/STOP: ticket u32 (empty STOP recovers lost START). 273-byte status.
  SPI_ID_HOST_WIFI_CAPTURE_START = SPI_CMD(SPI_CAT_WIFI, 0xB0),
  SPI_ID_HOST_WIFI_CAPTURE_STATUS = SPI_CMD(SPI_CAT_WIFI, 0xB1),
  SPI_ID_HOST_WIFI_CAPTURE_STOP = SPI_CMD(SPI_CAT_WIFI, 0xB2),
  SPI_ID_HOST_WIFI_CAPTURE_DETAILS = SPI_CMD(SPI_CAT_WIFI, 0xB3), // ticket -> per-AP counters/files
  SPI_ID_WIFI_EVIL_TWIN_RESET_SUBMISSIONS = SPI_CMD(SPI_CAT_WIFI, 0x44),
  SPI_ID_WIFI_CLIENT_SAVE_FLASH = SPI_CMD(SPI_CAT_WIFI, 0x45),
  SPI_ID_WIFI_CLIENT_SAVE_SD = SPI_CMD(SPI_CAT_WIFI, 0x46),
  SPI_ID_WIFI_AP_SAVE_FLASH = SPI_CMD(SPI_CAT_WIFI, 0x47),
  SPI_ID_WIFI_AP_SAVE_SD = SPI_CMD(SPI_CAT_WIFI, 0x48),
  SPI_ID_WIFI_PORT_SCAN_TARGET_RANGE = SPI_CMD(SPI_CAT_WIFI, 0x49),
  SPI_ID_WIFI_PORT_SCAN_TARGET_LIST = SPI_CMD(SPI_CAT_WIFI, 0x4A),
  SPI_ID_WIFI_PORT_SCAN_NETWORK = SPI_CMD(SPI_CAT_WIFI, 0x4B),
  SPI_ID_WIFI_PORT_SCAN_CIDR = SPI_CMD(SPI_CAT_WIFI, 0x4C),
  SPI_ID_WIFI_PORT_SCAN_STOP = SPI_CMD(SPI_CAT_WIFI, 0x4D),
  SPI_ID_WIFI_GET_MAC = SPI_CMD(SPI_CAT_WIFI, 0x4E),
  SPI_ID_WIFI_GET_IP_INFO = SPI_CMD(SPI_CAT_WIFI, 0x4F),
  SPI_ID_WIFI_QUICK_START = SPI_CMD(SPI_CAT_WIFI, 0x51),
  SPI_ID_WIFI_QUICK_STATUS = SPI_CMD(SPI_CAT_WIFI, 0x52),
  SPI_ID_WIFI_QUICK_STOP = SPI_CMD(SPI_CAT_WIFI, 0x53),
  SPI_ID_WIFI_QUICK_RECORD = SPI_CMD(SPI_CAT_WIFI, 0x54),
  SPI_ID_WIFI_QUICK_WHITELIST = SPI_CMD(SPI_CAT_WIFI, 0x55),
  SPI_ID_WIFI_QM_NODE_CONTROL = SPI_CMD(SPI_CAT_WIFI, 0x6B),
  SPI_ID_WIFI_QM_NODE_STATUS = SPI_CMD(SPI_CAT_WIFI, 0x6C),
  SPI_ID_WIFI_WARD_SCAN = SPI_CMD(SPI_CAT_WIFI, 0x59),
  SPI_ID_WIFI_WARD_STATUS = SPI_CMD(SPI_CAT_WIFI, 0x5A),
  SPI_ID_WIFI_WARD_RECORD = SPI_CMD(SPI_CAT_WIFI, 0x5B),
  SPI_ID_WIFI_HOST_PROBE_START = SPI_CMD(SPI_CAT_WIFI, 0x5C), // IPv4 string[16], async
  SPI_ID_WIFI_HOST_PROBE_STATUS = SPI_CMD(SPI_CAT_WIFI, 0x5D),
  SPI_ID_WIFI_HOST_PROBE_BATCH_START = SPI_CMD(SPI_CAT_WIFI, 0x5E),
  SPI_ID_WIFI_HOST_PROBE_BATCH_STATUS = SPI_CMD(SPI_CAT_WIFI, 0x5F),
  SPI_ID_WIFI_UDP_SCAN_START = SPI_CMD(SPI_CAT_WIFI, 0x60), // TCP list layout; max 32 ports.
  SPI_ID_WIFI_UDP_SCAN_STATUS = SPI_CMD(SPI_CAT_WIFI, 0x61),
  SPI_ID_WIFI_AP_STATUS =
      SPI_CMD(SPI_CAT_WIFI, 0x65), // version,len,channel,auth,max,hidden + SSID[32]
  SPI_ID_WIFI_GET_AP_CLIENT_COUNT = SPI_CMD(SPI_CAT_WIFI, 0x66), // response: client count u8
  SPI_ID_WIFI_GET_AP_CLIENTS = SPI_CMD(SPI_CAT_WIFI, 0x67), // response: count + MAC/RSSI records
  SPI_ID_WIFI_SAVED_LIST = SPI_CMD(SPI_CAT_WIFI, 0x62),   // offset u16 -> more,count,SSID[33]*count
  SPI_ID_WIFI_SAVED_FORGET = SPI_CMD(SPI_CAT_WIFI, 0x63), // SSID bytes -> ticket u32
  SPI_ID_WIFI_SAVED_FORGET_STATUS = SPI_CMD(SPI_CAT_WIFI, 0x64), // ticket u32 -> pending,error
  SPI_ID_WIFI_REGION_GET = SPI_CMD(SPI_CAT_WIFI, 0x68),
  SPI_ID_WIFI_REGION_SET = SPI_CMD(SPI_CAT_WIFI, 0x69),
  SPI_ID_WIFI_REGION_LIST = SPI_CMD(SPI_CAT_WIFI, 0x6A),
  SPI_ID_HOST_HOTSPOT_GET = SPI_CMD(SPI_CAT_WIFI, 0x77),
  SPI_ID_HOST_HOTSPOT_SAVE = SPI_CMD(SPI_CAT_WIFI, 0x78),
  SPI_ID_HOST_HOTSPOT_STATUS = SPI_CMD(SPI_CAT_WIFI, 0x79),
  SPI_ID_HOST_PORT_SCAN_START = SPI_CMD(SPI_CAT_WIFI, 0x70),
  SPI_ID_HOST_PORT_SCAN_STOP = SPI_CMD(SPI_CAT_WIFI, 0x71),
  SPI_ID_HOST_PORT_SCAN_STATUS = SPI_CMD(SPI_CAT_WIFI, 0x72),
  SPI_ID_HOST_PORT_SCAN_RESULTS = SPI_CMD(SPI_CAT_WIFI, 0x73),
  SPI_ID_HOST_PORT_ARCHIVE_BROWSE = SPI_CMD(SPI_CAT_WIFI, 0x74),
  SPI_ID_HOST_PORT_ARCHIVE_PAGE = SPI_CMD(SPI_CAT_WIFI, 0x75),
  SPI_ID_HOST_PORT_ARCHIVE_CLOSE = SPI_CMD(SPI_CAT_WIFI, 0x76),
  SPI_ID_WIFI_SCAN_STEP = SPI_CMD(SPI_CAT_WIFI, 0x56), // [bitmap slot u8], async
  SPI_ID_WIFI_SCAN_STEP_STATUS = SPI_CMD(SPI_CAT_WIFI, 0x57),
  SPI_ID_WIFI_SCAN_STEP_RECORD =
      SPI_CMD(SPI_CAT_WIFI, 0x58), // [index u16] -> spi_wifi_scan_record_t

  SPI_ID_WIFI_EVIL_TWIN_TMPL_BEGIN = SPI_CMD(SPI_CAT_WIFI, 0xA0),
  SPI_ID_WIFI_EVIL_TWIN_TMPL_CHUNK = SPI_CMD(SPI_CAT_WIFI, 0xA1),
  SPI_ID_WIFI_EVIL_TWIN_TMPL_CLEAR = SPI_CMD(SPI_CAT_WIFI, 0xA2),

  // Bluetooth Basic
  SPI_ID_BT_SCAN = SPI_CMD(SPI_CAT_BT, 0x50),
  SPI_ID_BT_SCAN_STATUS = SPI_CMD(SPI_CAT_BT, 0x7F), // P4 polls this: 1 = scan running
  SPI_ID_BT_CONNECT = SPI_CMD(SPI_CAT_BT, 0x51),
  SPI_ID_BT_DISCONNECT = SPI_CMD(SPI_CAT_BT, 0x52),
  SPI_ID_BT_GET_INFO = SPI_CMD(SPI_CAT_BT, 0x53),
  SPI_ID_BT_INIT = SPI_CMD(SPI_CAT_BT, 0x54),
  SPI_ID_BT_DEINIT = SPI_CMD(SPI_CAT_BT, 0x55),
  SPI_ID_BT_START = SPI_CMD(SPI_CAT_BT, 0x56),
  SPI_ID_BT_STOP = SPI_CMD(SPI_CAT_BT, 0x57),
  SPI_ID_BT_SET_RANDOM_MAC = SPI_CMD(SPI_CAT_BT, 0x58),
  SPI_ID_BT_START_ADV = SPI_CMD(SPI_CAT_BT, 0x59),
  SPI_ID_BT_STOP_ADV = SPI_CMD(SPI_CAT_BT, 0x5A),
  SPI_ID_BT_SET_MAX_POWER = SPI_CMD(SPI_CAT_BT, 0x5B),
  SPI_ID_BT_TRACKER_START = SPI_CMD(SPI_CAT_BT, 0x5C),
  SPI_ID_BT_TRACKER_STOP = SPI_CMD(SPI_CAT_BT, 0x5D),
  SPI_ID_BT_GET_ADDR_TYPE = SPI_CMD(SPI_CAT_BT, 0x5E),
  SPI_ID_BT_SAVE_ANNOUNCE_CFG = SPI_CMD(SPI_CAT_BT, 0x5F),

  // Bluetooth Apps & Attacks
  SPI_ID_BT_APP_SCANNER = SPI_CMD(SPI_CAT_BT, 0x60),
  SPI_ID_BT_APP_SNIFFER = SPI_CMD(SPI_CAT_BT, 0x61),
  SPI_ID_BT_APP_SPAM = SPI_CMD(SPI_CAT_BT, 0x62),
  SPI_ID_BT_APP_FLOOD = SPI_CMD(SPI_CAT_BT, 0x63),
  SPI_ID_BT_APP_SKIMMER = SPI_CMD(SPI_CAT_BT, 0x64),
  SPI_ID_BT_APP_TRACKER = SPI_CMD(SPI_CAT_BT, 0x65),
  SPI_ID_BT_APP_GATT_EXP = SPI_CMD(SPI_CAT_BT, 0x66),
  SPI_ID_BT_SPAM_LIST_LOAD = SPI_CMD(SPI_CAT_BT, 0x68),
  SPI_ID_BT_SPAM_LIST_BEGIN = SPI_CMD(SPI_CAT_BT, 0x69),
  SPI_ID_BT_SPAM_LIST_ITEM = SPI_CMD(SPI_CAT_BT, 0x6A),
  SPI_ID_BT_SPAM_LIST_COMMIT = SPI_CMD(SPI_CAT_BT, 0x6B),
  SPI_ID_BT_SCREEN_INIT = SPI_CMD(SPI_CAT_BT, 0x6C),
  SPI_ID_BT_SCREEN_DEINIT = SPI_CMD(SPI_CAT_BT, 0x6D),
  SPI_ID_BT_SCREEN_IS_ACTIVE = SPI_CMD(SPI_CAT_BT, 0x6E),
  SPI_ID_BT_SCREEN_SEND_PARTIAL = SPI_CMD(SPI_CAT_BT, 0x6F),
  SPI_ID_BT_L2CAP_STATUS = SPI_CMD(SPI_CAT_BT, 0x70),
  SPI_ID_BT_HID_INIT = SPI_CMD(SPI_CAT_BT, 0x71),
  SPI_ID_BT_HID_DEINIT = SPI_CMD(SPI_CAT_BT, 0x72),
  SPI_ID_BT_HID_IS_CONNECTED = SPI_CMD(SPI_CAT_BT, 0x73),
  SPI_ID_BT_HID_SEND_KEY = SPI_CMD(SPI_CAT_BT, 0x74),
  SPI_ID_BT_HID_SEND_MOUSE = SPI_CMD(SPI_CAT_BT, 0x75),

  SPI_ID_BT_GATT_STATUS = SPI_CMD(SPI_CAT_BT, 0x76),
  SPI_ID_BT_GATT_RECORD = SPI_CMD(SPI_CAT_BT, 0x77),
  SPI_ID_BT_GATT_READ = SPI_CMD(SPI_CAT_BT, 0x78),
  SPI_ID_BT_GATT_STOP = SPI_CMD(SPI_CAT_BT, 0x79),
  SPI_ID_BT_GET_ANNOUNCE_CFG = SPI_CMD(SPI_CAT_BT, 0x7A), // config[33], name_limit, peer_limit
  SPI_ID_BT_TRACKER_STATUS =
      SPI_CMD(SPI_CAT_BT, 0x7B), // version,active,valid,rssi,address[6],age_ms LE32
  // Request: kind (0 tracker, 1 skimmer), session LE32, index. Response:
  // v1,kind,active,count,index,valid,session LE32; if valid: address[6],addr_type,
  // rssi,age_ms LE32,type,name[32],reason[32],sample[10]. Header 10, record 97 bytes.
  SPI_ID_BT_DETECTOR_RECORD = SPI_CMD(SPI_CAT_BT, 0x7C),
  // P4 master preset: deferred persistence without changing live BLE.
  SPI_ID_HOST_BLE_PRESET_GET = SPI_CMD(SPI_CAT_BT, 0x7D),
  SPI_ID_HOST_BLE_PRESET_SAVE = SPI_CMD(SPI_CAT_BT, 0x7E),
  SPI_ID_HOST_BLE_PRESET_STATUS = SPI_CMD(SPI_CAT_BT, 0x80),

  // LoRa. The SX1262 is P4-local; real LoRa runs via the Meshtastic/MeshCore/
  // RNode stacks + the mesh phone bridges below. These two ids are RESERVED for a
  // future raw-LoRa command surface (custom/proprietary protocol) and are not yet
  // implemented on either chip — if built, it must be a P4-local host-link handler
  // driving the sx1262 driver, not a C5 relay.
  SPI_ID_LORA_RX = SPI_CMD(SPI_CAT_LORA, 0x80),
  SPI_ID_LORA_TX = SPI_CMD(SPI_CAT_LORA, 0x81),

  // Meshtastic phone bridge
  SPI_ID_MESH_BLE_INIT = SPI_CMD(SPI_CAT_MESH, 0x90),
  SPI_ID_MESH_BLE_STOP = SPI_CMD(SPI_CAT_MESH, 0x91),
  SPI_ID_MESH_WIFI_INIT = SPI_CMD(SPI_CAT_MESH, 0x92),
  SPI_ID_MESH_WIFI_STOP = SPI_CMD(SPI_CAT_MESH, 0x93),
  SPI_ID_MESH_FROMRADIO_PUSH = SPI_CMD(SPI_CAT_MESH, 0x94),
  SPI_ID_MESH_LOG_PUSH = SPI_CMD(SPI_CAT_MESH, 0x95),
  SPI_ID_MESH_STATUS = SPI_CMD(SPI_CAT_MESH, 0x96),
  SPI_ID_MESH_TORADIO_STREAM = SPI_CMD(SPI_CAT_MESH, 0x97),

  // MeshCore phone bridge
  SPI_ID_MCORE_BLE_INIT = SPI_CMD(SPI_CAT_MCORE, 0x98),
  SPI_ID_MCORE_BLE_STOP = SPI_CMD(SPI_CAT_MCORE, 0x99),
  SPI_ID_MCORE_TX_PUSH = SPI_CMD(SPI_CAT_MCORE, 0x9A),
  SPI_ID_MCORE_RX_STREAM = SPI_CMD(SPI_CAT_MCORE, 0x9B),
  SPI_ID_MCORE_STATUS = SPI_CMD(SPI_CAT_MCORE, 0x9C),

  // Companion host-link BLE relay (C5 owns BLE; transparent byte ferry — all
  // crypto/auth lives on the P4). Mirrors the MeshCore phone-bridge pattern.
  SPI_ID_HOST_BLE_INIT = SPI_CMD(SPI_CAT_HOST, 0xA0), // P4→C5: start GATT + advertise
  SPI_ID_HOST_BLE_STOP = SPI_CMD(SPI_CAT_HOST, 0xA1), // P4→C5: stop GATT
  SPI_ID_HOST_TX = SPI_CMD(SPI_CAT_HOST, 0xA2),       // P4→C5 push: device→app (BLE notify)
  SPI_ID_HOST_RX = SPI_CMD(SPI_CAT_HOST, 0xA3),       // C5→P4 stream: app→device (BLE write)
  SPI_ID_HOST_STATUS = SPI_CMD(SPI_CAT_HOST, 0xA4),   // poll BLE connection state
  SPI_ID_HOST_WEB_START = SPI_CMD(SPI_CAT_HOST, 0xA5),
  SPI_ID_HOST_WEB_STOP = SPI_CMD(SPI_CAT_HOST, 0xA6),
  SPI_ID_HOST_WEB_STATUS = SPI_CMD(SPI_CAT_HOST, 0xA7),
  SPI_ID_HOST_WEB_TX = SPI_CMD(SPI_CAT_HOST, 0xA8),
  SPI_ID_HOST_WEB_RX = SPI_CMD(SPI_CAT_HOST, 0xA9),

  // Session lifecycle (long-running operations)
  // Screen sharing (P4-native, over the USB host link — handled locally, never
  // relayed to the C5). START/STOP/KEY are app->device commands; FRAME is a
  // device->app STREAM carrying RGB565 row-strips of the live screen.
  SPI_ID_SCREEN_START = SPI_CMD(SPI_CAT_SCREEN, 0x01),
  SPI_ID_SCREEN_STOP = SPI_CMD(SPI_CAT_SCREEN, 0x02),
  SPI_ID_SCREEN_KEY = SPI_CMD(SPI_CAT_SCREEN, 0x03),
  SPI_ID_SCREEN_FRAME = SPI_CMD(SPI_CAT_SCREEN, 0x04),

  // IR (P4-native: RMT transmit/receive + DC torch). P4-local host-link
  // commands, handled on the P4 and never relayed to the C5; listed here so the
  // app, P4 and C5 share one id space and never collide.
  SPI_ID_IR_TX = SPI_CMD(SPI_CAT_IR, 0x01),           // app→device: send a decoded signal
  SPI_ID_IR_TX_RAW = SPI_CMD(SPI_CAT_IR, 0x02),       // app→device: send raw RMT symbols
  SPI_ID_IR_RX_START = SPI_CMD(SPI_CAT_IR, 0x03),     // app→device: start streaming capture
  SPI_ID_IR_RX_STOP = SPI_CMD(SPI_CAT_IR, 0x04),      // app→device: stop capture
  SPI_ID_IR_RX_FRAME = SPI_CMD(SPI_CAT_IR, 0x05),     // device→app STREAM: one decoded signal
  SPI_ID_IR_TORCH_ON = SPI_CMD(SPI_CAT_IR, 0x06),     // app→device: IR LED DC torch on
  SPI_ID_IR_TORCH_OFF = SPI_CMD(SPI_CAT_IR, 0x07),    // app→device: IR LED DC torch off
  SPI_ID_IR_RX_RAW_FRAME = SPI_CMD(SPI_CAT_IR, 0x08), // device→app STREAM: carrier/count/symbols
  SPI_ID_IR_FILE_OPEN = SPI_CMD(SPI_CAT_IR, 0x20),    // [path] -> count u16
  SPI_ID_IR_FILE_LIST = SPI_CMD(SPI_CAT_IR, 0x21),    // [offset u16] -> bounded rows
  SPI_ID_IR_FILE_SEND = SPI_CMD(SPI_CAT_IR, 0x22),    // [index u16]
  SPI_ID_IR_FILE_CLOSE = SPI_CMD(SPI_CAT_IR, 0x23),
  SPI_ID_IR_FILE_RENAME = SPI_CMD(SPI_CAT_IR, 0x25), // old/new stem lengths and bytes
  SPI_ID_IR_AC_SEND = SPI_CMD(SPI_CAT_IR, 0x24),     // protocol, power, mode, temperature, fan

  // Sub-GHz (P4-native, CC1101). P4-local host-link commands, never relayed.
  SPI_ID_SUBGHZ_RX_START = SPI_CMD(SPI_CAT_SUBGHZ, 0x01),       // [mode u8][preset u8][freq u32]
  SPI_ID_SUBGHZ_RX_FRAME = SPI_CMD(SPI_CAT_SUBGHZ, 0x02),       // device→app STREAM: one capture
  SPI_ID_SUBGHZ_RX_STOP = SPI_CMD(SPI_CAT_SUBGHZ, 0x03),        // stop receiver
  SPI_ID_SUBGHZ_TX_RAW = SPI_CMD(SPI_CAT_SUBGHZ, 0x04),         // [count u16][timings i32 * count]
  SPI_ID_SUBGHZ_REPLAY = SPI_CMD(SPI_CAT_SUBGHZ, 0x05),         // [name] replay a saved capture
  SPI_ID_SUBGHZ_SPECTRUM_START = SPI_CMD(SPI_CAT_SUBGHZ, 0x06), // [center u32][span u32]
  SPI_ID_SUBGHZ_SPECTRUM_LINE = SPI_CMD(SPI_CAT_SUBGHZ, 0x07),  // device→app STREAM: one sweep line
  SPI_ID_SUBGHZ_SPECTRUM_STOP = SPI_CMD(SPI_CAT_SUBGHZ, 0x08),  // stop spectrum sweep
  SPI_ID_SUBGHZ_LIST = SPI_CMD(SPI_CAT_SUBGHZ, 0x09),           // list saved captures via data pipe
  SPI_ID_SUBGHZ_DELETE = SPI_CMD(SPI_CAT_SUBGHZ, 0x0A),         // [name] delete a saved capture
  SPI_ID_SUBGHZ_CAPTURE_INFO = SPI_CMD(SPI_CAT_SUBGHZ, 0x0B),   // [sequence u32] -> UTF-8 fields
  SPI_ID_SUBGHZ_CAPTURE_SAVE = SPI_CMD(SPI_CAT_SUBGHZ, 0x0C),   // [sequence u32][name]
  SPI_ID_SUBGHZ_SAVE_STATUS = SPI_CMD(SPI_CAT_SUBGHZ, 0x0D),    // [sequence u32] -> done,error
  SPI_ID_SUBGHZ_RX_FINISH = SPI_CMD(SPI_CAT_SUBGHZ, 0x0E),      // finalize RAW without saving
  SPI_ID_SUBGHZ_TX_STOP = SPI_CMD(SPI_CAT_SUBGHZ, 0x0F),
  SPI_ID_SUBGHZ_TX_STATUS = SPI_CMD(SPI_CAT_SUBGHZ, 0x10),         // busy,error
  SPI_ID_SUBGHZ_REPLAY_CONTINUOUS = SPI_CMD(SPI_CAT_SUBGHZ, 0x11), // [name], until TX_STOP
  SPI_ID_SUBGHZ_SPECTRUM_STATUS = SPI_CMD(SPI_CAT_SUBGHZ, 0x12),   // polling,error
  SPI_ID_SUBGHZ_CONFIG_GET = SPI_CMD(SPI_CAT_SUBGHZ, 0x13),
  SPI_ID_SUBGHZ_CONFIG_SET = SPI_CMD(SPI_CAT_SUBGHZ, 0x14),
  SPI_ID_SUBGHZ_AUDIO_START = SPI_CMD(SPI_CAT_SUBGHZ, 0x15),
  SPI_ID_SUBGHZ_AUDIO_STATUS = SPI_CMD(SPI_CAT_SUBGHZ, 0x16),
  SPI_ID_SUBGHZ_AUDIO_STOP = SPI_CMD(SPI_CAT_SUBGHZ, 0x17),
  SPI_ID_SUBGHZ_DESCRIBE = SPI_CMD(SPI_CAT_SUBGHZ, 0x18), // bounded text fields -> native details

  // Audio (P4-native, speaker). P4-local host-link commands, never relayed.
  SPI_ID_AUDIO_SET_VOLUME = SPI_CMD(SPI_CAT_AUDIO, 0x01), // [pct u8]
  SPI_ID_AUDIO_SPEAKER_CATALOG = SPI_CMD(SPI_CAT_AUDIO, 0x20),
  SPI_ID_AUDIO_SPEAKER_START = SPI_CMD(SPI_CAT_AUDIO, 0x21),
  SPI_ID_AUDIO_SPEAKER_STATUS = SPI_CMD(SPI_CAT_AUDIO, 0x22),
  SPI_ID_AUDIO_SPEAKER_STOP = SPI_CMD(SPI_CAT_AUDIO, 0x23),
  SPI_ID_AUDIO_SPECTRUM_START = SPI_CMD(SPI_CAT_AUDIO, 0x24),
  SPI_ID_AUDIO_SPECTRUM_STATUS = SPI_CMD(SPI_CAT_AUDIO, 0x25),
  SPI_ID_AUDIO_SPECTRUM_STOP = SPI_CMD(SPI_CAT_AUDIO, 0x26),
  SPI_ID_AUDIO_RECORDER_OPEN = SPI_CMD(SPI_CAT_AUDIO, 0x28),
  SPI_ID_AUDIO_RECORDER_RECORD = SPI_CMD(SPI_CAT_AUDIO, 0x29),
  SPI_ID_AUDIO_RECORDER_PLAY = SPI_CMD(SPI_CAT_AUDIO, 0x2A),
  SPI_ID_AUDIO_RECORDER_SAVE = SPI_CMD(SPI_CAT_AUDIO, 0x2B),
  SPI_ID_AUDIO_RECORDER_STOP = SPI_CMD(SPI_CAT_AUDIO, 0x2C),
  SPI_ID_AUDIO_RECORDER_STATUS = SPI_CMD(SPI_CAT_AUDIO, 0x2D),
  SPI_ID_AUDIO_RECORDER_CLOSE = SPI_CMD(SPI_CAT_AUDIO, 0x2E),
  SPI_ID_AUDIO_TONE = SPI_CMD(SPI_CAT_AUDIO, 0x02),  // [freq u16][dur_ms u16][amp_pct u8]
  SPI_ID_AUDIO_CHIME = SPI_CMD(SPI_CAT_AUDIO, 0x03), // play the UI chime
  SPI_ID_AUDIO_CLICK = SPI_CMD(SPI_CAT_AUDIO, 0x04), // play the UI click
  SPI_ID_AUDIO_PLAYER_START = SPI_CMD(SPI_CAT_AUDIO, 0x10),
  SPI_ID_AUDIO_PLAYER_STOP = SPI_CMD(SPI_CAT_AUDIO, 0x11),
  SPI_ID_AUDIO_PLAYER_PAUSE = SPI_CMD(SPI_CAT_AUDIO, 0x12),
  SPI_ID_AUDIO_PLAYER_STATUS = SPI_CMD(SPI_CAT_AUDIO, 0x13),
  SPI_ID_AUDIO_PLAYER_SEEK = SPI_CMD(SPI_CAT_AUDIO, 0x14),
  SPI_ID_AUDIO_VIDEO_INFO = SPI_CMD(SPI_CAT_AUDIO, 0x15),
  SPI_ID_AUDIO_VIDEO_COVER = SPI_CMD(SPI_CAT_AUDIO, 0x16),

  // RGB status LED (P4-native). P4-local host-link commands, never relayed.
  SPI_ID_LED_SET_COLOR = SPI_CMD(SPI_CAT_LED, 0x01), // [r u8][g u8][b u8]
  SPI_ID_LED_CLEAR = SPI_CMD(SPI_CAT_LED, 0x02),     // turn the LED off
  SPI_ID_LED_BLINK = SPI_CMD(SPI_CAT_LED, 0x03),     // [r u8][g u8][b u8][dur_ms u16]
  SPI_ID_LED_SIGNAL = SPI_CMD(SPI_CAT_LED, 0x04),    // [which u8]: 0 info, 1 warning, 2 error

  // Companion BadUSB (P4-native; category 0x0C). Handled on the P4, never relayed.
  SPI_ID_BADUSB_RUN = SPI_CMD(SPI_CAT_BADUSB, 0x10),
  SPI_ID_BADUSB_ABORT = SPI_CMD(SPI_CAT_BADUSB, 0x11),
  SPI_ID_BADUSB_STATUS = SPI_CMD(SPI_CAT_BADUSB, 0x12),
  SPI_ID_BADUSB_RUN_CONFIGURED = SPI_CMD(SPI_CAT_BADUSB, 0x13),
  SPI_ID_BADUSB_MOUSE_START = SPI_CMD(SPI_CAT_BADUSB, 0x14),
  SPI_ID_BADUSB_MOUSE_INPUT = SPI_CMD(SPI_CAT_BADUSB, 0x15),
  SPI_ID_BADUSB_MOUSE_STATUS = SPI_CMD(SPI_CAT_BADUSB, 0x16),
  SPI_ID_BADUSB_KEY_INPUT =
      SPI_CMD(SPI_CAT_BADUSB, 0x17), // keycode, modifiers; owned interactive HID

  // Companion LoRa config + chat (P4-native; categories 0x0D/0x0E). Handled on
  // the P4, never relayed.
  SPI_ID_LORACFG_GET = SPI_CMD(SPI_CAT_LORACFG, 0x10),
  SPI_ID_LORACFG_SET = SPI_CMD(SPI_CAT_LORACFG, 0x11),
  SPI_ID_LORACHAT_START = SPI_CMD(SPI_CAT_LORACHAT, 0x10),
  SPI_ID_LORACHAT_STOP = SPI_CMD(SPI_CAT_LORACHAT, 0x11),
  SPI_ID_LORACHAT_SEND = SPI_CMD(SPI_CAT_LORACHAT, 0x12),
  SPI_ID_LORACHAT_JOIN = SPI_CMD(SPI_CAT_LORACHAT, 0x13),
  SPI_ID_LORACHAT_NODES = SPI_CMD(SPI_CAT_LORACHAT, 0x14),
  SPI_ID_LORACHAT_STATUS = SPI_CMD(SPI_CAT_LORACHAT, 0x15),
  SPI_ID_LORACHAT_DIRECT = SPI_CMD(SPI_CAT_LORACHAT, 0x16),
  SPI_ID_LORACHAT_ADVERTISE = SPI_CMD(SPI_CAT_LORACHAT, 0x17),
  SPI_ID_LORACFG_ALERTS_GET = SPI_CMD(SPI_CAT_LORACFG, 0x2C),
  SPI_ID_LORACFG_ALERTS_SET = SPI_CMD(SPI_CAT_LORACFG, 0x2D),
  SPI_ID_LORACFG_MC_POSITION_GET = SPI_CMD(SPI_CAT_LORACFG, 0x2A),
  SPI_ID_LORACFG_MC_POSITION_SET = SPI_CMD(SPI_CAT_LORACFG, 0x2B),
  SPI_ID_LORACFG_POSITION_GET = SPI_CMD(SPI_CAT_LORACFG, 0x28),
  SPI_ID_LORACFG_POSITION_SET = SPI_CMD(SPI_CAT_LORACFG, 0x29),
  SPI_ID_LORACHAT_LAB_START = SPI_CMD(SPI_CAT_LORACHAT, 0x19),
  SPI_ID_LORACHAT_LAB_STOP = SPI_CMD(SPI_CAT_LORACHAT, 0x1A),
  SPI_ID_LORACHAT_LAB_STATUS = SPI_CMD(SPI_CAT_LORACHAT, 0x1B),
  SPI_ID_LORACHAT_LAB_RESET = SPI_CMD(SPI_CAT_LORACHAT, 0x1C),
  SPI_ID_LORACHAT_TRACE_START = SPI_CMD(SPI_CAT_LORACHAT, 0x1D),
  SPI_ID_LORACHAT_TRACE_STATUS = SPI_CMD(SPI_CAT_LORACHAT, 0x1E),
  SPI_ID_LORACHAT_TRACE_CANCEL = SPI_CMD(SPI_CAT_LORACHAT, 0x1F),
  SPI_ID_LORACHAT_PEER_KEY = SPI_CMD(SPI_CAT_LORACHAT, 0x20),
  SPI_ID_LORACHAT_TELEMETRY = SPI_CMD(SPI_CAT_LORACHAT, 0x18),
  SPI_ID_LORACFG_MESHCORE_GET = SPI_CMD(SPI_CAT_LORACFG, 0x20),
  SPI_ID_LORACFG_MESHCORE_SET = SPI_CMD(SPI_CAT_LORACFG, 0x21),
  // Meshtastic preference kind: 0 region, 1 preset, 2 role.
  SPI_ID_LORACFG_MESHTASTIC_GET = SPI_CMD(SPI_CAT_LORACFG, 0x22),
  SPI_ID_LORACFG_MESHTASTIC_SET = SPI_CMD(SPI_CAT_LORACFG, 0x23),
  SPI_ID_LORACFG_CHANNEL_GET = SPI_CMD(SPI_CAT_LORACFG, 0x24),
  SPI_ID_LORACFG_CHANNEL_SET = SPI_CMD(SPI_CAT_LORACFG, 0x25),
  SPI_ID_LORACFG_MC_CHANNEL_GET = SPI_CMD(SPI_CAT_LORACFG, 0x26),
  SPI_ID_LORACFG_MC_CHANNEL_SET = SPI_CMD(SPI_CAT_LORACFG, 0x27),
  SPI_ID_LORACHAT_RX = SPI_CMD(SPI_CAT_LORACHAT, 0x60),

  SPI_ID_GROK_START = SPI_CMD(SPI_CAT_GROK, 0x01),
  SPI_ID_GROK_STOP = SPI_CMD(SPI_CAT_GROK, 0x02),
  SPI_ID_GROK_STATUS = SPI_CMD(SPI_CAT_GROK, 0x03),
  SPI_ID_GROK_TX = SPI_CMD(SPI_CAT_GROK, 0x04),
  SPI_ID_GROK_PULL = SPI_CMD(SPI_CAT_GROK, 0x05),

  // START: reader u8, optionally flags u8 + key[16] for UL AES/FeliCa Lite/Plus.
  // flags: 1 key present, 3 UL AES secure; credentials are scoped to this read.
  // START selectors 10..14 load UL/DESFire/FeliCa/NTAG4xx/Type4 saved profiles.
  // Payload: selector + 1..109 filename bytes (no NUL), under /sdcard/nfc/dumps.
  // START selector 42: Classic capture (one byte); 43: save retained capture + ticket u32.
  // Both return a new ticket. PAGE permits idle partial/cancelled Classic captures.
  // START 44 + ticket u32 releases an idle Classic result; echoes ticket, retry-safe.
  // START selector 45: loader selector u8, protocol u8, UID length u8, UID[10], filename bytes.
  // START selector 6: optional 22 bytes [6, mask, 5 x 4-byte SLIX passwords].
  // Mask bits: read, write, privacy, destroy, EAS/AFI; credentials are session-scoped.
  // START selector 46: Type 4 application creation, followed by confirmation byte 1.
  SPI_ID_NFC_PROTOCOL_START = SPI_CMD(SPI_CAT_NFC, 0x20),
  SPI_ID_NFC_PROTOCOL_STATUS = SPI_CMD(SPI_CAT_NFC, 0x21),
  SPI_ID_NFC_PROTOCOL_STOP = SPI_CMD(SPI_CAT_NFC, 0x22),
  SPI_ID_NFC_PROTOCOL_PAGE = SPI_CMD(SPI_CAT_NFC, 0x23),
  // EMULATE: completed file-load ticket u32; returns a new ticket. Status selectors 15..19.
  SPI_ID_NFC_PROTOCOL_EMULATE = SPI_CMD(SPI_CAT_NFC, 0x24),
  // WRITE_T4T: completed Type 4 load ticket u32; new ticket, status selector 20.
  SPI_ID_NFC_PROTOCOL_WRITE_T4T = SPI_CMD(SPI_CAT_NFC, 0x25),
  // APDU: session tickets, bounded status/history, explicitly confirmed submission.
  SPI_ID_NFC_APDU_START = SPI_CMD(SPI_CAT_NFC, 0x30),
  SPI_ID_NFC_APDU_STATUS = SPI_CMD(SPI_CAT_NFC, 0x31),
  SPI_ID_NFC_APDU_STOP = SPI_CMD(SPI_CAT_NFC, 0x32),
  SPI_ID_NFC_APDU_SUBMIT = SPI_CMD(SPI_CAT_NFC, 0x33),
  SPI_ID_NFC_APDU_HISTORY = SPI_CMD(SPI_CAT_NFC, 0x34),
  SPI_ID_NFC_APDU_CLEAR = SPI_CMD(SPI_CAT_NFC, 0x35),
  // EMV inspector: owned scan/file-load, status, cancellation, bounded application data.
  SPI_ID_NFC_EMV_START = SPI_CMD(SPI_CAT_NFC, 0x38),
  SPI_ID_NFC_EMV_STATUS = SPI_CMD(SPI_CAT_NFC, 0x39),
  SPI_ID_NFC_EMV_STOP = SPI_CMD(SPI_CAT_NFC, 0x3A),
  SPI_ID_NFC_EMV_CARD = SPI_CMD(SPI_CAT_NFC, 0x3B),
  SPI_ID_NFC_CONFIG_START = SPI_CMD(SPI_CAT_NFC, 0x40),
  SPI_ID_NFC_CONFIG_STATUS = SPI_CMD(SPI_CAT_NFC, 0x41),
  SPI_ID_NFC_CONFIG_STOP = SPI_CMD(SPI_CAT_NFC, 0x42),
  SPI_ID_NFC_CONFIG_SUBMIT = SPI_CMD(SPI_CAT_NFC, 0x43),
  SPI_ID_NFC_DICT_START = SPI_CMD(SPI_CAT_NFC, 0x48),
  SPI_ID_NFC_DICT_STATUS = SPI_CMD(SPI_CAT_NFC, 0x49),
  SPI_ID_NFC_DICT_STOP = SPI_CMD(SPI_CAT_NFC, 0x4A),
  SPI_ID_NFC_DICT_PAGE = SPI_CMD(SPI_CAT_NFC, 0x4B),
  SPI_ID_NFC_DICT_ADD = SPI_CMD(SPI_CAT_NFC, 0x4C),
  SPI_ID_NFC_P2P_START = SPI_CMD(SPI_CAT_NFC, 0x50),
  SPI_ID_NFC_P2P_STATUS = SPI_CMD(SPI_CAT_NFC, 0x51),
  SPI_ID_NFC_P2P_STOP = SPI_CMD(SPI_CAT_NFC, 0x52),
  // Compatible SD dump catalog: asynchronous batch, ticketed status and cancellation.
  SPI_ID_NFC_CATALOG_START = SPI_CMD(SPI_CAT_NFC, 0x58),
  SPI_ID_NFC_CATALOG_STATUS = SPI_CMD(SPI_CAT_NFC, 0x59),
  SPI_ID_NFC_CATALOG_STOP = SPI_CMD(SPI_CAT_NFC, 0x5A),
  SPI_ID_NFC_READ = SPI_CMD(SPI_CAT_NFC, 0x01),
  SPI_ID_NFC_RECOVER = SPI_CMD(SPI_CAT_NFC, 0x02),
  SPI_ID_NFC_STATUS = SPI_CMD(SPI_CAT_NFC, 0x03),
  SPI_ID_NFC_READ_BLOCK = SPI_CMD(SPI_CAT_NFC, 0x04),
  SPI_ID_NFC_WRITE_BLOCK = SPI_CMD(SPI_CAT_NFC, 0x05),
  SPI_ID_NFC_READ_IDENTIFIED = SPI_CMD(SPI_CAT_NFC, 0x06), // Read + session capture ticket
  SPI_ID_NFC_STORE_LIST = SPI_CMD(SPI_CAT_NFC, 0x10),
  SPI_ID_NFC_STORE_DELETE = SPI_CMD(SPI_CAT_NFC, 0x11),
  SPI_ID_NFC_STORE_DELETE_STATUS = SPI_CMD(SPI_CAT_NFC, 0x12),
  SPI_ID_NFC_STORE_DELETE_STOP = SPI_CMD(SPI_CAT_NFC, 0x13),
  SPI_ID_NFC_ARCHIVE_RENAME = SPI_CMD(SPI_CAT_NFC, 0x14), // shares mutation status/stop
  SPI_ID_NFC_ARCHIVE_DELETE =
      SPI_CMD(SPI_CAT_NFC, 0x15), // filename length u8 + bytes; mutation status/stop
  SPI_ID_NFC_ARCHIVE_COPY =
      SPI_CMD(SPI_CAT_NFC, 0x16), // filename length u8 + bytes; mutation status/stop
  SPI_ID_NFC_IDENTIFIED_SAVE =
      SPI_CMD(SPI_CAT_NFC, 0x17), // capture ticket + name; mutation status/stop
  SPI_ID_RFID_READ = SPI_CMD(SPI_CAT_RFID, 0x01),
  SPI_ID_RFID_RECOVER = SPI_CMD(SPI_CAT_RFID, 0x02),
  SPI_ID_RFID_STATUS = SPI_CMD(SPI_CAT_RFID, 0x03),
  SPI_ID_RFID_STORE_LIST = SPI_CMD(SPI_CAT_RFID, 0x10),
  SPI_ID_RFID_STORE_ADD = SPI_CMD(SPI_CAT_RFID, 0x11),
  SPI_ID_RFID_STORE_DELETE = SPI_CMD(SPI_CAT_RFID, 0x12),
  SPI_ID_RFID_START = SPI_CMD(SPI_CAT_RFID, 0x20),
  SPI_ID_RFID_POLL = SPI_CMD(SPI_CAT_RFID, 0x21),
  SPI_ID_RFID_STOP = SPI_CMD(SPI_CAT_RFID, 0x22),
  SPI_ID_RFID_CATALOG = SPI_CMD(SPI_CAT_RFID, 0x23),
  SPI_ID_RFID_ADJUST = SPI_CMD(SPI_CAT_RFID, 0x24),
  SPI_ID_RFID_SUGGEST = SPI_CMD(SPI_CAT_RFID, 0x25),
  SPI_ID_RFID_TIMER = SPI_CMD(SPI_CAT_RFID, 0x26),

  SPI_ID_SESSION_HEARTBEAT = SPI_CMD(SPI_CAT_SESSION, 0xF0),
  SPI_ID_SESSION_LOST = SPI_CMD(SPI_CAT_SESSION, 0xF1),
  SPI_ID_SESSION_STOP = SPI_CMD(SPI_CAT_SESSION, 0xF2)
} spi_id_t;

// SUBGHZ_RX_FRAME result kind at offset 4. Format-only records omit payload details.
#define SPI_SUBGHZ_RX_RAW         0U
#define SPI_SUBGHZ_RX_DECODED     1U
#define SPI_SUBGHZ_RX_FORMAT_ONLY 2U

/**
 * @brief Config-cache file ids, shared by the P4 (master) and C5 (consumer).
 * Each id maps to a fixed config path on each chip; the P4 owns the master copy
 * and pushes it to the C5 when the hashes differ. Keep this list in sync on both.
 */
typedef enum {
  SPI_CFG_WIFI_AP = 0,  // config/wifi/wifi_ap.conf
  SPI_CFG_BLE_ANNOUNCE, // config/bluetooth/ble_announce.conf
  SPI_CFG_BLE_SPAM,     // config/bluetooth/beacon_list.conf
  SPI_CFG_CHAT,         // config/chat/chat.conf
  SPI_CFG_CHAT_ADDRS,   // config/chat/addresses.conf
  SPI_CFG_GROK,         // config/grok.json, local pairing only; never cloud key
  SPI_CFG_COUNT
} spi_cfg_id_t;

/** @brief SPI_ID_SYSTEM_CFG_BEGIN request payload. */
typedef struct __attribute__((packed)) {
  uint8_t id;    ///< spi_cfg_id_t
  uint32_t size; ///< total config size in bytes
  uint32_t hash; ///< CRC32 of the config bytes (esp_crc32_le)
} spi_cfg_begin_t;

/**
 * @brief Device power state, sent P4→C5 as the SPI_ID_SYSTEM_POWER_STATE payload.
 */
typedef enum {
  SPI_POWER_ACTIVE = 0, ///< Keep the bridge awake.
  SPI_POWER_IDLE = 1,   ///< Short idle window; active operations veto sleep.
  SPI_POWER_DEEP = 3,   ///< Native deep sleep after reply completion; reset wakes the peer.
  SPI_POWER_SLEEP = 2,  ///< Screen off: longer idle window, same activity guards.
} spi_power_state_t;

#define SPI_POWER_REVISION     1
#define SPI_POWER_REQUEST_SIZE 2
#define SPI_POWER_IDLE_MS      500
#define SPI_POWER_SLEEP_MS     1000

/**
 * @brief Companion settings section id (payload byte 0 of SPI_ID_SYSTEM_CONFIG_*).
 * Each section maps to one tos_config global and one packed struct below.
 */
typedef enum {
  SPI_CFG_SECTION_DISPLAY = 0,
  SPI_CFG_SECTION_SOUND = 1,
  SPI_CFG_SECTION_CONNECTIVITY = 2,
  SPI_CFG_SECTION_LED = 3,
  SPI_CFG_SECTION_POWER = 4,
  SPI_CFG_SECTION_LED_COLORS = 5,
  SPI_CFG_SECTION_CHARGE_LIMIT = 6,
  SPI_CFG_SECTION_UI_SOUND = 7,
  SPI_CFG_SECTION_CLOCK = 8,
  SPI_CFG_SECTION_HAPTIC_INTENSITY = 9,
  SPI_CFG_SECTION_COUNT,
} spi_config_section_t;

/** @brief Display section (g_config_screen). */
typedef struct __attribute__((packed)) {
  uint8_t brightness;         // 0-100
  uint8_t rotation;           // 1 portrait, 2 landscape
  uint16_t auto_lock_seconds; // 0 = never
  uint8_t auto_dim;           // bool
} spi_cfg_display_t;

/** @brief Sound section (g_config_system). */
typedef struct __attribute__((packed)) {
  uint8_t volume;    // 0-100
  uint8_t vibration; // bool
} spi_cfg_sound_t;

/** @brief Connectivity section (g_config_wifi.enabled + g_config_ble.enabled). */
typedef struct __attribute__((packed)) {
  uint8_t wifi_enabled; // bool
  uint8_t ble_enabled;  // bool
} spi_cfg_connectivity_t;

/** @brief Power preference (native checked persistence). */
typedef struct __attribute__((packed)) {
  uint8_t battery_saver; // bool
} spi_cfg_power_t;

/** @brief Notification RGB colors, each 0x00RRGGBB. */
typedef struct __attribute__((packed)) {
  uint32_t info;
  uint32_t warning;
  uint32_t error;
} spi_cfg_led_colors_t;

/** @brief LED section (g_config_led.brightness). */
typedef struct __attribute__((packed)) {
  uint8_t brightness; // 0-100
} spi_cfg_led_t;

/**
 * @brief Screen-share control keys (payload byte 0 of SPI_ID_SCREEN_KEY).
 * The device maps these to the LVGL keypad (up/down/ok/back/left/right).
 */
typedef enum {
  SPI_SCREEN_KEY_UP = 0,
  SPI_SCREEN_KEY_DOWN = 1,
  SPI_SCREEN_KEY_LEFT = 2,
  SPI_SCREEN_KEY_RIGHT = 3,
  SPI_SCREEN_KEY_OK = 4,
  SPI_SCREEN_KEY_BACK = 5
} spi_screen_key_t;

/**
 * @brief Header of a SPI_ID_SCREEN_FRAME STREAM payload, followed by
 * (rows * width) RGB565 little-endian pixels. The screen is streamed as
 * horizontal row-strips; y==0 marks the first strip of a new frame.
 */
typedef struct __attribute__((packed)) {
  uint16_t y;     // row offset of this strip within the frame
  uint16_t rows;  // number of rows in this strip
  uint16_t width; // pixels per row (full screen width)
} spi_screen_strip_t;

/**
 * @brief SPI response status codes (payload byte 0 for RESP type).
 */
typedef enum {
  SPI_STATUS_OK = 0x00,
  SPI_STATUS_BUSY = 0x01,
  SPI_STATUS_ERROR = 0x02,
  SPI_STATUS_UNSUPPORTED = 0x03,
  SPI_STATUS_INVALID_ARG = 0x04,
  SPI_STATUS_NOT_FOUND = 0x05
} spi_status_t;

/**
 * @brief App-OTA state, reported by SPI_ID_SYSTEM_OTA_STATUS.
 */
typedef enum {
  SPI_OTA_STATE_IDLE = 0,      ///< No OTA in progress.
  SPI_OTA_STATE_ERASING = 1,   ///< esp_ota_begin erasing the target partition.
  SPI_OTA_STATE_READY = 2,     ///< Erased; ready to receive the .bin over UART0.
  SPI_OTA_STATE_RECEIVING = 3, ///< Receiving/writing the image.
  SPI_OTA_STATE_DONE = 4,      ///< Image validated and set to boot; C5 about to reboot.
  SPI_OTA_STATE_ERROR = 5      ///< Aborted (bad size, timeout, write/verify failure).
} spi_ota_state_t;

/**
 * @brief OTA progress snapshot (SPI_ID_SYSTEM_OTA_STATUS response payload).
 */
typedef struct __attribute__((packed)) {
  uint8_t state;          ///< spi_ota_state_t
  uint32_t bytes_written; ///< Bytes committed to flash so far (the per-block ACK).
} spi_ota_status_t;

/** @brief Where the C5 receives the firmware image after an OTA begin. */
typedef enum {
  SPI_OTA_TRANSPORT_SPI = 0, ///< Image bytes arrive as SPI_ID_SYSTEM_OTA_DATA chunks.
  SPI_OTA_TRANSPORT_UART = 1 ///< Image bytes arrive raw on UART0; control stays on SPI.
} spi_ota_transport_t;

/** @brief SPI_ID_SYSTEM_OTA_BEGIN request payload. */
typedef struct __attribute__((packed)) {
  uint32_t size;     ///< Image size in bytes.
  uint8_t transport; ///< spi_ota_transport_t
} spi_ota_begin_t;

// V2.03 board extension: fixed-width little-endian fields, reserved bytes zero.
// IR backend revision 1. Integers are little-endian; symbol words are explicitly
// encoded as two u16 values: duration_us bits 0..14, level bit 15.
#define SPI_IR_REVISION      1
#define SPI_IR_HEADER_SIZE   24
#define SPI_IR_SYMBOL_BYTES  4
#define SPI_IR_CHUNK_SYMBOLS 56
#define SPI_IR_TX_SYMBOLS    4096
#define SPI_IR_RX_SYMBOLS    512
#define SPI_IR_MAX_US        900000
#define SPI_IR_CARRIER_MIN   10000
#define SPI_IR_CARRIER_MAX   100000
#define SPI_IR_LEASE_MS      2000
#define SPI_IR_TORCH_MS      1000
#define SPI_IR_RX_TIMEOUT_MS 60000
#define SPI_IR_DURATION_MASK 0x7fff
#define SPI_IR_LEVEL_SHIFT   15

typedef enum {
  SPI_IR_OPEN = 0,
  SPI_IR_STATUS,
  SPI_IR_BEGIN,
  SPI_IR_UPLOAD,
  SPI_IR_COMMIT,
  SPI_IR_CAPTURE,
  SPI_IR_FETCH,
  SPI_IR_CANCEL,
  SPI_IR_CLOSE,
  SPI_IR_TORCH,
  SPI_IR_ACTION_COUNT,
} spi_ir_action_t;

typedef enum {
  SPI_IR_CLOSED = 0,
  SPI_IR_IDLE,
  SPI_IR_UPLOADING,
  SPI_IR_TX_PENDING,
  SPI_IR_TX_RUNNING,
  SPI_IR_RX_PENDING,
  SPI_IR_RX_RUNNING,
  SPI_IR_TORCH_PENDING,
  SPI_IR_TORCH_RUNNING,
  SPI_IR_STOPPING,
  SPI_IR_DONE,
  SPI_IR_STATE_COUNT,
} spi_ir_state_t;

typedef struct __attribute__((packed)) {
  uint64_t epoch; // OPEN: client nonce; other actions: server epoch
  uint32_t operation;
  uint8_t action;
  uint8_t revision;
  uint16_t count;  // BEGIN: total; UPLOAD/FETCH: chunk size
  uint16_t offset; // symbols, not bytes
  uint16_t reserved;
  uint32_t value; // BEGIN: carrier Hz; CAPTURE: timeout ms
} spi_ir_request_t;

typedef struct __attribute__((packed)) {
  uint64_t epoch;
  uint32_t operation;
  int32_t result; // operation esp_err_t, NOT_FINISHED until teardown completes
  uint8_t state;
  uint8_t revision;
  uint16_t count;  // captured/expected total symbols
  uint16_t offset; // uploaded symbols, or FETCH chunk offset
  uint16_t reserved;
} spi_ir_reply_t;

#define SPI_BOARD_REVISION          2
#define SPI_BOARD_MODEL_V203        0x0203
#define SPI_BOARD_LEASE_MS          5000
#define SPI_BOARD_CAP_AMP           (1U << 0)
#define SPI_BOARD_CAP_HAPTIC        (1U << 1)
#define SPI_BOARD_CAP_USB           (1U << 2)
#define SPI_BOARD_CAP_HAPTIC_INPUT  (1U << 3)
#define SPI_BOARD_OUTPUT_MASK       (SPI_BOARD_CAP_AMP | SPI_BOARD_CAP_HAPTIC | SPI_BOARD_CAP_USB)
#define SPI_BOARD_CAP_SLEEP         (1U << 4)
#define SPI_BOARD_CAP_DEEP_SLEEP    (1U << 5)
#define SPI_BOARD_CAPS              (SPI_BOARD_OUTPUT_MASK | SPI_BOARD_CAP_HAPTIC_INPUT)
#define SPI_BOARD_SAFE_VALUES       SPI_BOARD_CAP_USB
#define SPI_BOARD_AMP               0
#define SPI_BOARD_HAPTIC            1
#define SPI_BOARD_USB               2
#define SPI_BOARD_CONTROL_COUNT     3
#define SPI_BOARD_INPUT_INT_HIGH    1
#define SPI_BOARD_INPUT_IRQ_PENDING 2

typedef struct __attribute__((packed)) {
  uint16_t protocol;
  uint16_t revision;
  uint16_t model;
  uint16_t reserved;
  uint64_t client;
} spi_board_negotiate_t;

typedef struct __attribute__((packed)) {
  uint16_t protocol;
  uint16_t revision;
  uint16_t model;
  uint16_t reserved;
  uint32_t capabilities;
  uint32_t lease_ms;
  uint64_t epoch;
} spi_board_caps_t;

typedef struct __attribute__((packed)) {
  uint64_t epoch;
} spi_board_query_t;

typedef struct __attribute__((packed)) {
  uint64_t epoch;
  uint16_t revision;
  uint8_t control;
  uint8_t value;
} spi_board_set_t;

typedef struct __attribute__((packed)) {
  uint64_t epoch;
  uint8_t values;
  uint8_t valid;
  uint8_t inputs;
  uint8_t reserved;
} spi_board_state_t;

/** @brief SPI_ID_SYSTEM_INFO response payload: C5 chip identity. */
typedef struct __attribute__((packed)) {
  uint8_t chip_model;     ///< esp_chip_model_t
  uint16_t chip_revision; ///< major*100 + minor
  uint8_t mac[6];         ///< base MAC
  uint32_t free_heap;     ///< current free heap in bytes
} spi_sys_info_t;

/**
 * @brief SPI frame header (7 bytes: 5-byte framing + a 2-byte CRC-16).
 *
 * Packed so the layout is identical byte-for-byte on the P4 and C5 (both
 * little-endian). `crc` is validated on every received frame; a mismatch means
 * the bus corrupted the frame and the receiver drops it (see spi_frame_valid).
 */
typedef struct __attribute__((packed)) {
  uint8_t sync;
  uint8_t type;     // spi_type_t
  uint8_t category; // spi_cat_t
  uint8_t op;       // operation within the category
  uint8_t length;   // Payload length
  uint16_t crc;     // CRC-16 over [type,category,op,length] + data
} spi_header_t;

/** Read the packed command identifier (spi_id_t) from a header. */
static inline uint16_t spi_header_cmd(const spi_header_t *h) {
  return SPI_CMD(h->category, h->op);
}

/** Write a packed command identifier (spi_id_t) into a header. */
static inline void spi_header_set_cmd(spi_header_t *h, uint16_t cmd) {
  h->category = SPI_CMD_CAT(cmd);
  h->op = SPI_CMD_OP(cmd);
}

#define SPI_ETHERNET_MTU               1514
#define SPI_ETHERNET_HEADER_SIZE       14
#define SPI_ETHERNET_CAP_PACKET        UINT32_C(1)
#define SPI_ETHERNET_CAP_COMPANION_AP  UINT32_C(2)
#define SPI_ETHERNET_REQUEST_META_SIZE 4
#define SPI_ETHERNET_REPLY_META_SIZE   5
#define SPI_ETHERNET_CHUNK             240
#define SPI_ETHERNET_MAC_SIZE          6
#define SPI_ETHERNET_SSID_SIZE         33
#define SPI_ETHERNET_STATE_DHCP        1
#define SPI_ETHERNET_STATE_SHARING     2
#define SPI_ETHERNET_STATE_ERROR       3

typedef struct __attribute__((packed)) {
  uint32_t token;
  uint8_t mac[SPI_ETHERNET_MAC_SIZE];
} spi_ethernet_start_t;
typedef struct __attribute__((packed)) {
  uint32_t token;
  uint16_t sequence;
  uint16_t offset;
  uint16_t total;
} spi_ethernet_fragment_t;
typedef struct __attribute__((packed)) {
  uint32_t token;
  uint8_t state;
  int32_t error;
  uint32_t ip, mask, gateway;
  uint32_t dropped;
  char ssid[SPI_ETHERNET_SSID_SIZE];
} spi_ethernet_status_t;

// Frame integrity (CRC-16/CCITT via the ROM implementation). The CRC covers the
// header's [type,category,op,length] plus the `data_len` data bytes that follow
// the header in the frame buffer; the sync byte (framing marker) and the crc
// field itself are excluded. Header and data are always contiguous in a frame
// buffer, so callers pass only the data length: header.length for CMD/RESP
// frames, or (2 + batch_len) for STREAM frames (whose header.length is 0 and
// whose real size lives in the leading u16 of the payload).
static inline uint16_t spi_frame_crc(const spi_header_t *h, uint16_t data_len) {
  uint16_t crc = esp_rom_crc16_le(0xFFFF, &h->type, 4);
  if (data_len > 0) {
    crc = esp_rom_crc16_le(crc, (const uint8_t *)h + sizeof(spi_header_t), data_len);
  }
  return crc;
}

/** Stamp the CRC into a freshly built frame (call after header + data are set). */
static inline void spi_frame_seal(spi_header_t *h, uint16_t data_len) {
  uint16_t c = spi_frame_crc(h, data_len);
  memcpy(&h->crc, &c, sizeof(c)); // memcpy: crc is at an odd (packed) offset
}

/** True if the frame's stored CRC matches a recompute over `data_len` bytes. */
static inline bool spi_frame_valid(const spi_header_t *h, uint16_t data_len) {
  uint16_t stored;
  memcpy(&stored, &h->crc, sizeof(stored));
  return stored == spi_frame_crc(h, data_len);
}

// Session protocol — see spi_bridge/README.md "Session Lifecycle"
#define SPI_SESSION_INVALID_ID 0u
#define SPI_SESSION_WINDOW     64u

/** Sent by C5 as response payload to a long-running START command.
 *  Valid only if the SPI response status byte is SPI_STATUS_OK. */
typedef struct __attribute__((packed)) {
  uint32_t session_id;
} spi_session_resp_t;

/** Sent by P4 every ~2s to keep a session alive and ack streams received. */
typedef struct __attribute__((packed)) {
  uint32_t session_id;
  uint32_t last_acked_seq; // highest stream seq P4 has processed
} spi_heartbeat_req_t;

/** C5 reply to heartbeat. */
typedef struct __attribute__((packed)) {
  uint8_t alive; // 1 if session still active, 0 if not found / different op
} spi_heartbeat_resp_t;

/** Prefixed to every stream payload from a session-managed operation. */
typedef struct __attribute__((packed)) {
  uint32_t session_id;
  uint32_t seq;
} spi_stream_meta_t;

/** Sent by P4 in payload of long-running STOP commands. */
typedef struct __attribute__((packed)) {
  uint32_t session_id;
} spi_session_stop_req_t;

/** Stream emitted by C5 when a session is auto-killed by the watchdog. */
typedef struct __attribute__((packed)) {
  uint32_t session_id;
  uint16_t cmd; // spi_id_t of the lost operation
} spi_session_lost_t;

// Rounded up to a multiple of 4 bytes: SPI DMA transfers must be word-aligned
// in length, and the 7-byte header would otherwise make the frame size odd.
#define SPI_FRAME_SIZE (((sizeof(spi_header_t) + SPI_MAX_PAYLOAD) + 3u) & ~3u)

#define SPI_WIFI_QUICK_DEFAULT_SECONDS 45
#define SPI_WIFI_QUICK_MAC_LEN         6
#define SPI_WIFI_QUICK_VENDOR_LEN      20
#define SPI_WIFI_QUICK_SSID_LEN        33
#define SPI_WIFI_QUICK_SSID_UNKNOWN    0
#define SPI_WIFI_QUICK_SSID_HIDDEN     1
#define SPI_WIFI_QUICK_SSID_KNOWN      2
#define SPI_WIFI_QUICK_BEACON          (1u << 0)
#define SPI_WIFI_QUICK_PROBE           (1u << 1)
#define SPI_WIFI_QUICK_OTHER           (1u << 2)
#define SPI_WIFI_QUICK_ESPRESSIF_OUI   (1u << 3)
#define SPI_WIFI_QUICK_ESPNOW          (1u << 4)
#define SPI_WIFI_QUICK_LOCAL_MAC       (1u << 5)

typedef enum {
  SPI_WIFI_QUICK_IDLE = 0,
  SPI_WIFI_QUICK_RUNNING,
  SPI_WIFI_QUICK_DONE,
  SPI_WIFI_QUICK_CANCELLED,
  SPI_WIFI_QUICK_ERROR,
  SPI_WIFI_QUICK_STATE_COUNT
} spi_wifi_quick_state_t;

/** Additive v8 extension; new callers must handle unsupported commands on older peers. */
typedef struct __attribute__((packed)) {
  uint8_t duration_seconds; // 30, 45 or 60; zero selects 45
  uint8_t band;             // SPI_WIFI_BAND_*; zero includes both bands, 2.4 GHz first
} spi_wifi_quick_config_t;

typedef struct __attribute__((packed)) {
  uint8_t state;
  uint32_t elapsed_ms;
  uint32_t error; // esp_err_t from capture/setup/cleanup
  uint32_t dropped_observations;
  uint32_t overflow_observations; // capacity reached; not a unique-device count
  uint16_t total_count;
  uint16_t unknown_count;
} spi_wifi_quick_status_t;

typedef struct __attribute__((packed)) {
  uint8_t mac[SPI_WIFI_QUICK_MAC_LEN];
  char vendor[SPI_WIFI_QUICK_VENDOR_LEN];
  uint32_t frames;
  uint32_t first_seen_ms;
  uint32_t last_seen_ms;
  uint16_t evidence;
  int8_t rssi_avg;
  int8_t rssi_min;
  int8_t rssi_max;
  uint8_t channel; // last observed channel
  uint8_t observation_windows;
  uint8_t oui_points;
  uint8_t fingerprint_points;
  uint8_t proximity_points;
  uint8_t persistence_points;
  uint8_t score; // priority index, never a probability
  uint8_t is_authorized;
  uint8_t should_investigate;
  uint8_t bssid[SPI_WIFI_QUICK_MAC_LEN];
  char ssid[SPI_WIFI_QUICK_SSID_LEN];
  uint8_t ssid_state; // derived only from observed beacon/probe response, never probe requests
} spi_wifi_quick_record_t;

typedef struct __attribute__((packed)) {
  uint16_t index;
  uint8_t include_authorized;
} spi_wifi_quick_record_req_t;

typedef struct __attribute__((packed)) {
  uint8_t mac[SPI_WIFI_QUICK_MAC_LEN];
  uint8_t is_authorized; // upsert/remove exact MAC; RAM-only, max 32 entries
} spi_wifi_quick_whitelist_req_t;

// Larger fixed transfer size used by Ethernet EXCHANGE and SYSTEM_STREAM, which
// batches many stream records into one transfer to amortize per-frame overhead.
// Other commands keep SPI_FRAME_SIZE. Both sizes are multiples of 4 for SPI DMA.
// SYSTEM_STREAM layout (after the 7-byte header, type = STREAM):
//   [u16 batch_len][record]... where each record = [u16 op][u8 len][len bytes]
// and `record` data is exactly what session_manager queued (meta + payload).
// EXCHANGE instead uses [u16 body_len][u32 token][packet] in CMD requests and
// [u16 body_len][u32 token][u8 RX status][packet] in STREAM replies, short length=0.
#define SPI_STREAM_FRAME_SIZE 2048

// SPI-only envelope. USB/BLE retain spi_header_t and their existing framing.
#define SPI_TRANSPORT_MAGIC              UINT32_C(0x32505354)
#define SPI_TRANSPORT_REVISION           1
#define SPI_TRANSPORT_HELLO              1
#define SPI_TRANSPORT_REQUEST            2
#define SPI_TRANSPORT_RESPONSE           3
#define SPI_TRANSPORT_FETCH              4
#define SPI_TRANSPORT_RECOVER            5
#define SPI_TRANSPORT_RECOVERY_PAUSE_MS  50
#define SPI_TRANSPORT_RECOVERY_BROADCAST UINT64_MAX
#define SPI_TRANSPORT_HEADER_SIZE        32
#define SPI_TRANSPORT_FRAME_SIZE         (SPI_FRAME_SIZE + SPI_TRANSPORT_HEADER_SIZE)
#define SPI_TRANSPORT_STREAM_SIZE        (SPI_STREAM_FRAME_SIZE + SPI_TRANSPORT_HEADER_SIZE)

typedef struct __attribute__((packed)) {
  uint32_t magic;
  uint8_t revision;
  uint8_t kind;
  uint16_t frame_size;
  uint64_t master_session;
  uint64_t slave_session;
  uint32_t sequence;
  uint16_t crc;
  uint16_t reserved;
} spi_transport_header_t;

static inline uint16_t spi_transport_crc(const uint8_t *packet, uint16_t frame_size) {
  uint16_t crc = esp_rom_crc16_le(0xFFFF, packet, SPI_TRANSPORT_HEADER_SIZE - 4);
  return esp_rom_crc16_le(crc, packet + SPI_TRANSPORT_HEADER_SIZE, frame_size);
}

static inline void spi_transport_seal(uint8_t *packet,
                                      uint16_t frame_size,
                                      uint8_t kind,
                                      uint64_t master,
                                      uint64_t slave,
                                      uint32_t sequence) {
  spi_transport_header_t header = {.magic = SPI_TRANSPORT_MAGIC,
                                   .revision = SPI_TRANSPORT_REVISION,
                                   .kind = kind,
                                   .frame_size = frame_size,
                                   .master_session = master,
                                   .slave_session = slave,
                                   .sequence = sequence};
  memcpy(packet, &header, sizeof(header));
  header.crc = spi_transport_crc(packet, frame_size);
  memcpy(packet, &header, sizeof(header));
}

static inline bool
spi_transport_valid(const uint8_t *packet, size_t available, spi_transport_header_t *out_header) {
  if (!packet || !out_header || available < SPI_TRANSPORT_HEADER_SIZE)
    return false;
  spi_transport_header_t header;
  memcpy(&header, packet, sizeof(header));
  if (header.magic != SPI_TRANSPORT_MAGIC || header.revision != SPI_TRANSPORT_REVISION ||
      header.reserved || !header.master_session || !header.sequence ||
      (header.frame_size != SPI_FRAME_SIZE && header.frame_size != SPI_STREAM_FRAME_SIZE) ||
      header.frame_size > available - SPI_TRANSPORT_HEADER_SIZE ||
      header.kind < SPI_TRANSPORT_HELLO || header.kind > SPI_TRANSPORT_RECOVER ||
      header.crc != spi_transport_crc(packet, header.frame_size))
    return false;
  *out_header = header;
  return true;
}

static inline bool spi_transport_matches(const spi_transport_header_t *header,
                                         uint64_t master,
                                         uint64_t slave,
                                         uint32_t sequence) {
  return header->kind == SPI_TRANSPORT_RESPONSE && header->master_session == master &&
         header->slave_session == slave && header->sequence == sequence;
}

/**
 * @brief WiFi connect request payload.
 * Send only the SSID field to reuse saved credentials (NOT_FOUND if absent).
 * A full payload supplies a password; an empty password explicitly joins an open network.
 */
typedef struct {
  char ssid[32];
  char password[64];
} __attribute__((packed)) spi_wifi_connect_t;

/**
 * @brief WiFi AP configuration payload.
 */
typedef struct {
  char ssid[32];
  char password[64];
  uint8_t max_conn;
  char ip_addr[16];
  uint8_t enabled;
} __attribute__((packed)) spi_wifi_ap_config_t;

#define SPI_WIFI_REGION_VERSION     1U
#define SPI_WIFI_REGION_PAGE_SIZE   6U
#define SPI_WIFI_REGION_NAME_MAX    24U
#define SPI_WIFI_REGION_LIST_HEADER 3U

typedef struct {
  uint8_t version;
  char country[2];
  uint8_t policy; // 0: automatic, 1: selected country
  uint8_t first_channel;
  uint8_t channel_count;
  uint32_t channel_mask;
} __attribute__((packed)) spi_wifi_region_t;
#ifdef __cplusplus
static_assert(sizeof(spi_wifi_region_t) == 10, "Wi-Fi region wire size");
#else
_Static_assert(sizeof(spi_wifi_region_t) == 10, "Wi-Fi region wire size");
#endif

/** @brief One currently connected AP station. */
typedef struct {
  uint8_t mac[6];
  int8_t rssi;
} __attribute__((packed)) spi_wifi_ap_client_t;

/**
 * @brief Bluetooth device info response payload.
 */
typedef struct {
  uint8_t mac[6];
  uint8_t running;
  uint8_t initialized;
  uint16_t connected_count;
} __attribute__((packed)) spi_bt_info_t;

/**
 * @brief Bluetooth announce configuration payload.
 */
typedef struct {
  char name[32];
  uint8_t max_conn;
} __attribute__((packed)) spi_bt_announce_config_t;

/**
 * @brief System status response payload.
 */
typedef struct {
  uint8_t wifi_active;
  uint8_t wifi_connected;
  uint8_t bt_running;
  uint8_t bt_initialized;
} __attribute__((packed)) spi_system_status_t;

/**
 * @brief WiFi sniffer statistics payload.
 */
#define SPI_WIFI_SPECTRUM_BIN_COUNT 39

typedef struct {
  uint32_t packets;
  uint32_t deauths;
  uint32_t buffer_usage;
  int8_t signal_rssi;
  bool handshake_captured;
  bool pmkid_captured;
  // Extended monitor stats (appended; older readers can ignore the tail).
  uint32_t beacons;     // mgmt beacon frames
  uint32_t probe_reqs;  // mgmt probe requests
  uint32_t probe_resps; // mgmt probe responses
  uint32_t data_frames; // data frames
  uint32_t ctrl_frames; // control frames
  uint32_t mgmt_frames; // all management frames
  uint32_t pkts_2ghz;   // frames captured on 2.4 GHz
  uint32_t pkts_5ghz;   // frames captured on 5 GHz
  uint32_t unique_aps;  // distinct BSSIDs seen (approximate)
  uint8_t channel;      // channel of the last captured frame
  int8_t last_rssi;     // RSSI of the last captured frame (sniffer, not signal monitor)
  // Bins 0..13 are channels 1..14. Bins 14..38 are channels
  // 36..64, 100..144 and 149..165 in their legal four-channel steps.
  // The P4 derives live rates from consecutive cumulative snapshots.
  uint32_t channel_packets[SPI_WIFI_SPECTRUM_BIN_COUNT];
  int8_t channel_peak_rssi[SPI_WIFI_SPECTRUM_BIN_COUNT];
  uint16_t capture_attempts;
  uint16_t capture_failures;
  uint8_t capture_hold_seconds;
  uint8_t capture_ap_attempt;
} __attribute__((packed)) spi_sniffer_stats_t;

#define SPI_WIFI_SNIFFER_MAX_DATA (SPI_MAX_PAYLOAD - 4)

/** Band selector shared by survey and passive monitor commands. */
#define SPI_WARD_MAX_RECORDS 128
/** Dedicated scan snapshot; raw SSID bytes, independent of the generic result pipe. */
typedef struct {
  uint32_t generation;
  int32_t error;
  uint16_t count, total;
  uint8_t busy, band;
} __attribute__((packed)) spi_ward_status_t;
typedef struct {
  uint32_t generation;
  uint16_t index;
} __attribute__((packed)) spi_ward_request_t;
typedef struct {
  uint8_t bssid[6], ssid[33], channel, authmode;
  int8_t rssi;
} __attribute__((packed)) spi_ward_record_t;

#define SPI_WIFI_BAND_DUAL 0u
#define SPI_WIFI_BAND_2G   1u
#define SPI_WIFI_BAND_5G   2u

#define SPI_WIFI_SCAN_2G_SLOTS   14u
#define SPI_WIFI_SCAN_5G_SLOTS   28u
#define SPI_WIFI_SCAN_SLOT_COUNT (SPI_WIFI_SCAN_2G_SLOTS + SPI_WIFI_SCAN_5G_SLOTS)

typedef struct {
  uint32_t error;
  uint16_t count;
  uint8_t busy;
} __attribute__((packed)) spi_wifi_scan_step_status_t;

/**
 * Optional payload for SPI_ID_WIFI_SCAN. Older callers may send no payload,
 * which remains equivalent to a dual-band active scan with driver defaults.
 */
typedef struct {
  uint8_t band;    // SPI_WIFI_BAND_* selector
  uint8_t passive; // 0 = active, 1 = passive
  uint16_t dwell_min_ms;
  uint16_t dwell_max_ms;
} __attribute__((packed)) spi_wifi_scan_config_t;

/**
 * @brief Compact WiFi scan result, served by SPI_ID_WIFI_APP_SCAN_AP through the
 * generic data pipe. Fixed-size and explicit (unlike the raw wifi_ap_record_t)
 * so the companion app parses it without depending on the IDF struct layout.
 * STEP_RECORD uses this layout for a legacy uint16 index request (raw SSID).
 * APP_SCAN_AP sanitizes SSID to printable ASCII; empty means hidden.
 */
typedef struct {
  uint8_t bssid[6]; // AP MAC
  int8_t rssi;      // signal strength, dBm
  uint8_t channel;  // primary channel
  uint8_t authmode; // wifi_auth_mode_t value (0=open, 3=wpa2, 6=wpa3, ...)
  uint8_t ssid[33]; // null-terminated, sanitized ASCII ('' = hidden)
} __attribute__((packed)) spi_wifi_scan_record_t;

/**
 * @brief Detailed WiFi scan result, served by SPI_ID_WIFI_APP_SCAN_AP_DETAIL
 * through the same data pipe. Superset of spi_wifi_scan_record_t adding the
 * secondary channel, pairwise/group ciphers, PHY flags and country code so the
 * companion app can show a full AP profile. Fixed-size and explicit.
 */
typedef struct {
  uint8_t bssid[6];        // AP MAC
  int8_t rssi;             // signal strength, dBm
  uint8_t channel;         // primary channel
  uint8_t second;          // wifi_second_chan_t (0 none, 1 above, 2 below)
  uint8_t authmode;        // wifi_auth_mode_t value
  uint8_t pairwise_cipher; // wifi_cipher_type_t
  uint8_t group_cipher;    // wifi_cipher_type_t
  uint8_t phy;             // bit0 b, 1 g, 2 n, 3 ax, 4 LR, 5 WPS; STEP also 6 a, 7 ac
  uint8_t country[3];      // country code (cc), null-padded
  uint8_t ssid[33];        // null-terminated, sanitized ASCII ('' = hidden)
} __attribute__((packed)) spi_wifi_scan_record_ex_t;

#define SPI_WIFI_SCAN_DETAIL_VERSION 1
#define SPI_WIFI_SCAN_PHY_B          0x01u
#define SPI_WIFI_SCAN_PHY_G          0x02u
#define SPI_WIFI_SCAN_PHY_N          0x04u
#define SPI_WIFI_SCAN_PHY_AX         0x08u
#define SPI_WIFI_SCAN_PHY_LR         0x10u
#define SPI_WIFI_SCAN_PHY_WPS        0x20u
#define SPI_WIFI_SCAN_PHY_A          0x40u
#define SPI_WIFI_SCAN_PHY_AC         0x80u
#define SPI_WIFI_SCAN_FIELD_UNKNOWN  UINT8_MAX

/** STEP_RECORD: uint16 index retains compact response; this request returns ex. */
typedef struct {
  uint16_t index;
  uint8_t version;
} __attribute__((packed)) spi_wifi_scan_detail_request_t;

/**
 * @brief WiFi sniffer stream fragment.
 *
 * A single 802.11 frame can exceed one SPI transfer (payload capped at
 * SPI_MAX_PAYLOAD), so the C5 splits large frames into ordered fragments and
 * the P4 reassembles them. rssi/channel/total_len are repeated on every
 * fragment so the P4 can validate cheaply. frag_off is this fragment's byte
 * offset within the full frame; SPI_WIFI_SNIFFER_FRAG_MORE is set on every
 * fragment except the last. A frame that fits in one transfer is a single
 * fragment with frag_off == 0 and the MORE bit clear.
 *
 * Max data bytes per fragment = SPI_MAX_PAYLOAD - sizeof(spi_stream_meta_t)
 * - sizeof(spi_wifi_sniffer_frame_t).
 */
typedef struct {
  int8_t rssi;        // dBm signal of the frame
  uint8_t channel;    // primary channel
  uint16_t total_len; // full 802.11 frame length across all fragments
  uint16_t frag_off;  // byte offset of this fragment within the frame
  uint8_t frag_len;   // data bytes carried by this fragment
  uint8_t flags;      // SPI_WIFI_SNIFFER_FRAG_* bits
  uint8_t data[0];
} __attribute__((packed)) spi_wifi_sniffer_frame_t;

#define SPI_WIFI_SNIFFER_FRAG_MORE 0x01u // more fragments follow this one
#define SPI_WIFI_SNIFFER_FRAME_MAX 2346  // max reassembled 802.11 frame (bytes)

// Max frame bytes carried by a single fragment (transfer cap minus the stream
// meta prepended by the session layer minus this fragment header).
#define SPI_WIFI_SNIFFER_FRAG_DATA_MAX \
  ((int)(SPI_MAX_PAYLOAD - sizeof(spi_stream_meta_t) - sizeof(spi_wifi_sniffer_frame_t)))

/**
 * @brief BLE sniffer stream frame.
 */
typedef struct {
  uint8_t addr[6];
  uint8_t addr_type;
  int8_t rssi;
  uint8_t len;
  uint8_t data[31];
} __attribute__((packed)) spi_ble_sniffer_frame_t;

/**
 * @brief WiFi IP info response payload.
 */
typedef struct {
  uint8_t interface; // 0 = STA, 1 = AP
  uint8_t mac[6];
  uint32_t ip;
  uint32_t netmask;
  uint32_t gw;
} __attribute__((packed)) spi_wifi_ip_info_t;

#define SPI_WIFI_HOST_PROBE_IP_LENGTH 16
#define SPI_WIFI_HOST_PROBE_BATCH_MAX 8

typedef struct __attribute__((packed)) {
  uint32_t error;
  uint8_t is_running;
  uint8_t is_reachable;
  uint8_t reserved[2];
} spi_wifi_host_probe_status_t;

typedef struct __attribute__((packed)) {
  uint32_t first_ip; // Network byte order; consecutive addresses.
  uint8_t count;
  uint8_t reserved[3];
} spi_wifi_host_probe_batch_req_t;

typedef struct __attribute__((packed)) {
  uint32_t error;
  uint32_t first_ip;
  uint16_t reachable_mask; // Bit i corresponds to first_ip + i.
  uint8_t count;
  uint8_t is_running;
} spi_wifi_host_probe_batch_status_t;

typedef struct __attribute__((packed)) {
  uint32_t error;
  uint8_t is_running;
  uint8_t reserved[3];
} spi_wifi_udp_scan_status_t;

/**
 * @brief Port scan request with target IP and port range.
 */
typedef struct {
  char ip[16];
  uint16_t start_port;
  uint16_t end_port;
  uint16_t max_results;
  uint8_t reserved[2];
} __attribute__((packed)) spi_port_scan_range_req_t;

/**
 * @brief Port scan request for a network IP range.
 */
typedef struct {
  char start_ip[16];
  char end_ip[16];
  uint16_t start_port;
  uint16_t end_port;
  uint16_t max_results;
  uint8_t scan_type; // 0 = port range, 1 = port list
  uint8_t reserved;
} __attribute__((packed)) spi_port_scan_network_req_t;

/**
 * @brief Port scan request using CIDR notation.
 */
typedef struct {
  char base_ip[16];
  uint8_t cidr;
  uint8_t scan_type; // 0 = port range, 1 = port list
  uint16_t start_port;
  uint16_t end_port;
  uint16_t max_results;
} __attribute__((packed)) spi_port_scan_cidr_req_t;

/**
 * @brief Port scan result record.
 */
typedef struct {
  char ip_str[16];
  uint16_t port;
  uint8_t protocol; // 0 = TCP, 1 = UDP
  uint8_t status;   // 0 = OPEN, 1 = OPEN_FILTERED, 2 = FILTERED
  char banner[64];
} __attribute__((packed)) spi_port_scan_result_t;

/**
 * @brief Meshtastic transport init payload.
 *
 * Sent with SPI_ID_MESH_BLE_INIT and SPI_ID_MESH_WIFI_INIT.
 */
typedef struct {
  uint32_t node_num;
} __attribute__((packed)) spi_mesh_init_t;

/**
 * @brief Chunk header for fragmented Meshtastic transport frames.
 *
 * Each StreamAPI protobuf frame is split into 1..255 chunks of up to
 * SPI_MESH_CHUNK_PAYLOAD_MAX bytes. Receivers reassemble per seq.
 */
typedef struct {
  uint8_t seq;
  uint8_t chunk_idx;
  uint8_t total_chunks;
  uint8_t flags;
} __attribute__((packed)) spi_mesh_chunk_hdr_t;

#define SPI_MESH_CHUNK_FLAG_LAST   0x01
#define SPI_MESH_PAYLOAD_LIMIT     255
#define SPI_MESH_CHUNK_PAYLOAD_MAX (SPI_MESH_PAYLOAD_LIMIT - sizeof(spi_mesh_chunk_hdr_t))

/**
 * @brief Meshtastic transport status payload.
 *
 * Returned by SPI_ID_MESH_STATUS.
 */
typedef struct {
  uint8_t ble_connected;
  uint8_t ble_subscribed;
  uint8_t tcp_clients;
  uint8_t logradio_subscribed;
  uint32_t fromnum_counter;
} __attribute__((packed)) spi_mesh_status_t;

/**
 * @brief MeshCore BLE init payload.
 *
 * Sent with SPI_ID_MCORE_BLE_INIT. The C5 builds the advertised name as
 * "<name_prefix>-XXXX" (last 4 hex of MAC) and uses `pin` as the static
 * passkey for SC + MITM + DISP_ONLY pairing.
 */
typedef struct {
  char name_prefix[16];
  uint32_t pin;
} __attribute__((packed)) spi_mcore_init_t;

/**
 * @brief MeshCore transport status payload.
 *
 * Returned by SPI_ID_MCORE_STATUS.
 */
typedef struct {
  uint8_t ble_connected;
  uint8_t ble_subscribed;
  uint8_t reserved[2];
} __attribute__((packed)) spi_mcore_status_t;

/**
 * @brief Companion host-link BLE init payload.
 *
 * Sent with SPI_ID_HOST_BLE_INIT. The C5 advertises as "<name_prefix>-XXXX"
 * (last 4 hex of MAC). BLE bonding is "just works" (LE Secure Connections,
 * no MITM) — the host-link PSK/HMAC envelope on the P4 is the trust boundary.
 */
typedef struct {
  char name_prefix[16];
} __attribute__((packed)) spi_host_init_t;

/**
 * @brief Companion host-link transport status payload.
 *
 * Returned by SPI_ID_HOST_STATUS.
 */
typedef struct {
  uint8_t ble_connected;
  uint8_t ble_subscribed;
  uint8_t reserved[2];
} __attribute__((packed)) spi_host_status_t;

#define SPI_HOST_WEB_FRAME_MAX 4096
#define SPI_HOST_WEB_PORT      80
#define SPI_HOST_WEB_IP_LEN    16
#define SPI_HOST_WEB_CHUNK_MAX (SPI_MAX_PAYLOAD - sizeof(spi_host_web_chunk_t))

typedef struct {
  uint32_t session;
  uint16_t offset;
  uint16_t total;
} __attribute__((packed)) spi_host_web_chunk_t;

typedef struct {
  uint32_t session;
  uint8_t running;
  uint8_t connected;
  uint8_t authenticated;
  uint8_t tx_credits; // Complete frames available in the HTTP output queue.
  char address[SPI_HOST_WEB_IP_LEN];
} __attribute__((packed)) spi_host_web_status_t;

// P4 reports the authentication state only for the matching HTTP session.
typedef struct {
  uint32_t session;
  uint8_t authenticated;
} __attribute__((packed)) spi_host_web_poll_t;

#ifdef __cplusplus
}
#endif

#endif // SPI_PROTOCOL_H
