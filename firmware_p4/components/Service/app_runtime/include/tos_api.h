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

// The stable ABI between TentacleOS and a loaded app. An app links against
// nothing in the firmware: it receives one const tos_api_t* at entry and reaches
// every device function through it. This header is the whole contract and the
// one thing code review must guard forever.
//
// Compatibility rules:
//   - MAJOR breaks. An app requiring a different major is refused at load.
//   - MINOR is additive only. New calls are appended and bump the minor; an app
//     may require firmware minor >= the one it was built against.
//   - Never reorder or remove a field within a major version.

#ifndef TOS_API_H
#define TOS_API_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef ESP_PLATFORM
// Firmware build (inside ESP-IDF): use the real types.
#include "esp_err.h"
#include "host_link_dispatch.h"
#else
// Standalone SDK build (app compiled on a PC, no ESP-IDF): self-contained.
typedef int esp_err_t;
typedef struct host_link_handler host_link_handler_t; // opaque to apps
// The subset of esp_err.h codes the ABI can return (values match ESP-IDF).
#define ESP_OK                  0
#define ESP_FAIL                -1
#define ESP_ERR_NO_MEM          0x101
#define ESP_ERR_INVALID_ARG     0x102
#define ESP_ERR_INVALID_STATE   0x103
#define ESP_ERR_INVALID_SIZE    0x104
#define ESP_ERR_NOT_FOUND       0x105
#define ESP_ERR_NOT_SUPPORTED   0x106
#define ESP_ERR_TIMEOUT         0x107
#define ESP_ERR_INVALID_VERSION 0x10A
#endif

#define TOS_ABI_VERSION_MAJOR 1
// 1.21 = owned windowed Sub-GHz RX/spectrum sessions and teardown.
// 1.15 = bounded Sub-GHz spectrum sweep.
// 1.14 = queued text submission to an already active native LoRa mesh.
// 1.13 = bounded Sub-GHz capture and raw transmission.
// 1.12 = read-only native Sub-GHz results and LoRa chat history.
// 1.11 = decoded IR receive/send.
// 1.10 = native NFC discovery and LF RFID reads (optional unsupported NFC calls are NULL).
// 1.9 = ui->image (retained image widget from app-provided LVGL .bin bytes).
// 1.8 = read-only fs subsystem. NOTE: 1.7 was briefly a (removed) IMU subsystem in
// dev; fs took a fresh minor so a firmware built during the IMU era rejects an
// fs app at the load gate instead of mismatching its api->fs pointer.
#define TOS_ABI_VERSION_MINOR 30
// 1.30 = host-link unregister waits for in-flight app callbacks before unloading.
// 1.29 = owned external USB UHF inventory and checked CSV export.
// 1.28 = USB thermal camera and canvas theme snapshots.
// 1.25 = owned RTL-SDR USB receiver sessions.
// 1.24 = reserved external header SPI/GPIO sessions.

/** Log levels; values match esp_log_level_t so they pass straight through. */
typedef enum {
  TOS_LOG_NONE = 0,
  TOS_LOG_ERROR = 1,
  TOS_LOG_WARN = 2,
  TOS_LOG_INFO = 3,
  TOS_LOG_DEBUG = 4,
  TOS_LOG_VERBOSE = 5,
} tos_log_level_t;

/**
 * Capabilities an app requests in its manifest and the API enforces per call.
 * The loader grants only what the manifest asked for and the user approved; a
 * gated call by an app without the matching grant returns ESP_ERR_NOT_SUPPORTED.
 */
typedef enum {
  TOS_CAP_FS_READ = 1u << 0,
  TOS_CAP_FS_WRITE = 1u << 1,
  TOS_CAP_RADIO_TX = 1u << 2, // WiFi/BT/SubGHz/LoRa/IR transmit
  TOS_CAP_RADIO_RX = 1u << 3,
  TOS_CAP_HID = 1u << 4,      // BadUSB / HID injection
  TOS_CAP_UI = 1u << 5,       // screen / LED / on-device UI
  TOS_CAP_HOSTLINK = 1u << 6, // register companion (host_link) commands
  TOS_CAP_USB_HOST = 1u << 9, // powered USB host receiver
  TOS_CAP_HEADER = 1u << 8,   // raw external header SPI/GPIO access
  TOS_CAP_CONSOLE = 1u << 7,  // register console commands
} tos_cap_t;

// --- Device subsystems -----------------------------------------------------
// Each subsystem is its own sub-struct reached via a pointer in tos_api_t
// (`api->wifi->scan()`). This is the pattern for growing the ABI: add a new
// `tos_<subsystem>_api_t` and one pointer here; existing apps are unaffected.

/** One access point from a scan. */
typedef struct {
  char ssid[33];
  uint8_t bssid[6];
  int8_t rssi;
  uint8_t channel;
  uint8_t authmode; ///< esp-idf wifi_auth_mode_t value
} tos_wifi_ap_t;

/**
 * WiFi. Discovery + station control run on the P4; monitors and attacks run on
 * the C5 radio. Reads are ungated; scan/monitor need `radio-rx`; connect and
 * anything that transmits (attacks, channel hop) need `radio-tx`. The session
 * calls return a session id; end them with `session_stop`.
 */
