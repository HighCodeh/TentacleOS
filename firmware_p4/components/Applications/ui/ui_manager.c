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

#include "ui_manager.h"

#include "core/lv_group.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "lvgl.h"
#include "sys_prio.h"

#include "assets_manager.h"
#include "buttons_gpio.h"
#include "dropdown_ui.h"
#include "keyboard_ui.h"
#include "lvgl_glue.h"
#include "lv_port_indev.h"
#include "msgbox_ui.h"
#include "resource_mgr.h"
#include "notify_ui.h"
#include "power_policy.h"
#include "screen_tips.h"
#include "tutorial_ui.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "tos_config.h"
#include "ui_theme.h"
#include "ui_metrics.h"
#include "ui_liveness.h"
#include "vfs_sdcard.h"

#include "boot_ui.h"
#include "safe_mode_ui.h"
#include "boot_map_ui.h"
#include "crash_report_ui.h"
#include "home_ui.h"
#include "wallpaper_settings_ui.h"
#include "rf_audio_ui.h"
#include "lora_notify_ui.h"
#include "menu_ui.h"
#include "wifi_ui.h"
#include "wardrive_ui.h"
#include "quartermaster_ui.h"
#include "ui_wifi_esp_scan.h"
#include "wifi_channel_ui.h"
#include "wifi_client_ui.h"
#include "wifi_scan_ui.h"
#include "wifi_live_scan_ui.h"
#include "wifi_names_ui.h"
#include "connect_wifi_ui.h"
#include "ui_ble_menu.h"
#include "ble_scan_ui.h"
#include "gatt_explorer_ui.h"
#include "ble_mouse_ui.h"
#include "connect_bt_ui.h"
#include "nfc_menu_ui.h"
#include "nfc_emulate_ui.h"
#include "nfc_read_ui.h"
#include "nfc_manager.h"
#include "subghz_receiver.h"
#include "nfc_saved_ui.h"
#include "nfc_write_ui.h"
#include "nfc_config_ui.h"
#include "card_emu_ui.h"
#include "power_ui.h"
#include "settings_ui.h"
#include "connection_settings_ui.h"
#include "connection_radio_ui.h"
#include "ir_menu_ui.h"
#include "ir_send_ui.h"
#include "ir_receive_ui.h"
#include "ir_controller_ui.h"
#include "ir_remote_type_ui.h"
#include "ir_saved_ui.h"
#include "ir_burst_ui.h"
#include "haptic_ui.h"
#include "speaker_ui.h"
#include "micrec_ui.h"
#include "mp3_player_ui.h"
#include "mp4_player_ui.h"
#include "wav_player_ui.h"
#include "image_viewer_ui.h"
#include "usb_storage_ui.h"
#include "wav_library_ui.h"
#include "spectrum_ui.h"
#include "lora_chat_ui.h"
#include "apps_ui.h"
#include "games_menu_ui.h"
#include "snake_ui.h"
#include "breakout_ui.h"
#include "gb_ui.h"
#include "doom_real_ui.h"
#include "muse_ui.h"
#include "grok_idle_ui.h"
#include "octobit_status_ui.h"
#include "dev_menu_ui.h"
#include "scripts_ui.h"
#include "subghz_menu_ui.h"
#include "subghz_receive_ui.h"
#include "subghz_frequency_ui.h"
#include "subghz_waterfall_ui.h"
#include "subghz_brute_ui.h"
#include "rfid_menu_ui.h"
#include "ble_beacon_ui.h"
#include "ble_detect_ui.h"
#include "ble_sniffer_ui.h"
#include "ble_tracker_ui.h"
#include "ble_skimmer_ui.h"
#include "ble_exposure_ui.h"
#include "ble_keyboard_ui.h"
#include "ble_flood_ui.h"
#include "ble_radio_ui.h"
#include "ble_track_device_ui.h"
#include "ble_spam_names_ui.h"
#include "wifi_port_scan_ui.h"
#include "wifi_probe_mon_ui.h"
#include "wifi_target_clients_ui.h"
#include "wifi_deauth_detector_ui.h"
#include "wifi_signal_locator_ui.h"
#include "nfc_scan_ui.h"
#include "subghz_send_ui.h"
#include "system_update_ui.h"
#include "c5_console_ui.h"
#include "c5_status_ui.h"
#include "c5_update_ui.h"
#include "led_ctrl_ui.h"
#include "lora_traceroute_ui.h"
#include "lora_rnode_ui.h"
#include "lora_mqtt_ui.h"
#include "dev_console_ui.h"
#include "dev_diag_ui.h"
#include "pc_monitor_ui.h"
#include "nfc_bankcard_ui.h"
#include "nfc_desfire_ui.h"
#include "nfc_iso15693_ui.h"
#include "nfc_ultralight_ui.h"
#include "nfc_ndef_ui.h"
#include "nfc_felica_ui.h"
#include "nfc_p2p_ui.h"
#include "nfc_keydict_ui.h"
#include "nfc_apdu_ui.h"
#include "nfc_protocol_lab_ui.h"
#include "subghz_config_ui.h"
#include "ir_raw_ui.h"
#include "lora_channels_ui.h"
#include "lora_position_ui.h"
#include "lora_telemetry_ui.h"
#include "lora_securedm_ui.h"
#include "wifi_handshake_ui.h"
#include "wifi_hotspot_ui.h"
#include "wifi_ethernet_ui.h"
#include "imu_monitor_ui.h"
#include "sd_health_ui.h"
#include "usb_mouse_ui.h"
#include "badusb_menu_ui.h"
#include "hid_menu_ui.h"
#include "authentication_ui.h"
#include "authentication_presence_ui.h"
#include "gpio_ui.h"
#include "files_ui.h"
#include "wifi_attack_ui.h"
#include "wifi_packets_ui.h"
#include "wifi_evil_twin_ui.h"
#include "ble_companion_ui.h"
#include "companion_session.h"
#include "ble_spam_ui.h"
#include "display_settings_ui.h"
#include "interface_settings_ui.h"
#include "sound_settings_ui.h"
#include "battery_settings_ui.h"
#include "deep_sleep_ui.h"
#include "about_settings_ui.h"
#include "storage_settings_ui.h"
#include "theme_selector_ui.h"
#include "time_settings_ui.h"

static const char *TAG = "UI_MANAGER";

#define UI_BOOT_TASK_STACK_SIZE (4096 * 4)
#define INPUT_LOCK_MS           UI_OPEN_GUARD_MS
#define BOOT_SPLASH_DURATION_MS 5000
#define RENDER_BEAT_MS          250
#define UI_INPUT_PUMP_MS        20
#define UI_LOCK_TIMEOUT_MS      1000

static uint32_t input_lock_until = 0;
static volatile uint32_t s_render_beat = 0;

static void ui_boot_task(void *pvParameter);
static void clear_current_screen(void);
static void screen_slot_clear_cb(lv_event_t *e);

screen_id_t current_screen_id = SCREEN_NONE;

uint32_t ui_render_beat(void) {
  return s_render_beat;
}

static void render_beat_cb(lv_timer_t *t) {
  (void)t;
  s_render_beat++;
  authentication_presence_ui_poll();
}

void ui_render_beat_kick(void) {
  s_render_beat++;
}

static ui_input_handler_t s_screen_handler = NULL;
static void *s_screen_handler_ctx = NULL;
static uint32_t s_consumed_buttons;
static bool s_back_pending;
static uint32_t s_back_pressed_at;

void ui_input_consume_gesture(void) {
  input_event_t discarded;
  while (input_get_event(&discarded, 0)) {}
  s_back_pending = false;
  s_consumed_buttons = 0;
  for (input_button_t button = 0; button < INPUT_BTN_COUNT; button++) {
    if (input_is_down(button))
      s_consumed_buttons |= UINT32_C(1) << button;
  }
  if (indev_keypad != NULL)
    lv_indev_wait_release(indev_keypad);
}

void ui_input_set_screen_handler(ui_input_handler_t handler, void *ctx) {
  ui_input_consume_gesture();
  s_screen_handler = handler;
  s_screen_handler_ctx = ctx;
}

bool ui_sd_ready(void) {
  if (vfs_sdcard_is_mounted())
    return true;
  notify(NOTIFY_WARNING, "Insert SD card");
  return false;
}

static bool input_dispatch_blocked(void) {
  return ui_input_is_locked() || msgbox_is_open() || dropdown_ui_is_open() || keyboard_is_open() ||
         power_policy_is_asleep();
}

static input_button_t input_remap_for_rotation(input_button_t b) {
  if (!lvgl_glue_is_landscape())
    return b;
  switch (b) {
    case INPUT_BTN_UP:
      return INPUT_BTN_LEFT;
    case INPUT_BTN_LEFT:
      return INPUT_BTN_DOWN;
    case INPUT_BTN_DOWN:
      return INPUT_BTN_RIGHT;
    case INPUT_BTN_RIGHT:
      return INPUT_BTN_UP;
    default:
      return b;
  }
}

bool ui_nav_pressed(input_button_t logical) {
  if (!lvgl_glue_is_landscape())
    return input_is_down(logical);
  input_button_t phys = logical;
  switch (logical) {
    case INPUT_BTN_UP:
      phys = INPUT_BTN_RIGHT;
      break;
    case INPUT_BTN_DOWN:
      phys = INPUT_BTN_LEFT;
      break;
    case INPUT_BTN_LEFT:
      phys = INPUT_BTN_UP;
      break;
    case INPUT_BTN_RIGHT:
      phys = INPUT_BTN_DOWN;
      break;
    default:
      break;
  }
  return input_is_down(phys);
}

static bool keypad_dispatch_blocked(void) {
  return ui_input_is_locked() || msgbox_is_open() || dropdown_ui_is_open() ||
         screen_tips_active() || s_consumed_buttons != 0 ||
         (s_screen_handler != NULL && !keyboard_is_open() && !tutorial_is_active());
}

static void ui_input_pump(lv_timer_t *t) {
  (void)t;
  input_event_t ev;
  while (input_get_event(&ev, 0)) {
    if (ev.action == INPUT_ACTION_RELEASE && screen_tips_active())
      screen_tips_handle_input(&ev);
    const uint32_t mask = UINT32_C(1) << ev.button;
    if ((s_consumed_buttons & mask) != 0) {
      if (ev.action == INPUT_ACTION_RELEASE)
        s_consumed_buttons &= ~mask;
      continue;
    }
    if (ui_input_is_locked() || msgbox_is_open() || dropdown_ui_is_open()) {
      s_back_pending = false;
      if (ev.action != INPUT_ACTION_RELEASE)
        s_consumed_buttons |= mask;
      continue;
    }
    if (ev.button == INPUT_BTN_BACK) {
      if (ev.action == INPUT_ACTION_PRESS) {
        s_back_pending = true;
        s_back_pressed_at = ev.timestamp_ms;
        continue;
      }
      if (ev.action != INPUT_ACTION_RELEASE)
        continue;
      const bool is_short = s_back_pending && (uint32_t)(ev.timestamp_ms - s_back_pressed_at) <
                                                  POWER_POLICY_BACK_HOLD_MS;
      s_back_pending = false;
      if (!is_short)
        continue;
      ev.action = INPUT_ACTION_PRESS;
      if (keyboard_is_open()) {
        keyboard_close();
        break;
      }
    }
    ev.button = input_remap_for_rotation(ev.button);
    if (screen_tips_active()) {
      screen_tips_handle_input(&ev);
      if (!screen_tips_active())
        ui_input_consume_gesture();
      continue;
    }
    if (input_dispatch_blocked())
      continue;
    if (s_screen_handler == NULL || tutorial_is_active()) {
      if (ev.button == INPUT_BTN_BACK && ev.action == INPUT_ACTION_PRESS && main_group != NULL)
        lv_group_send_data(main_group, LV_KEY_ESC);
      continue;
    }
    ui_input_handler_t handler = s_screen_handler;
    handler(&ev, s_screen_handler_ctx);
    if (s_screen_handler != handler)
      break;
  }
}