typedef struct tos_wifi_api {
  esp_err_t (*scan)(void); ///< blocks until the scan finishes (radio-rx)
  int (*ap_count)(void);
  esp_err_t (*ap_get)(int index, tos_wifi_ap_t *out);
  bool (*is_connected)(void);
  const char *(*connected_ssid)(void);
  esp_err_t (*connect)(const char *ssid, const char *password); ///< radio-tx
  esp_err_t (*disconnect)(void);                                ///< radio-tx

  esp_err_t (*sniffer_start)(uint8_t type, uint8_t channel, bool monitor, uint32_t *out_session);
  esp_err_t (*deauth_detect)(uint32_t *out_session); ///< radio-rx
  esp_err_t (*probe_monitor)(uint32_t *out_session); ///< radio-rx
  esp_err_t (*signal_monitor)(const uint8_t bssid[6], uint8_t channel, uint32_t *out_session);

  esp_err_t (*deauth)(const uint8_t bssid[6],
                      const uint8_t client[6],
                      uint8_t type,
                      uint8_t channel,
                      uint32_t *out_session); ///< radio-tx
  esp_err_t (*deauth_broadcast)(const uint8_t bssid[6], uint8_t type, uint8_t channel);
  esp_err_t (*flood)(uint8_t type, const uint8_t bssid[6], uint8_t channel, uint32_t *out_session);
  esp_err_t (*beacon_spam)(const char *ssid_list_path, uint32_t *out_session); ///< NULL = random
  esp_err_t (*evil_twin)(const char *ssid, uint32_t *out_session);

  esp_err_t (*session_stop)(uint32_t session); ///< stop any session above
  esp_err_t (*channel_hop)(bool enable);       ///< radio-tx
} tos_wifi_api_t;

/** One BLE device from a scan. */
typedef struct {
  char name[32];
  uint8_t addr[6];
  uint8_t addr_type; ///< NimBLE address type: 0 public, 1 random
  int8_t rssi;
} tos_ble_device_t;

/**
 * BLE. The C5 serialises the whole Bluetooth host, so BLE is one-owner: a call
 * fails with ESP_ERR_INVALID_STATE (BUSY) when the companion BLE link or another
 * app holds the radio. Scan/monitors need `radio-rx`; connect/MAC/adv/spam/flood
 * need `radio-tx`; the HID keyboard (BadBLE) needs `hid`. The session calls
 * return a session id ended with `session_stop`.
 */
typedef struct tos_ble_api {
  esp_err_t (*scan)(uint32_t duration_ms); ///< blocks until the scan finishes (radio-rx)
  int (*device_count)(void);
  esp_err_t (*device_get)(int index, tos_ble_device_t *out);

  esp_err_t (*connect)(const uint8_t addr[6], uint8_t addr_type); ///< radio-tx
  esp_err_t (*disconnect)(void);
  esp_err_t (*set_random_mac)(void); ///< MAC spoof (radio-tx)
  esp_err_t (*adv_start)(void);      ///< radio-tx
  esp_err_t (*adv_stop)(void);

  esp_err_t (*sniffer_start)(uint32_t *out_session);              ///< radio-rx
  esp_err_t (*spam)(uint8_t attack_index, uint32_t *out_session); ///< radio-tx (see SDK spam table)
  esp_err_t (*flood)(const uint8_t addr[6], uint8_t addr_type, uint32_t *out_session); ///< radio-tx
  esp_err_t (*skimmer_detect)(uint32_t *out_session);                                  ///< radio-rx
  esp_err_t (*tracker_detect)(uint32_t *out_session); ///< radio-rx (tracker/AirTag detector)
  esp_err_t (*session_stop)(uint32_t session);

  // BLE HID keyboard (BadBLE). hid_start advertises a HID peripheral and holds
  // the radio until hid_stop; send keys once a target connects.
  esp_err_t (*hid_start)(void); ///< hid
  esp_err_t (*hid_stop)(void);
  bool (*hid_is_connected)(void);
  esp_err_t (*hid_send_key)(uint8_t modifier, uint8_t keycode); ///< hid
} tos_ble_api_t;

// UI subsystem (api->ui): create and drive a full-screen widget UI on the 240x320
// display. Optional — an app that never touches api->ui owns no screen. Every call
// needs TOS_CAP_UI. No LVGL type crosses this ABI: widgets are opaque handles,
// geometry is int, colour is packed 0x00RRGGBB. The display is single-owner: while
// one app holds the screen, another app's screen_open returns ESP_ERR_INVALID_STATE.
typedef uint32_t tos_ui_obj_t;        ///< opaque widget handle; 0 == none/error
#define TOS_UI_NONE ((tos_ui_obj_t)0) ///< the "no widget" / root-parent sentinel
typedef uint32_t tos_rgb_t;           ///< 0x00RRGGBB (firmware packs to the panel)

typedef enum {
  TOS_KEY_UP = 1,
  TOS_KEY_DOWN,
  TOS_KEY_LEFT,
  TOS_KEY_RIGHT,
  TOS_KEY_OK,
  TOS_KEY_BACK,
} tos_ui_key_t;
typedef enum { TOS_KEY_RELEASE = 0, TOS_KEY_PRESS = 1, TOS_KEY_REPEAT = 2 } tos_ui_action_t;
typedef struct {
  uint8_t key;    ///< tos_ui_key_t
  uint8_t action; ///< tos_ui_action_t
} tos_ui_event_t;

/** Runs on the app task with the LVGL lock already held (see batch). Keep it
 *  short and non-blocking: no delay/yield/should_stop, no SD/SPI I/O. */
typedef void (*tos_ui_batch_cb)(void *user);