void ui_init(void) {
  ESP_LOGI(TAG, "Initializing UI Manager...");

  assets_manager_init();

  ui_theme_init();

  ui_feedback_init();

  if (ui_acquire()) {
    lv_port_indev_set_guard(keypad_dispatch_blocked);
    power_policy_init();
    esp_err_t notify_error = lora_notify_ui_init();
    if (notify_error != ESP_OK)
      ESP_LOGE(TAG, "LoRa notification init failed: %s", esp_err_to_name(notify_error));
    dropdown_ui_global_init();
    lv_timer_create(render_beat_cb, RENDER_BEAT_MS, NULL);
    lv_timer_create(ui_input_pump, UI_INPUT_PUMP_MS, NULL);
    ui_release();
  }

  xTaskCreatePinnedToCore(ui_boot_task,
                          "ui_boot",
                          UI_BOOT_TASK_STACK_SIZE,
                          NULL,
                          SYS_PRIO_SERVICE_LO,
                          NULL,
                          SYS_CORE_UI);

  ESP_LOGI(TAG, "UI Manager initialized successfully.");
}

void ui_init_safe_mode(void) {
  ESP_LOGW(TAG, "Initializing UI in safe mode");

  assets_manager_init();
  ui_theme_init();
  ui_feedback_init();

  if (ui_acquire()) {
    lv_port_indev_set_guard(keypad_dispatch_blocked);
    lv_timer_create(render_beat_cb, RENDER_BEAT_MS, NULL);
    lv_timer_create(ui_input_pump, UI_INPUT_PUMP_MS, NULL);
    ui_safe_mode_open();
    ui_release();
  }

  ESP_LOGW(TAG, "Safe mode UI ready");
}

static void ui_boot_task(void *pvParameter) {
  (void)pvParameter;

  if (ui_acquire()) {
    ui_boot_show();
    ui_release();
  }

  vTaskDelay(pdMS_TO_TICKS(BOOT_SPLASH_DURATION_MS));

  if (ui_acquire()) {
    lv_obj_t *outgoing = lv_screen_active();
    ui_home_open();
    current_screen_id = SCREEN_HOME;
    if (outgoing != NULL && outgoing != lv_screen_active())
      lv_obj_del_async(outgoing);
    if (tutorial_should_run())
      tutorial_start();
    else
      screen_tips_hook(SCREEN_HOME);
    ui_release();
  }

  vTaskDelete(NULL);
}

static void clear_current_screen(void) {
  wifi_live_scan_ui_close();
  keyboard_close();
  ui_input_set_screen_handler(NULL, NULL);
  if (main_group != NULL) {
    lv_group_set_editing(main_group, false);
    lv_group_remove_all_objs(main_group);
  }
}

bool ui_input_is_locked(void) {
  return (int32_t)(lv_tick_get() - input_lock_until) < 0 || power_policy_is_asleep() ||
         msgbox_is_open() || s_consumed_buttons != 0;
}

void ui_input_lock(uint32_t ms) {
  ui_input_consume_gesture();
  uint32_t until = lv_tick_get() + ms;
  if ((int32_t)(until - input_lock_until) > 0)
    input_lock_until = until;
}

typedef void (*ui_open_fn_t)(void);
typedef void (*ui_close_fn_t)(void);