typedef struct {
  uint32_t background, text, muted, accent, border, selection;
} tos_ui_theme_t;

typedef struct tos_ui_api {
  // Screen lifecycle. Opt-in: nothing exists until screen_open().
  esp_err_t (*screen_open)(void); ///< create + show the full-bleed 240x320 screen
  void (*screen_close)(void);     ///< dismiss now (a normal return / kill also reclaims it)
  void (*metrics)(int32_t *w, int32_t *h); ///< usable size in px (240x320)

  // Retained builders. parent == TOS_UI_NONE attaches to the screen root. Return a
  // handle to keep, or TOS_UI_NONE on error. Strings are COPIED by the firmware.
  tos_ui_obj_t (*label)(tos_ui_obj_t parent, int32_t x, int32_t y, const char *text);
  tos_ui_obj_t (*rect)(tos_ui_obj_t parent, int32_t x, int32_t y, int32_t w, int32_t h);
  tos_ui_obj_t (*bar)(
      tos_ui_obj_t parent, int32_t x, int32_t y, int32_t w, int32_t h, int32_t min, int32_t max);

  // Retained mutators. Call anytime from the app loop; each locks internally and
  // is a harmless no-op on a stale/invalid handle.
  esp_err_t (*set_text)(tos_ui_obj_t h, const char *text); ///< label; copies the string
  esp_err_t (*set_value)(tos_ui_obj_t h, int32_t v);       ///< bar
  esp_err_t (*set_pos)(tos_ui_obj_t h, int32_t x, int32_t y);
  esp_err_t (*set_size)(tos_ui_obj_t h, int32_t w, int32_t ht);
  esp_err_t (*set_text_color)(tos_ui_obj_t h, tos_rgb_t rgb);
  esp_err_t (*set_bg_color)(tos_ui_obj_t h, tos_rgb_t rgb);
  esp_err_t (*set_hidden)(tos_ui_obj_t h, bool hidden);
  esp_err_t (*del)(tos_ui_obj_t h); ///< delete a widget and its descendants

  // Atomic frame: take the LVGL lock once, run cb (app task, lock held), release.
  // Cheaper than N separate setters for a periodic redraw; no mid-frame repaint.
  esp_err_t (*batch)(tos_ui_batch_cb cb, void *user);

  // Input: non-blocking drain on the app task. 1 = event dequeued, 0 = none.
  int (*poll_event)(tos_ui_event_t *out);

  // Canvas (direct-panel) mode (ABI 1.6) — for games/emulators that push full
  // frames. Mutually exclusive with the widget builders on the same session: after
  // canvas_begin(), label/rect/bar return TOS_UI_NONE. canvas_begin() reports the
  // physical panel size (240x320, always portrait). canvas_blit() copies a
  // little-endian RGB565 rect (row-major, stride == w) to (x,y); the firmware owns
  // byte-order and DMA. canvas_end() (or a normal return / kill) reclaims it.
  esp_err_t (*canvas_begin)(int32_t *w, int32_t *h);
  esp_err_t (*canvas_blit)(const void *rgb565, int32_t x, int32_t y, int32_t w, int32_t h);
  void (*canvas_end)(void);

  // Retained image widget (ABI 1.9). Decodes an LVGL .bin (the same format the
  // asset tooling and the .hb icon use: [magic_cf u32][w u16][h u16][pixels]) that
  // the app carries in its own image, copies the pixels into firmware memory and
  // shows them at (x,y). Widget-mode only (TOS_UI_NONE in canvas mode). Bounded to
  // the 240x320 panel; returns TOS_UI_NONE on a bad or oversized blob. The copy is
  // freed with the widget, so the app's bytes need not outlive the call.
  tos_ui_obj_t (*image)(
      tos_ui_obj_t parent, int32_t x, int32_t y, const void *bin, uint32_t bin_len);
  esp_err_t (*get_theme)(tos_ui_theme_t *out); ///< minor 28+: copied RGB888 theme
} tos_ui_api_t;

/** One directory entry from tos_fs_api.list(). */
typedef struct {
  char name[64]; ///< entry name only (no path)
  uint32_t size; ///< file size in bytes (0 for directories)
  bool is_dir;   ///< true if a subdirectory
} tos_fs_dirent_t;

/**
 * Read-only filesystem access to the SD card (ABI 1.8). Needs TOS_CAP_FS_READ.
 * Every path must be absolute under "/sdcard" (others are refused). Provides
 * directory listing and streaming file reads; there is no write path.
 */
typedef struct tos_fs_api {
  int (*list)(const char *path, tos_fs_dirent_t *out, int max); ///< entry count, or <0
  long (*size)(const char *path);                               ///< bytes, or -1 if missing
  void *(*open)(const char *path);                              ///< read handle, or NULL
  int (*read)(void *handle, void *buf, int len);                ///< bytes read, 0=EOF, <0 err
  int (*seek)(void *handle, long offset);                       ///< absolute seek; 0 ok, <0 err
  void (*close)(void *handle);
} tos_fs_api_t;

// Native radio contracts. A published table may implement only a subset;
// unsupported function pointers are NULL and must be checked before use.
// Reads need TOS_CAP_RADIO_RX and transmissions need TOS_CAP_RADIO_TX.
// ABI 1.12 Sub-GHz/LoRa expose observations of native services only: they do
// not start, retune, transmit or stop a radio. Active sessions remain optional.

/** A Sub-GHz signal from the receiver. `decoded` is false for an unrecognised
 *  capture (only the raw timings via get_raw are then meaningful). */
typedef struct {
  char protocol[32]; ///< decoder name, "" if not decoded
  bool decoded;
  uint32_t freq_hz;
  uint32_t value;  ///< decoded key value (protocol-defined)
  uint32_t serial; ///< decoded serial/id
  uint8_t bit_count;
  uint8_t btn; ///< decoded button/command nibble
} tos_subghz_signal_t;

#define TOS_SUBGHZ_SPECTRUM_BINS 80

/** One complete bounded RSSI sweep; bin i is start_hz + i * step_hz. */
typedef struct {
  uint32_t start_hz;
  uint32_t step_hz;
  float dbm[TOS_SUBGHZ_SPECTRUM_BINS];
} tos_subghz_spectrum_t;

/**
 * Sub-GHz (CC1101). Capture on a frequency/preset, read decoded results or raw
 * timings, and transmit raw pulse trains or replay a saved capture. Decoded
 * replay is only possible for protocols with a registered encoder; the
 * others are decode-only and replay() returns ESP_ERR_NOT_SUPPORTED for them,
 * while RAW replay and tx_raw use bounded pulse validation. Timings are microseconds, signed:
 * +mark / -space.
 */
#define TOS_SUBGHZ_DIAG_VERSION    1U
#define TOS_SUBGHZ_DIAG_MAX_SLOTS  256U
#define TOS_SUBGHZ_DIAG_MAX_PULSES 1024U
#define TOS_SUBGHZ_DIAG_REG_COUNT  47U
#define TOS_SUBGHZ_DIAG_PA_COUNT   8U
#define TOS_SUBGHZ_DIAG_MAX_MS     30000U

/* ABI 1.27: explicit finite diagnostic RX; ordinary sessions allocate no trace. */
typedef struct {
  uint32_t frequency_hz;
  uint32_t duration_ms;
  uint16_t slots;
  uint8_t preset;
  uint8_t mode;    /* 0 EOF+decode, 1 diagnostic partial RAW */
  uint8_t rf_path; /* 0 automatic, 1..4 explicit RX diagnostic path */
  uint8_t reserved[3];
} tos_subghz_diag_config_t;

typedef struct {
  uint32_t version;
  uint32_t session;
  uint32_t record_sequence;
  uint32_t event_sequence;
  uint32_t arm_sequence;
  uint32_t flags;
  uint32_t kind;
  uint64_t callback_us;
  uint64_t worker_begin_us;
  uint64_t rearm_begin_us;
  uint64_t rearm_end_us;
  uint64_t decode_begin_us;
  uint64_t decode_end_us;
  uint64_t status_sample_us;
  uint32_t raw_count;
  uint32_t filtered_count;
  uint32_t removed_short_count;
  uint32_t symbol_count;
  int32_t receive_error;
  int32_t status_error;
  uint8_t rssi_raw;
  uint8_t marcstate;
  uint8_t pktstatus;
  uint8_t freqest;
  tos_subghz_signal_t signal;
} tos_subghz_diag_record_t;

typedef struct {
  uint32_t version;
  uint32_t session;
  uint32_t phase;
  uint32_t mode;
  uint32_t callbacks;
  uint32_t callback_queue_drops;
  uint32_t staging_drops;
  uint32_t status_samples;
  uint32_t terminal_inflight_discarded;
  uint32_t ring_drops;
  uint32_t queued;
  uint32_t dequeued;
  uint32_t ring_high_water;
  uint32_t arms;
  uint32_t arm_failures;
  uint32_t cleanups;
  uint32_t partial_callbacks;
  uint32_t cleanup_failures;
  uint32_t waits_without_event;
  uint32_t zero_symbol_events;
  uint32_t full_buffer_events;
  uint32_t latest_mailbox_overwrites;
  uint64_t start_us;
  uint64_t deadline_us;
  uint64_t stopped_us;
  uint64_t now_us;
  uint64_t initial_readback_us;
  int32_t initial_readback_error;
  int32_t terminal_error;
  int32_t cleanup_error;
  uint8_t registers[TOS_SUBGHZ_DIAG_REG_COUNT];
  uint8_t patable[TOS_SUBGHZ_DIAG_PA_COUNT];
  uint8_t rf_switch_v1;
  uint8_t rf_switch_v2;
  uint8_t requested_rf_path;
  uint8_t restored_rf_switch_v1;
  uint8_t restored_rf_switch_v2;
  uint8_t path_restored;
} tos_subghz_diag_status_t;

#define TOS_SUBGHZ_DIAG_EOF            0U
#define TOS_SUBGHZ_DIAG_PARTIAL        1U
#define TOS_SUBGHZ_DIAG_CAPTURE        0U
#define TOS_SUBGHZ_DIAG_STATUS         1U
#define TOS_SUBGHZ_DIAG_LAST           1U
#define TOS_SUBGHZ_DIAG_FULL           2U
#define TOS_SUBGHZ_DIAG_DECODE_SKIPPED 4U
#define TOS_SUBGHZ_DIAG_IDLE           0U