static ui_close_fn_t screen_close_fn(screen_id_t s) {
  if (s == SCREEN_QUARTERMASTER)
    return quartermaster_ui_stop;
  switch (s) {
    case SCREEN_AUTHENTICATION:
      return authentication_ui_close;
    case SCREEN_TIME:
      return ui_time_close;
    case SCREEN_C5_UPDATE:
      return ui_c5_update_close;
    case SCREEN_C5_STATUS:
      return ui_c5_status_close;
    case SCREEN_NFC_CONFIG:
      return ui_nfc_config_close;
    case SCREEN_APPS:
      return ui_apps_close;
    case SCREEN_SYSTEM_UPDATE:
      return ui_system_update_close;
    case SCREEN_LORA_MQTT:
      return ui_lora_mqtt_close;
    case SCREEN_LORA_RNODE:
      return ui_lora_rnode_close;
    case SCREEN_LORA_TELEMETRY:
      return ui_lora_telemetry_close;
    case SCREEN_LORA_TRACEROUTE:
      return ui_lora_traceroute_close;
    case SCREEN_LORA_SECURE_DM:
      return ui_lora_securedm_close;
    case SCREEN_BLE_SCAN:
      return ui_ble_scan_close;
    case SCREEN_IR_RECEIVE:
      return ui_ir_receive_close;
    case SCREEN_IR_SEND:
      return ui_ir_send_close;
    case SCREEN_IR_BURST:
      return ui_ir_burst_close;
    case SCREEN_GATT_EXPLORER:
      return ui_gatt_explorer_close;
    case SCREEN_IR_CONTROLLER:
      return ui_ir_controller_close;
    case SCREEN_GPIO:
      return ui_gpio_close;
    case SCREEN_OCTOBIT_STATUS:
      return ui_octobit_status_close;
    case SCREEN_SPEAKER:
      return ui_speaker_close;
    case SCREEN_MIC_REC:
      return ui_micrec_close;
    case SCREEN_SPECTRUM:
      return ui_spectrum_close;
    case SCREEN_STORAGE:
      return ui_storage_settings_close;
    case SCREEN_POWER:
      return ui_power_close;
    case SCREEN_WIFI_PACKETS_MENU:
      return ui_wifi_packets_close;
    case SCREEN_SD_HEALTH:
      return ui_sd_health_close;
    case SCREEN_DEV_CONSOLE:
      return ui_dev_console_close;
    case SCREEN_C5_CONSOLE:
      return ui_c5_console_close;
    case SCREEN_CONNECTION_SETTINGS:
      return ui_connection_settings_close;
    case SCREEN_CONNECT_WIFI:
      return ui_connect_wifi_close;
    case SCREEN_CONNECT_BLUETOOTH:
      return ui_connect_bt_close;
    case SCREEN_WIFI_PORT_SCAN:
      return ui_wifi_port_scan_close;
    case SCREEN_WIFI_SETTINGS:
    case SCREEN_BLUETOOTH_SETTINGS:
      return ui_connection_radio_close;
    case SCREEN_DEEP_SLEEP:
      return ui_deep_sleep_close;
    case SCREEN_BATTERY_SETTINGS:
      return ui_battery_settings_close;
    case SCREEN_DEV_DIAG:
      return ui_dev_diag_close;
    case SCREEN_FILES:
      return ui_files_close;
    case SCREEN_HOME:
      return ui_home_close;
    case SCREEN_WALLPAPER_SETTINGS:
      return ui_wallpaper_settings_close;
    case SCREEN_RF_AUDIO:
      return ui_rf_audio_close;
    case SCREEN_MENU:
      return ui_menu_close;
    case SCREEN_GAMES_MENU:
      return ui_games_menu_close;
    case SCREEN_GAME_GB:
      return ui_gb_close;
    case SCREEN_GAME_SNAKE:
      return ui_snake_stop;
    case SCREEN_GAME_BREAKOUT:
      return ui_breakout_stop;
    case SCREEN_WARDRIVE:
      return wardrive_ui_stop;
    case SCREEN_LORA_CHAT:
      return ui_lora_chat_close;
    case SCREEN_BLE_BEACON_SPAM:
      return ui_beacon_spam_stop;
    case SCREEN_BLE_MOUSE_PAIRING:
    case SCREEN_BLE_MOUSE:
      return ui_ble_mouse_stop;
    case SCREEN_BLE_KEYBOARD:
      return ui_ble_keyboard_stop;
    case SCREEN_BLE_SNIFFER:
      return ui_ble_sniffer_stop;
    case SCREEN_BLE_TRACKER:
      return ui_ble_tracker_stop;
    case SCREEN_BLE_SKIMMER:
      return ui_ble_skimmer_stop;
    case SCREEN_BLE_EXPOSURE:
      return ui_ble_exposure_stop;
    case SCREEN_BLE_TRACK_DEVICE:
      return ui_ble_track_device_stop;
    case SCREEN_BLE_SPAM:
      return ui_ble_spam_stop;
    case SCREEN_BLE_FLOOD:
      return ui_ble_flood_stop;
    case SCREEN_COMPANION_PAIRING:
      return ui_companion_pairing_stop;
    case SCREEN_PC_MONITOR:
      return pc_monitor_ui_stop;
    case SCREEN_WIFI_ESP_SCAN:
      return ui_wifi_esp_scan_stop;
    case SCREEN_WIFI_SIGNAL_LOCATOR:
      return ui_wifi_signal_locator_stop;
    case SCREEN_WIFI_TARGET_CLIENTS:
      return wifi_live_scan_ui_close;
    case SCREEN_WIFI_HANDSHAKE:
      return ui_wifi_handshake_stop;
    case SCREEN_WIFI_ETHERNET:
      return ui_wifi_ethernet_stop;
    case SCREEN_WIFI_HOTSPOT:
      return ui_wifi_hotspot_stop;
    case SCREEN_WIFI_EVIL_TWIN:
      return ui_wifi_evil_twin_stop;
    case SCREEN_WIFI_COMMON_PORTAL:
      return ui_wifi_evil_twin_stop;
    case SCREEN_SCRIPTS:
      return ui_scripts_stop;
    case SCREEN_SUBGHZ_WATERFALL:
      return ui_subghz_waterfall_stop;
    case SCREEN_SUBGHZ_SPECTRUM:
      return ui_subghz_frequency_stop;
    case SCREEN_SUBGHZ_READ_CONTINUOUS:
      return ui_subghz_receive_stop;
    case SCREEN_SUBGHZ_READ:
      return ui_subghz_read_stop;
    case SCREEN_SUBGHZ_SEND:
      return ui_subghz_send_stop;
    case SCREEN_SUBGHZ_MENU:
      return ui_subghz_menu_stop;
    case SCREEN_SUBGHZ_BRUTE:
      return ui_subghz_brute_stop;
    case SCREEN_NFC_READ:
      return ui_nfc_read_stop;
    case SCREEN_NFC_SAVED:
      return ui_nfc_saved_stop;
    case SCREEN_NFC_WRITE:
      return ui_nfc_write_stop;
    case SCREEN_NFC_EMULATE:
    case SCREEN_CARD_EMU:
      return ui_nfc_emulate_stop;
    case SCREEN_NFC_SCAN:
      return ui_nfc_scan_stop;
    case SCREEN_NFC_BANKCARD:
      return ui_nfc_bankcard_stop;
    case SCREEN_NFC_APDU:
      return ui_nfc_apdu_stop;
    case SCREEN_NFC_P2P:
      return ui_nfc_p2p_stop;
    case SCREEN_NFC_ARCHIVE:
    case SCREEN_NFC_DESFIRE:
    case SCREEN_NFC_ISO15693:
    case SCREEN_NFC_ULTRALIGHT:
    case SCREEN_NFC_NDEF:
    case SCREEN_NFC_FELICA:
    case SCREEN_NFC_PLUS:
    case SCREEN_NFC_ST25TB:
    case SCREEN_NFC_SLIX:
    case SCREEN_NFC_NTAG4XX:
    case SCREEN_NFC_TEXKOM_EMULATE:
    case SCREEN_NFC_V_EMULATE:
    case SCREEN_NFC_TEXKOM:
      return ui_nfc_protocol_lab_stop;
    case SCREEN_WAV_PLAYER:
      return ui_wav_player_stop;
    case SCREEN_MP4_PLAYER:
      return ui_mp4_player_stop;
    case SCREEN_MP3_PLAYER:
      return ui_mp3_player_stop;
    case SCREEN_IMAGE_VIEWER:
      return ui_image_viewer_stop;
    case SCREEN_USB_STORAGE:
      return ui_usb_storage_stop;
    case SCREEN_USB_MOUSE:
      return ui_usb_mouse_stop;
    case SCREEN_IMU_MONITOR:
      return ui_imu_monitor_stop;
    case SCREEN_RFID_MENU:
      return ui_rfid_menu_stop;
    case SCREEN_MUSE:
      return ui_muse_stop;
    case SCREEN_GROK_IDLE:
      return ui_grok_idle_stop;
    default:
      return NULL;
  }
}

static ui_open_fn_t screen_open_fn(screen_id_t s) {
  if (s == SCREEN_QUARTERMASTER)
    return quartermaster_ui_open;
  switch (s) {
    case SCREEN_WARDRIVE:
      return wardrive_ui_open;
    case SCREEN_WIFI_ESP_SCAN:
      return ui_wifi_esp_scan_open;
    case SCREEN_HOME:
      return ui_home_open;
    case SCREEN_WALLPAPER_SETTINGS:
      return ui_wallpaper_settings_open;
    case SCREEN_RF_AUDIO:
      return ui_rf_audio_open;
    case SCREEN_MENU:
      return ui_menu_open;
    case SCREEN_WIFI_MENU:
      return ui_wifi_menu_open;
    case SCREEN_WIFI_CHANNELS:
      return ui_wifi_channel_open;
    case SCREEN_WIFI_CLIENTS:
      return ui_wifi_client_open;
    case SCREEN_WIFI_SCAN_MENU:
      return ui_wifi_scan_open;
    case SCREEN_WIFI_NAMES:
      return ui_wifi_names_open;
    case SCREEN_CONNECT_WIFI:
      return ui_connect_wifi_open;
    case SCREEN_BLE_MENU:
      return ui_ble_menu_open;
    case SCREEN_BLE_SCAN:
      return ui_ble_scan_open;
    case SCREEN_GATT_EXPLORER:
      return ui_gatt_explorer_open;
    case SCREEN_BLE_MOUSE_PAIRING:
      return ui_ble_mouse_pairing_open;
    case SCREEN_BLE_MOUSE:
      return ui_ble_mouse_open;
    case SCREEN_CONNECT_BLUETOOTH:
      return ui_connect_bt_open;
    case SCREEN_NFC_MENU:
      return ui_nfc_menu_open;
    case SCREEN_NFC_EMULATE:
      return ui_nfc_emulate_open;
    case SCREEN_NFC_READ:
      return ui_nfc_read_open;
    case SCREEN_NFC_SAVED:
      return ui_nfc_saved_open;
    case SCREEN_NFC_WRITE:
      return ui_nfc_write_open;
    case SCREEN_NFC_CONFIG:
      return ui_nfc_config_open;
    case SCREEN_CARD_EMU:
      return ui_card_emu_open;
    case SCREEN_POWER:
      return ui_power_open;
    case SCREEN_SETTINGS:
      return ui_settings_open;
    case SCREEN_SETTINGS_DEV:
      return ui_settings_open_dev;
    case SCREEN_CONNECTION_SETTINGS:
      return ui_connection_settings_open;
    case SCREEN_WIFI_SETTINGS:
      return ui_connection_radio_wifi_open;
    case SCREEN_BLUETOOTH_SETTINGS:
      return ui_connection_radio_ble_open;
    case SCREEN_IR_MENU:
      return ui_ir_menu_open;
    case SCREEN_IR_RECEIVE:
      return ui_ir_receive_open;
    case SCREEN_IR_SEND:
      return ui_ir_send_open;
    case SCREEN_IR_REMOTE_TYPE:
      return ui_ir_remote_type_open;
    case SCREEN_IR_CONTROLLER:
      return ui_ir_controller_open;
    case SCREEN_IR_SAVED:
      return ui_ir_saved_open;
    case SCREEN_IR_BURST:
      return ui_ir_burst_open;
    case SCREEN_HAPTIC:
      return ui_haptic_open;
    case SCREEN_SPEAKER:
      return ui_speaker_open;
    case SCREEN_MIC_REC:
      return ui_micrec_open;
    case SCREEN_WAV_PLAYER:
      return ui_wav_player_open;
    case SCREEN_MP4_PLAYER:
      return ui_mp4_player_open;
    case SCREEN_MP3_PLAYER:
      return ui_mp3_player_open;
    case SCREEN_PLAYER:
      return ui_wav_library_open;
    case SCREEN_IMAGE_VIEWER:
      return ui_image_viewer_open;
    case SCREEN_USB_STORAGE:
      return ui_usb_storage_open;
    case SCREEN_SPECTRUM:
      return ui_spectrum_open;
    case SCREEN_LORA_CHAT:
      return ui_lora_chat_open;
    case SCREEN_GAMES_MENU:
      return ui_games_menu_open;
    case SCREEN_APPS:
      return ui_apps_open;
    case SCREEN_SCRIPTS:
      return ui_scripts_open;
    case SCREEN_GAME_SNAKE:
      return ui_snake_open;
    case SCREEN_GAME_BREAKOUT:
      return ui_breakout_open;
    case SCREEN_GAME_GB:
      return ui_gb_open;
    case SCREEN_GAME_DOOM:
      return ui_doom_real_open;
    case SCREEN_MUSE:
      return ui_muse_open;
    case SCREEN_GROK_IDLE:
      return ui_grok_idle_open;
    case SCREEN_OCTOBIT_STATUS:
      return ui_octobit_status_open;
    case SCREEN_DEV_MENU:
      return ui_dev_menu_open;
    case SCREEN_SUBGHZ_MENU:
      return ui_subghz_menu_open;
    case SCREEN_SUBGHZ_WATERFALL:
      return ui_subghz_waterfall_open;
    case SCREEN_SUBGHZ_SPECTRUM:
      return ui_subghz_frequency_open;
    case SCREEN_SUBGHZ_READ_CONTINUOUS:
      return ui_subghz_receive_open;
    case SCREEN_SUBGHZ_READ:
      return ui_subghz_read_open;
    case SCREEN_SUBGHZ_BRUTE:
      return ui_subghz_brute_open;
    case SCREEN_BLE_BEACON_SPAM:
      return ui_beacon_spam_open;
    case SCREEN_RFID_MENU:
      return ui_rfid_menu_open;
    case SCREEN_HID_MENU:
      return hid_menu_ui_open;
    case SCREEN_BADUSB_MENU:
      return ui_badusb_menu_open;
    case SCREEN_GPIO:
      return ui_gpio_open;
    case SCREEN_FILES:
      return ui_files_open;
    case SCREEN_WIFI_ATTACK_MENU:
      return ui_wifi_attack_open;
    case SCREEN_WIFI_PACKETS_MENU:
      return ui_wifi_packets_open;
    case SCREEN_WIFI_EVIL_TWIN:
      return ui_wifi_evil_twin_open;
    case SCREEN_WIFI_COMMON_PORTAL:
      return ui_wifi_common_portal_open;
    case SCREEN_COMPANION_PAIRING:
      return ui_companion_pairing_open;
    case SCREEN_BLE_SPAM_SELECT:
      return ui_ble_spam_select_open;
    case SCREEN_BLE_SPAM:
      return ui_ble_spam_open;
    case SCREEN_DISPLAY_SETTINGS:
      return ui_display_settings_open;
    case SCREEN_INTERFACE_SETTINGS:
      return ui_interface_settings_open;
    case SCREEN_SOUND_SETTINGS:
      return ui_sound_settings_open;
    case SCREEN_DEEP_SLEEP:
      return ui_deep_sleep_open;
    case SCREEN_BATTERY_SETTINGS:
      return ui_battery_settings_open;
    case SCREEN_ABOUT_SETTINGS:
      return ui_about_settings_open;
    case SCREEN_STORAGE:
      return ui_storage_settings_open;
    case SCREEN_AUTHENTICATION:
      return authentication_ui_open;
    case SCREEN_TIME:
      return ui_time_open;
    case SCREEN_THEME_SELECTOR:
      return ui_theme_selector_open;
    case SCREEN_BLE_DETECT_MENU:
      return ui_ble_detect_open;
    case SCREEN_BLE_SNIFFER:
      return ui_ble_sniffer_open;
    case SCREEN_BLE_TRACKER:
      return ui_ble_tracker_open;
    case SCREEN_BLE_SKIMMER:
      return ui_ble_skimmer_open;
    case SCREEN_BLE_EXPOSURE:
      return ui_ble_exposure_open;
    case SCREEN_BLE_KEYBOARD:
      return ui_ble_keyboard_open;
    case SCREEN_BLE_FLOOD:
      return ui_ble_flood_open;
    case SCREEN_BLE_RADIO:
      return ui_ble_radio_open;
    case SCREEN_BLE_TRACK_DEVICE:
      return ui_ble_track_device_open;
    case SCREEN_BLE_SPAM_NAMES:
      return ui_ble_spam_names_open;
    case SCREEN_WIFI_PORT_SCAN:
      return ui_wifi_port_scan_open;
    case SCREEN_WIFI_PROBE_MON:
      return ui_wifi_probe_mon_open;
    case SCREEN_WIFI_TARGET_CLIENTS:
      return ui_wifi_target_clients_open;
    case SCREEN_WIFI_DEAUTH_DETECTOR:
      return ui_wifi_deauth_detector_open;
    case SCREEN_WIFI_SIGNAL_LOCATOR:
      return ui_wifi_signal_locator_open;
    case SCREEN_NFC_SCAN:
      return ui_nfc_scan_open;
    case SCREEN_SUBGHZ_SEND:
      return ui_subghz_send_open;
    case SCREEN_SYSTEM_UPDATE:
      return ui_system_update_open;
    case SCREEN_C5_UPDATE:
      return ui_c5_update_open;
    case SCREEN_C5_STATUS:
      return ui_c5_status_open;
    case SCREEN_C5_CONSOLE:
      return ui_c5_console_open;
    case SCREEN_LED_CTRL:
      return ui_led_ctrl_open;
    case SCREEN_LORA_TRACEROUTE:
      return ui_lora_traceroute_open;
    case SCREEN_LORA_RNODE:
      return ui_lora_rnode_open;
    case SCREEN_LORA_MQTT:
      return ui_lora_mqtt_open;
    case SCREEN_DEV_CONSOLE:
      return ui_dev_console_open;
    case SCREEN_PC_MONITOR:
      return pc_monitor_ui_open;
    case SCREEN_DEV_DIAG:
      return ui_dev_diag_open;
    case SCREEN_BOOT_MAP:
      return ui_boot_map_open;
    case SCREEN_CRASH_REPORT:
      return ui_crash_report_open;
    case SCREEN_NFC_BANKCARD:
      return ui_nfc_bankcard_open;
    case SCREEN_NFC_DESFIRE:
      return ui_nfc_desfire_open;
    case SCREEN_NFC_ISO15693:
      return ui_nfc_iso15693_open;
    case SCREEN_NFC_ULTRALIGHT:
      return ui_nfc_ultralight_open;
    case SCREEN_NFC_NDEF:
      return ui_nfc_ndef_open;
    case SCREEN_NFC_PLUS:
      return ui_nfc_plus_open;
    case SCREEN_NFC_ST25TB:
      return ui_nfc_st25tb_open;
    case SCREEN_NFC_SLIX:
      return ui_nfc_slix_open;
    case SCREEN_NFC_TEXKOM_EMULATE:
      return ui_nfc_texkom_emulate_open;
    case SCREEN_NFC_V_EMULATE:
      return ui_nfc_v_emulate_open;
    case SCREEN_NFC_TEXKOM:
      return ui_nfc_texkom_open;
    case SCREEN_NFC_NTAG4XX:
      return ui_nfc_ntag4xx_open;
    case SCREEN_NFC_ARCHIVE:
      return ui_nfc_archive_open;
    case SCREEN_NFC_FELICA:
      return ui_nfc_felica_open;
    case SCREEN_NFC_P2P:
      return ui_nfc_p2p_open;
    case SCREEN_NFC_KEYDICT:
      return ui_nfc_keydict_open;
    case SCREEN_NFC_APDU:
      return ui_nfc_apdu_open;
    case SCREEN_SUBGHZ_CONFIG:
      return ui_subghz_config_open;
    case SCREEN_IR_RAW:
      return ui_ir_raw_open;
    case SCREEN_LORA_CHANNELS:
      return ui_lora_channels_open;
    case SCREEN_LORA_POSITION:
      return ui_lora_position_open;
    case SCREEN_LORA_TELEMETRY:
      return ui_lora_telemetry_open;
    case SCREEN_LORA_SECURE_DM:
      return ui_lora_securedm_open;
    case SCREEN_WIFI_HANDSHAKE:
      return ui_wifi_handshake_open;
    case SCREEN_WIFI_ETHERNET:
      return ui_wifi_ethernet_open;
    case SCREEN_WIFI_HOTSPOT:
      return ui_wifi_hotspot_open;
    case SCREEN_IMU_MONITOR:
      return ui_imu_monitor_open;
    case SCREEN_SD_HEALTH:
      return ui_sd_health_open;
    case SCREEN_USB_MOUSE:
      return ui_usb_mouse_open;
    default:
      return NULL;
  }
}