typedef struct tos_subghz_api {
  esp_err_t (*rx_start)(uint32_t freq_hz,
                        uint8_t preset,
                        uint32_t *out_session); ///< minor 21+: persistent async RX; radio-rx
  int (*rx_poll)(tos_subghz_signal_t *out);     ///< 1 = new snapshot, 0 = none, <0 = -esp_err_t
  int (*get_raw)(int32_t *out,
                 int max); ///< minor 18+: last successful capture; max 1..1024, count or <0
  esp_err_t (*tx_raw)(const int32_t *timings, int count, uint32_t freq_hz); ///< radio-tx
  esp_err_t (*replay)(
      const char *path); ///< minor 19+: radio-tx + fs-read; saved capture under /sdcard
  esp_err_t (*set_frequency)(uint32_t freq_hz); ///< minor 21+: retune owned RX at next window
  // Minor 21+: periodic complete sweeps. Poll requires space for all 80 bins and
  // returns 80, zero if no new frame, or a negative error; no partial copies.
  esp_err_t (*spectrum_start)(uint32_t center_hz,
                              uint32_t span_hz,
                              uint32_t *out_session); ///< radio-rx
  int (*spectrum_poll)(uint32_t *out_start_hz, uint32_t *out_step_hz, float *dbm, int max);
  esp_err_t (*session_stop)(uint32_t session); ///< owner-only; retries retain failed cleanup
  // Minor 13+: capture once; 1..1000 ms, explicit frequency/preset. No persistent session.
  esp_err_t (*receive)(tos_subghz_signal_t *out,
                       uint32_t freq_hz,
                       uint8_t preset,
                       uint32_t timeout_ms);
  // Minor 15+: one full 80-bin sweep; span 80 Hz..20 MHz within one supported band.
  esp_err_t (*spectrum_capture)(tos_subghz_spectrum_t *out, uint32_t center_hz, uint32_t span_hz);
  // Minor 27+: owner-only PSRAM FIFO; bounded read uses the RF lock without waiting.
  esp_err_t (*diag_start)(const tos_subghz_diag_config_t *config, uint32_t *session);
  // Returns 1 record, 0 empty, or negative error; -ESP_ERR_TIMEOUT is a nonblocking lock miss.
  int (*diag_read)(uint32_t session, tos_subghz_diag_record_t *record, int32_t *raw, int max);
  esp_err_t (*diag_status)(uint32_t session, tos_subghz_diag_status_t *status);
  esp_err_t (*diag_close)(uint32_t session); // stop/quiesce before freeing retained records

} tos_subghz_api_t;

/** Infrared remote protocols (index matches the firmware decoder table). */
typedef enum {
  TOS_IR_NEC = 0,
  TOS_IR_SAMSUNG,
  TOS_IR_RC6,
  TOS_IR_RC5,
  TOS_IR_SONY,
  TOS_IR_LG,
  TOS_IR_JVC,
  TOS_IR_DENON,
  TOS_IR_PANASONIC,
  TOS_IR_RCA,
  TOS_IR_PIONEER,
  TOS_IR_NEC42,
} tos_ir_proto_t;

/** Air-conditioner remote vendors (index matches the firmware AC table). */
typedef enum {
  TOS_IR_AC_COOLIX = 0,
  TOS_IR_AC_GREE,
  TOS_IR_AC_LG,
  TOS_IR_AC_MIDEA,
  TOS_IR_AC_TOSHIBA,
  TOS_IR_AC_HAIER,
} tos_ir_ac_proto_t;

typedef enum {
  TOS_IR_AC_MODE_AUTO = 0,
  TOS_IR_AC_MODE_COOL,
  TOS_IR_AC_MODE_HEAT,
  TOS_IR_AC_MODE_DRY,
  TOS_IR_AC_MODE_FAN,
} tos_ir_ac_mode_t;

typedef enum {
  TOS_IR_AC_FAN_AUTO = 0,
  TOS_IR_AC_FAN_LOW,
  TOS_IR_AC_FAN_MED,
  TOS_IR_AC_FAN_HIGH,
} tos_ir_ac_fan_t;

/** One IR remote code. */
typedef struct {
  uint8_t protocol; ///< tos_ir_proto_t
  uint32_t address;
  uint32_t command;
  bool repeat;
} tos_ir_code_t;

/** Air-conditioner state to encode into a full AC frame. */
typedef struct {
  uint8_t protocol; ///< tos_ir_ac_proto_t
  bool power;
  uint8_t mode;   ///< tos_ir_ac_mode_t
  uint8_t temp_c; ///< target temperature, Celsius
  uint8_t fan;    ///< tos_ir_ac_fan_t
} tos_ir_ac_t;

/**
 * Infrared (RMT). Receive a decoded remote code (blocks up to timeout), send a
 * code or a raw pulse train, replay a saved .ir capture, or emit a full
 * air-conditioner frame. Raw pulses are microseconds, signed: +mark / -space.
 */
typedef struct tos_ir_api {
  esp_err_t (*receive)(tos_ir_code_t *out, uint32_t timeout_ms); ///< radio-rx; blocks
  esp_err_t (*send)(const tos_ir_code_t *code);                  ///< radio-tx
  // Minor 16+: raw/file/AC adapters. Count errors are -esp_err_t; discard output on error.
  int (*get_last_raw)(int32_t *out, int max); ///< global last capture; max 1..1024; count, or <0
  esp_err_t (*send_raw)(const int32_t *pulses, int count, uint32_t carrier_hz); ///< radio-tx
  esp_err_t (*send_file)(
      const char *path); ///< radio-tx + fs-read; exactly one signal under /sdcard
  esp_err_t (*send_ac)(const tos_ir_ac_t *ac); ///< radio-tx
} tos_ir_api_t;

/** NFC tag technology. */
typedef enum {
  TOS_NFC_UNKNOWN = 0,
  TOS_NFC_ISO14443A,
  TOS_NFC_ISO14443B,
  TOS_NFC_ISO15693,
  TOS_NFC_FELICA,
} tos_nfc_proto_t;