bool ui_screen_shows_chrome(screen_id_t s) {
  if (s == SCREEN_QUARTERMASTER)
    return false;
  if (s == SCREEN_WIFI_ESP_SCAN)
    return false;
  if (s == SCREEN_NONE)
    return false;
  switch (s) {
    case SCREEN_WIFI_SCAN_MENU:
    case SCREEN_WIFI_CHANNELS:
    case SCREEN_WIFI_CLIENTS:
    case SCREEN_WIFI_ATTACK_MENU:
    case SCREEN_WIFI_PACKETS_MENU:
    case SCREEN_WIFI_EVIL_TWIN:
    case SCREEN_WIFI_COMMON_PORTAL:
    case SCREEN_WIFI_PORT_SCAN:
    case SCREEN_WIFI_PROBE_MON:
    case SCREEN_WIFI_TARGET_CLIENTS:
    case SCREEN_WIFI_DEAUTH_DETECTOR:
    case SCREEN_WIFI_HANDSHAKE:
    case SCREEN_WIFI_HOTSPOT:
    case SCREEN_WIFI_ETHERNET:
    case SCREEN_BLE_SCAN:
    case SCREEN_BLE_SPAM:
    case SCREEN_BLE_BEACON_SPAM:
    case SCREEN_BLE_SNIFFER:
    case SCREEN_BLE_TRACKER:
    case SCREEN_BLE_SKIMMER:
    case SCREEN_BLE_EXPOSURE:
    case SCREEN_BLE_FLOOD:
    case SCREEN_BLE_TRACK_DEVICE:
    case SCREEN_BLE_KEYBOARD:
    case SCREEN_BLE_MOUSE:
    case SCREEN_NFC_READ:
    case SCREEN_NFC_WRITE:
    case SCREEN_NFC_EMULATE:
    case SCREEN_CARD_EMU:
    case SCREEN_NFC_SCAN:
    case SCREEN_NFC_P2P:
    case SCREEN_NFC_APDU:
    case SCREEN_IR_RECEIVE:
    case SCREEN_IR_SEND:
    case SCREEN_IR_BURST:
    case SCREEN_IR_CONTROLLER:
    case SCREEN_IR_RAW:
    case SCREEN_SUBGHZ_SPECTRUM:
    case SCREEN_SUBGHZ_SEND:
    case SCREEN_SUBGHZ_BRUTE:
    case SCREEN_WAV_PLAYER:
    case SCREEN_MP4_PLAYER:
    case SCREEN_MP3_PLAYER:
    case SCREEN_IMAGE_VIEWER:
    case SCREEN_USB_STORAGE:
    case SCREEN_SPECTRUM:
    case SCREEN_MIC_REC:
    case SCREEN_LORA_RNODE:
    case SCREEN_LORA_TELEMETRY:
    case SCREEN_LORA_MQTT:
    case SCREEN_USB_MOUSE:
    case SCREEN_IMU_MONITOR:
    case SCREEN_DEV_CONSOLE:
    case SCREEN_DEV_DIAG:
    case SCREEN_PC_MONITOR:
    case SCREEN_BOOT_MAP:
    case SCREEN_CRASH_REPORT:
    case SCREEN_SYSTEM_UPDATE:
    case SCREEN_TIME:
    case SCREEN_APP_RUNNING:
    case SCREEN_MUSE:
    case SCREEN_GROK_IDLE:
      return false;
    default:
      return true;
  }
}

void sx1262_stop_rx(void);
esp_err_t sx1262_receive_continuous(void);

static bool is_lora_screen(screen_id_t s) {
  switch (s) {
    case SCREEN_LORA_CHAT:
    case SCREEN_LORA_RNODE:
    case SCREEN_LORA_TRACEROUTE:
    case SCREEN_LORA_CHANNELS:
    case SCREEN_LORA_POSITION:
    case SCREEN_LORA_TELEMETRY:
    case SCREEN_LORA_SECURE_DM:
    case SCREEN_LORA_MQTT:
      return true;
    default:
      return false;
  }
}

static void update_lora_navigation_radio(screen_id_t from, screen_id_t to) {
  // Mesh workers retain radio ownership while their UI is in the background.
  if (lora_session_active() != LORA_PROTO_NONE)
    return;
  if (is_lora_screen(from) && !is_lora_screen(to))
    sx1262_stop_rx();
  else if (!is_lora_screen(from) && is_lora_screen(to))
    (void)sx1262_receive_continuous();
}

// Display lease (RES_DISPLAY). The UI holds it while a native firmware screen is
// foreground; a running app holds it while its own screen is up. When a native
// screen returns to the foreground the UI re-claims the lane, which preempts a
// running app (UI prio 20 > app prio 10) and fires the app's on_revoke ->
// resource_lost(). Handing the panel to an app (ui_app_screen_enter) releases the
// UI's grant so the app's screen_open can take it.
static res_handle_t s_ui_display = RES_HANDLE_NONE;

static void ui_display_ui_revoked(void *user) {
  (void)user; // nothing higher than the UI takes the panel today; keep the slot sane
  s_ui_display = RES_HANDLE_NONE;
}