/** One NFC tag from a poll. */
typedef struct {
  uint8_t uid[10];
  uint8_t uid_len;
  uint8_t atqa[2];
  uint8_t sak;
  uint8_t protocol; ///< tos_nfc_proto_t
} tos_nfc_tag_t;

/**
 * NFC (ST25R3916, 13.56 MHz). poll scans A/B/F/V once, until timeout_ms
 * (1..2000) is reached between native probes. A probe already running may finish
 * after the deadline. Minor 17+: read/write are bounded Classic 1K Key A
 * operations on a four-byte UID; writes preserve manufacturer/trailer blocks.
 * Minor 22+: task-owned four-byte UID Classic 1K emulation with a zero-filled
 * volatile image, unknown keys and no persistence. This is not a saved-card clone.
 * Failed shutdown retains the firmware reservation until cleanup completes.
 */
typedef struct tos_nfc_api {
  esp_err_t (*poll)(tos_nfc_tag_t *out, uint32_t timeout_ms);                    ///< radio-rx
  esp_err_t (*read_block)(uint8_t block, const uint8_t key[6], uint8_t out[16]); ///< radio-rx
  esp_err_t (*write_block)(uint8_t block,
                           const uint8_t key[6],
                           const uint8_t data[16]); ///< radio-tx
  esp_err_t (*emulate_start)(const uint8_t *uid,
                             uint8_t uid_len,
                             uint32_t *out_session); ///< radio-tx
  esp_err_t (*session_stop)(uint32_t session);
} tos_nfc_api_t;

/** One 125 kHz LF tag read, decoded if the format is known. */
typedef struct {
  char id[11];       ///< raw hex id string
  char protocol[24]; ///< decoded format name, "" if raw only
  uint32_t card_number;
  uint16_t facility_code;
  uint8_t bit_count;
  uint64_t raw_value;
} tos_rfid_tag_t;

/**
 * Native LF EM4100/EM4102 capture, timeout 40..500 ms. id/raw_value carry
 * the 40 payload bits; card_number is their low 32 bits. facility_code is zero
 * because no site-specific facility interpretation is inferred. No write/clone.
 */
typedef struct tos_rfid_api {
  esp_err_t (*read)(tos_rfid_tag_t *out, uint32_t timeout_ms); ///< radio-rx; blocks
} tos_rfid_api_t;

/** Raw LoRa PHY parameters. */
typedef struct {
  uint32_t freq_hz;
  uint8_t sf; ///< spreading factor 5..12
  uint8_t bw; ///< bandwidth index (SX1262 raw value)
  uint8_t cr; ///< coding rate 5..8
  int8_t tx_power_dbm;
} tos_lora_cfg_t;

/** One received raw LoRa packet. */
typedef struct {
  uint8_t data[256];
  uint8_t len;
  int16_t rssi_dbm;
  int8_t snr_db;
} tos_lora_packet_t;

/** Mesh stack selection for mesh_start(). */
typedef enum {
  TOS_LORA_MESH_MESHTASTIC = 0,
  TOS_LORA_MESH_MESHCORE,
} tos_lora_mesh_t;

/** One mesh chat message. */
typedef struct {
  bool outgoing;
  char who[24];
  char text[160];
} tos_lora_msg_t;

/** One mesh node from the node database. */
typedef struct {
  char name[32];
  int16_t rssi_dbm;
  float snr_db;
} tos_lora_node_t;

/**
 * LoRa (SX1262). Minor 23+: task-owned raw PHY and mesh lifecycle, mutually
 * exclusive with native mesh, diagnostics and the receive lab. configure reserves
 * the raw radio for the caller; session_stop(0) releases its current raw session.
 * SF6 is rejected because this API has no fixed implicit-header payload length.
 * CRC/private sync/explicit headers and a 12-symbol preamble are fixed.
 * RX/TX/mesh buffers and callbacks remain firmware-owned across app unload.
 * Cleanup failures retain ownership and are retried by firmware. A mesh start
 * refuses adoption of an existing native stack; stop drains the complete stack.
 * RNode remains NULL on this P4 profile (GPIO43/44 conflict with SDMMC).
 * Minor 14+: queued mesh text; minor 20+: copied node observations.
 */
typedef struct tos_lora_api {
  // Raw PHY.
  esp_err_t (*configure)(const tos_lora_cfg_t *cfg);
  esp_err_t (*send)(const uint8_t *data, uint8_t len); ///< radio-tx; blocks until TX done
  esp_err_t (*rx_start)(uint32_t *out_session);        ///< radio-rx; continuous receive
  int (*rx_poll)(tos_lora_packet_t *out);              ///< 1 = packet dequeued, 0 = none
  // Mesh chat (Meshtastic / MeshCore).
  esp_err_t (*mesh_start)(uint8_t proto, uint32_t *out_session); ///< tos_lora_mesh_t; radio-tx
  esp_err_t (*mesh_send_text)(
      const char *text); ///< minor 14+; radio-tx; queue 1..159 bytes; ESP_OK = accepted
  int (*mesh_poll)(tos_lora_msg_t *out); ///< 1 = new message, 0 = none, <0 = -esp_err_t
  int (*mesh_node_count)(void);          ///< minor 20+: count or -esp_err_t; radio-rx
  esp_err_t (*mesh_node_get)(int index, tos_lora_node_t *out); ///< minor 20+: copied node; radio-rx
  // RNode KISS TNC bridge.
  esp_err_t (*rnode_start)(uint32_t *out_session); ///< radio-tx
  esp_err_t (*session_stop)(uint32_t session);     ///< 0 selects caller's current raw session
} tos_lora_api_t;

/**
 * The host API table. Built once and shared const by every app. Grouped by the
 * capability that gates each call; the lifecycle group is always available.
 */
#define TOS_HEADER_TRANSFER_MAX 64U
/* Physical header numbers from docs/pins, not GPIO numbers. Only pins 7/9
 * may be CS/control; shared SPI uses header 14/16/17. Debug USB is unavailable. */
typedef struct {
  uint32_t clock_hz; ///< 100 kHz to 4 MHz
  uint8_t cs_pin;
  uint8_t control_pin; ///< Output initially low; lowered again on close/exit.
  uint8_t mode;        ///< SPI mode 0..3
} tos_header_spi_config_t;
typedef struct {
  esp_err_t (*spi_open)(const tos_header_spi_config_t *config, uint32_t *out_session);
  esp_err_t (*spi_transfer)(uint32_t session, const uint8_t *tx, uint8_t *out_rx, size_t length);
  esp_err_t (*gpio_write)(uint32_t session, uint8_t pin, bool level);
  esp_err_t (*close)(uint32_t session);
} tos_header_api_t;

#define TOS_SDR_BINS 256U
// Modes: 0 spectrum, 1 WFM mono, 2 NFM, 3 AM. Audio uses 240 kS/s.
typedef struct {
  uint32_t frequency_hz, sample_rate;
  int16_t gain_tenth_db, ppm, squelch_dbfs;
  uint8_t mode, volume;
  bool automatic_gain, test_pattern;
} tos_sdr_config_t;
typedef struct {
  char tuner[16];
  uint32_t minimum_hz, maximum_hz, actual_rate;
  int16_t gains[32];
  uint8_t gain_count;
} tos_sdr_identity_t;
typedef struct {
  uint32_t state, sequence, error, actual_rate, applied_frequency, bytes_per_second, blocks;
  uint64_t received_bytes;
  uint32_t pattern_errors, clipped_per_mille;
  tos_sdr_identity_t identity;
  int16_t bins[TOS_SDR_BINS]; // dBFS * 10, FFT-shifted, DC removed; not calibrated dBm.
  char detail[64];
} tos_sdr_snapshot_t;
typedef struct {
  esp_err_t (*start)(const tos_sdr_config_t *config);
  esp_err_t (*configure)(const tos_sdr_config_t *config);
  esp_err_t (*get)(tos_sdr_snapshot_t *out);
  esp_err_t (*stop)(void);
} tos_sdr_api_t;

/* ABI 1.26: USB GPS wardriving. Firmware owns USB callbacks, scan buffers and
 * JSONL files. start requires RADIO_RX, USB_HOST and FS_WRITE. stop requests
 * asynchronous save/cleanup; poll running until false before leaving. */
#define TOS_WARDRIVE_ROWS 4U
typedef struct {
  char ssid[33];
  int8_t rssi;
  uint8_t channel, auth;
  bool located;
} tos_wardrive_row_t;
typedef struct {
  bool running, stopping, paused, scanning, gps_online, has_fix, storage_ok;
  uint8_t band, satellites, visible;
  uint32_t elapsed_s, cycles, observations, unique, saved, located, buffered, dropped;
  uint32_t gps_bytes, checksum_errors, scan_errors, storage_errors, usb_dropped, usb_state;
  int32_t radio_error, storage_error, gps_error;
  int32_t latitude_e7, longitude_e7;
  uint16_t hdop_tenth;
  char detail[64], path[96];
  tos_wardrive_row_t rows[TOS_WARDRIVE_ROWS];
} tos_wardrive_snapshot_t;
typedef struct {
  esp_err_t (*start)(uint8_t band); /* 0 dual band, 1 2.4 GHz, 2 5 GHz; USB GPS */
  esp_err_t (*get)(tos_wardrive_snapshot_t *out);
  esp_err_t (*pause)(bool paused);
  esp_err_t (*stop)(void);
} tos_wardrive_api_t;

#define TOS_THERMAL_PIXELS       768U
#define TOS_THERMAL_WIDTH        32U
#define TOS_THERMAL_HEIGHT       24U
#define TOS_THERMAL_DETAIL_BYTES 64U

typedef enum {
  TOS_THERMAL_STATE_IDLE = 0,
  TOS_THERMAL_STATE_UNPLUG,
  TOS_THERMAL_STATE_WAIT,
  TOS_THERMAL_STATE_SETUP,
  TOS_THERMAL_STATE_LIVE,
  TOS_THERMAL_STATE_STOPPING,
  TOS_THERMAL_STATE_ERROR,
  TOS_THERMAL_STATE_COUNT
} tos_thermal_state_t;

typedef struct {
  uint32_t state;
  int32_t error;
  uint32_t sequence, frame_age_ms, frames, bytes, dropped, bad_frames;
  uint32_t fps_milli;
  uint16_t usb_vid, usb_pid, width, height;
  uint16_t min_index, max_index;
  uint8_t connected, has_frame, running, reserved;
  int32_t ambient_centi_c, min_centi_c, max_centi_c, center_centi_c;
  int32_t pixels_centi_c[TOS_THERMAL_PIXELS];
  char detail[TOS_THERMAL_DETAIL_BYTES];
} tos_thermal_snapshot_t;