static void ui_display_claim_ui(void) {
  if (resource_handle_valid(s_ui_display))
    return; // already ours
  res_request_t req = {
      .id = RES_DISPLAY,
      .lane = RES_LANE_MAIN,
      .owner_kind = RES_OWNER_UI,
      .owner_task = NULL,
      .priority = 0, // default: UI = 20
      .allow_preempt = true,
      .on_revoke = ui_display_ui_revoked,
      .user = NULL,
  };
  if (resource_acquire(&req, &s_ui_display) != ESP_OK)
    s_ui_display = RES_HANDLE_NONE; // degrade: no clean preemption, UI still draws
}

static void ui_display_release_ui(void) {
  resource_release(s_ui_display);
  s_ui_display = RES_HANDLE_NONE;
}

void ui_prepare_shutdown(void) {
  screen_id_t closing = current_screen_id;
  ui_close_fn_t close_fn = screen_close_fn(closing);
  if (close_fn != NULL)
    close_fn();
  if (is_lora_screen(closing))
    sx1262_stop_rx();
  // A native shutdown screen must own the panel even if an ELF app was active.
  ui_display_claim_ui();
  clear_current_screen();
  ui_chrome_set_status_enabled(false);
  current_screen_id = SCREEN_NONE;
}

void ui_switch_screen(screen_id_t new_screen) {
  if (companion_session_is_exclusive())
    return;
  ui_open_fn_t open_fn = screen_open_fn(new_screen);
  if (open_fn == NULL) {
    ESP_LOGW(TAG, "Screen %d not available — staying put", (int)new_screen);
    return;
  }

  input_lock_until = lv_tick_get() + INPUT_LOCK_MS;

  if (ui_acquire()) {
    // A native screen is coming to the foreground: (re)claim the panel for the UI.
    // If an app held it, this preempts the app and fires its resource_lost().
    ui_display_claim_ui();
    screen_id_t from = current_screen_id;
    lv_obj_t *outgoing = lv_screen_active();
    // A screen builder may delete/rebuild the active screen. Track deletion, not
    // pointer validity: its address can be reused for a child of the new screen.
    lv_event_dsc_t *outgoing_watch =
        outgoing == NULL
            ? NULL
            : lv_obj_add_event_cb(outgoing, screen_slot_clear_cb, LV_EVENT_DELETE, &outgoing);
    if (outgoing != NULL && outgoing_watch == NULL) {
      ESP_LOGE(TAG, "Cannot track outgoing screen; keeping current view");
      ui_release();
      return;
    }
    ui_close_fn_t close_fn = screen_close_fn(current_screen_id);
    const bool mouse_transition =
        (from == SCREEN_BLE_MOUSE || from == SCREEN_BLE_MOUSE_PAIRING) &&
        (new_screen == SCREEN_BLE_MOUSE || new_screen == SCREEN_BLE_MOUSE_PAIRING);
    if (close_fn != NULL && !mouse_transition) {
      close_fn();
    }
    clear_current_screen();
    if (new_screen == SCREEN_HOME || new_screen == SCREEN_MENU)
      ui_chrome_set_breadcrumb_root("");
    ui_chrome_set_status_enabled(ui_screen_shows_chrome(new_screen));
    open_fn();
    current_screen_id = new_screen;
    update_lora_navigation_radio(from, new_screen);
    if (outgoing != NULL) {
      lv_obj_remove_event_dsc(outgoing, outgoing_watch);
      if (outgoing != lv_screen_active())
        lv_obj_del_async(outgoing);
    }
    screen_tips_hook(new_screen);
    ui_release();
  }
}

void ui_app_screen_enter(lv_obj_t *scr, ui_input_handler_t handler, void *ctx) {
  if (scr == NULL)
    return;
  ui_display_release_ui(); // drop the panel so the app's screen_open can lease it
  input_lock_until = lv_tick_get() + INPUT_LOCK_MS;
  lv_obj_t *outgoing = lv_screen_active();
  ui_close_fn_t close_fn = screen_close_fn(current_screen_id);
  if (close_fn != NULL)
    close_fn();
  clear_current_screen();
  ui_chrome_set_status_enabled(false);
  lv_screen_load(scr);
  current_screen_id = SCREEN_APP_RUNNING;
  ui_input_set_screen_handler(handler, ctx);
  if (outgoing != NULL && outgoing != scr && lv_obj_is_valid(outgoing))
    lv_obj_del_async(outgoing);
}

bool ui_acquire(void) {
  if (!lvgl_glue_lock(UI_LOCK_TIMEOUT_MS)) {
    ESP_LOGW(TAG, "ui_acquire timed out after %d ms; UI lock held elsewhere", UI_LOCK_TIMEOUT_MS);
    return false;
  }
  return true;
}

void ui_release(void) {
  lvgl_glue_unlock();
}

void ui_async_call(lv_async_cb_t cb, void *user_data) {
  if (ui_acquire()) {
    lv_async_call(cb, user_data);
    ui_release();
  }
}

void ui_screen_load(lv_obj_t *scr) {
  lv_obj_set_style_text_color(scr, current_theme.text_main, 0);
  lv_screen_load(scr);
}

static void screen_slot_clear_cb(lv_event_t *e) {
  lv_obj_t **slot = lv_event_get_user_data(e);
  if (slot != NULL && *slot == lv_event_get_target(e))
    *slot = NULL;
}

void ui_screen_load_owned(lv_obj_t **slot, lv_obj_t *scr) {
  if (slot != NULL)
    *slot = scr;
  lv_obj_add_event_cb(scr, screen_slot_clear_cb, LV_EVENT_DELETE, slot);
  ui_screen_load(scr);
}

screen_id_t ui_current_screen(void) {
  return current_screen_id;
}

void ui_relayout_current_screen(void) {
  if (current_screen_id != SCREEN_NONE)
    ui_switch_screen(current_screen_id);
}

void ui_manager_relayout_current(void) {}

bool ui_btn_up(void) {
  return up_button_is_down();
}

bool ui_btn_down(void) {
  return down_button_is_down();
}

bool ui_btn_left(void) {
  return left_button_is_down();
}

bool ui_btn_right(void) {
  return right_button_is_down();
}