typedef struct {
  esp_err_t (*start)(void);
  esp_err_t (*get)(tos_thermal_snapshot_t *out);
  esp_err_t (*stop)(void);
  esp_err_t (*save)(const tos_thermal_snapshot_t *frame, char *out_path, size_t capacity);
} tos_thermal_api_t;

#define TOS_UHF_MAX_TAGS     64U
#define TOS_UHF_TAG_BYTES    129U
#define TOS_UHF_DETAIL_BYTES 64U
#define TOS_UHF_VENDOR_BYTES 64U

typedef enum {
  TOS_UHF_STATE_IDLE = 0,
  TOS_UHF_STATE_UNPLUG,
  TOS_UHF_STATE_WAIT,
  TOS_UHF_STATE_SETUP,
  TOS_UHF_STATE_LIVE,
  TOS_UHF_STATE_STOPPING,
  TOS_UHF_STATE_ERROR,
  TOS_UHF_STATE_COUNT
} tos_uhf_state_t;

typedef struct {
  uint32_t reads, first_seen_ms, last_seen_ms;
  char text[TOS_UHF_TAG_BYTES];
  uint8_t reserved[3];
} tos_uhf_tag_t;

typedef struct {
  uint32_t state;
  int32_t error;
  uint32_t sequence, total_reads, stored_tags, dropped_tags, malformed_reports;
  uint32_t report_count, elapsed_ms, last_read_age_ms;
  uint16_t usb_vid, usb_pid;
  uint8_t connected, running, paused, vendor_ready;
  uint32_t vendor_report_count;
  uint8_t last_vendor_len, reserved[3];
  uint8_t last_vendor[TOS_UHF_VENDOR_BYTES];
  char detail[TOS_UHF_DETAIL_BYTES];
  tos_uhf_tag_t tags[TOS_UHF_MAX_TAGS];
} tos_uhf_snapshot_t;

typedef struct {
  esp_err_t (*start)(void);
  esp_err_t (*get)(tos_uhf_snapshot_t *out);
  esp_err_t (*pause)(bool paused);
  esp_err_t (*clear)(void);
  esp_err_t (*stop)(void);
  esp_err_t (*save)(const tos_uhf_snapshot_t *snapshot, char *out_path, size_t capacity);
} tos_uhf_api_t;

typedef struct tos_api {
  uint32_t abi_major;
  uint32_t abi_minor;

  // Lifecycle / OS. Always available (no capability required).
  void (*log)(tos_log_level_t level, const char *tag, const char *fmt, ...);
  void *(*mem_alloc)(size_t size);
  void (*mem_free)(void *ptr);
  void (*delay_ms)(uint32_t ms);
  void (*yield)(void);      // cooperative yield that also feeds the task watchdog
  int (*should_stop)(void); // nonzero once the manager asked this app to exit
  // nonzero once a radio this app held was preempted by the UI/companion; the
  // app's C5 session is already stopped, so stop using it. Cleared on the next
  // successful radio acquire. Sibling of should_stop.
  int (*resource_lost)(void);

  // Command surfaces. host_link_* need TOS_CAP_HOSTLINK; console_* need TOS_CAP_CONSOLE.
  esp_err_t (*host_link_register)(const host_link_handler_t *h);
  esp_err_t (*host_link_unregister)(uint8_t category, uint8_t op_min);
  esp_err_t (*console_register)(const char *command,
                                const char *help,
                                int (*func)(int argc, char **argv));
  esp_err_t (*console_unregister)(const char *command);

  // Device surfaces (grow additively, minor-bumped). led_set needs TOS_CAP_UI.
  esp_err_t (*led_set)(uint8_t r, uint8_t g, uint8_t b);

  // Subsystem namespaces (each its own sub-struct; per-call capability gating).
  const tos_wifi_api_t *wifi;
  const tos_ble_api_t *ble;
  const tos_ui_api_t *ui;     ///< on-device screen (minor 5+); needs TOS_CAP_UI
  const tos_fs_api_t *fs;     ///< read-only SD access (minor 8+); needs TOS_CAP_FS_READ
  const tos_nfc_api_t *nfc;   ///< native discovery (minor 10+); needs TOS_CAP_RADIO_RX
  const tos_rfid_api_t *rfid; ///< native LF capture (minor 10+); needs TOS_CAP_RADIO_RX
  const tos_ir_api_t *ir;     ///< decoded infrared (minor 11+); receive/send capabilities
  const tos_subghz_api_t
      *subghz; ///< native observations and owned sessions (minor 21+); per-call RX/TX caps
  const tos_lora_api_t *lora;         ///< chat/text; copied nodes (minor 20+); per-call RX/TX caps
  const tos_header_api_t *header;     ///< external header, minor 24+, TOS_CAP_HEADER
  const tos_sdr_api_t *sdr;           ///< minor 25, USB_HOST + RADIO_RX, task-owned lifetime
  const tos_wardrive_api_t *wardrive; ///< minor 26, task-owned USB GPS survey
  const tos_thermal_api_t *thermal;   ///< minor 28, USB_HOST, task-owned camera
  const tos_uhf_api_t *uhf;           ///< minor 29, USB_HOST + RADIO_RX, external UHF inventory
} tos_api_t;

/** @brief The shared, const host API table handed to every app at entry. */
const tos_api_t *tos_api_get(void);

#ifdef __cplusplus
}
#endif

#endif // TOS_API_H
