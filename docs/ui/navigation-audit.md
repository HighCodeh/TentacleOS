<!--
Copyright (c) 2025 HIGH CODE LLC

TentacleOS is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

TentacleOS is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.
-->

# Navigation audit

Scope: static review of registered native routes, screen source files
(including shared builders/wrappers), and BACK/ESC handlers. The registered route
inventory includes the current Sub-GHz views and excludes removed routes.
This is a code audit, not a claim that every route was exercised on hardware.
The inventory below identifies the implementation and explicit close hook for
all registered routes. Shared builders and custom ELF-app navigation need their
own state contracts; a route ID is not necessarily a single visual page.

## Corrected return paths

| Entry path | BACK behavior after correction |
|---|---|
| HID → Authentication → Accounts | Returns to Authentication, retiring any queued LEFT/RIGHT account switch. Delete confirmation BACK returns to the selected account without a mutation. |
| HID → Authentication → Passkeys | During startup, requests Stop after admission. While active, stops and stays in the status view. After confirmed stop, returns to Authentication. |
| Developer → Apps | Returns to Developer, not the coverflow root. |
| Settings → Interface → Theme | Returns to Interface; direct Settings → Theme still returns to Settings. |
| Settings → Audio & Haptics → tool | Returns to Audio & Haptics, retaining that submenu rather than skipping to Settings root. |
| Settings main/Firmware → C5 Control → Console | Console returns to C5 Control; C5 Control returns to the originating Settings view. |
| NFC Read → dictionary/APDU/bank card/write/emulate/protocol tool | Returns to Read; direct NFC menu entry still returns to the NFC menu. Read is reopened, not a suspended snapshot of the previous RF operation. |
| NFC Saved → emulation (Classic/Type V/Texkom) | Returns to Saved instead of the NFC root. |
| LoRa → selected protocol → feature | Returns to the protocol home, preserving protocol selection even before a session connects. |
| Wi-Fi → signal locator → target | Stops polling and returns to the retained AP selection list. |
| Wi-Fi → target clients → target | Stops polling and returns to the retained AP selection list. |
| IR Send → completed-send options | Returns to the signal list rather than skipping to the feature root. |
| Home → Menu → feature | Child returns stay within the feature; its root returns to Menu, then Home. |
| Settings/Audio & Haptics/Interface/Infrared → child → BACK | Reopens the parent with its selected row retained. |
| Theme selector → apply confirmation → BACK | Cancels without writing the theme or restarting; the next BACK returns to the caller. |

Screen deletion now clears an owner slot only if that slot still points to the
object being deleted. Rebuilding a view before deleting its old screen must not
clear the new screen's pointer. The central built-in transition also watches the
outgoing root's DELETE event while its replacement is built. A builder can delete
that root synchronously, and the allocator can reuse its address for a new child;
`lv_obj_is_valid()` alone cannot distinguish those lifetimes. Once the old root
is deleted it is never queued for another asynchronous delete. The temporary
watch is removed before returning, and registration failure leaves the existing
screen intact. Host regressions cover address reuse and ordinary delayed teardown.

## Other route contracts reviewed

- Connections returns to Settings; Connect Wi-Fi/Bluetooth returns to Connections.
- Wi-Fi live scanning uses the first BACK to stop acquisition and expose results;
  results/configuration and per-feature root navigation remain separate steps.
- BLE detection tools return to Detection; advertising execution returns to its
  selector, then the BLE root. HID pairing/mouse transitions share radio ownership.
- IR saved signals retain command → file → protocol → IR root levels. Remote
  controllers return to device selection. IR library navigation is managed by its
  own builder rather than a separate registered route.
- HID contains BadUSB; its BACK returns to the selected coverflow category.
  BadUSB internal pages return to its functions, whose BACK returns to HID.
  USB mouse returns to BadUSB. HID preserves the old category ID for Home favorites;
  the new BadUSB route is appended, so other persisted screen IDs do not shift.
- RFID, Files and LoRa chat use internal view state for nested pages;
  their root exits remain Menu. Audio/image/video callers explicitly set `s_return`.
- Games return to Games; Developer diagnostics return to Developer. Native app
  launchers hand control to the separate app-screen lifecycle.
- USB Storage intentionally returns Home when the SD cannot be remounted; its
  normal successful exit returns Files. This error-recovery exception is not a
  duplicate BACK. Formatting/write/update states can consume BACK as cancellation
  or defer exit while a critical write is active.
- Home opens Menu with OK or DOWN. Feature exits keep their declared parents;
  screen changes do not capture previews or retain cross-application drafts.

## Lifecycle contract after UI consolidation

Migrated resource-owning views use the central close hooks listed below, with guarded
DELETE fallbacks where widgets may be destroyed outside navigation. This includes
IR Receive/Send/Burst/Controller, audio tools, games, file viewers, diagnostics,
LoRa auxiliary screens and the Bluetooth views. A hook requests service shutdown;
it does not imply a synchronous hardware join on the LVGL thread.

BLE Scan still allows its bounded acquisition worker to finish after navigation;
its UI timer is stopped by `ui_ble_scan_stop`. Re-entry retains the in-flight scan
instead of starting a second worker. Connect Bluetooth now isolates worker results
from widgets and rejects stale entry generations; its close hook stops UI polling.
NFC Write and Recorder likewise keep buffers worker-owned until the outstanding
operation ends and refuse a competing start. These constraints preserve ownership
without blocking navigation on a long peripheral operation.

The Connections menu detaches widget updates on close and releases idle UART
polling immediately. A pending mux request or active native USB retains the
completion timer until native USB is inactive and its no-sleep lease is released.
This preserves an active USB session across navigation without leaving an idle
menu timer running. Its host fixture checks pending completion off-screen, balanced
leases, repeated entry/deletion and failed root/timer creation with the mux mocked.

Programmatic navigation, failed startup and repeated entry are covered by the
subsystem host fixtures called from `tools/highboy/test_ui.command`. The fixtures
use real LVGL and mocked peripheral boundaries; they do not prove radio timing or
hardware shutdown. The table records exact current hook registration. A route
without a hook may be a static menu or a wrapper; check its implementation before
inferring that it owns a background operation.

## Validation

`tools/highboy/tests/test_ui_navigation.py` compiles production router/keypad code
and the Settings/LoRa opening functions with host fakes and sanitizer support.
The November 18 macOS run used UBSan; ASan could not initialize on that host. It covers
short/held BACK, popup gesture ownership, keyboard/legacy keypad exclusion,
Settings and LoRa subview returns, and delayed deletion of an old screen.
The Wi-Fi live scan and format UI host suites also pass. P4 build is checked
separately; host mocks do not validate actual radio teardown or physical timing.

The 18 November UI audit maps 135 registered native routes. Candidate `ui07`
(SHA-256 `a2678b002913dbced52ea4b3373a7833735f3291037819fbb09e82b8b2a51e63`)
passed entry/BACK checks for 119 routes in portrait without reset markers,
truncated snapshots or a non-Home route remaining after the expected BACK steps.
The final `ui08` candidate adds compact footer hints and single-line grid titles.
On that candidate, three acknowledged physical-key simulations 152.5/152.3 ms
apart moved the carousel from Wi-Fi to RFID; an immediate left/OK sequence
opened NFC, then BACK returned to Menu and Home. The last grid item was visible
in both orientations. Six Home/Menu/NFC cycles held internal free RAM at
80,603–80,607 bytes; PSRAM free changed by 260 bytes from first to last sample
(31,983,400 to 31,983,140). This short run is not a global leak-free guarantee.
Portrait rotation, default theme and 100% brightness were restored; NFC emulation
reported idle. Final screenshots confirm compact LED/SD/telemetry footer hints.

The original wider-layout pass covered 116 completed routes before corrections;
13 changed layouts were then captured in both orientations on `ui07`.
These checks cover entry/error states and selected scrolling paths, not every
card, file, connection or RF exchange. Sixteen mode-changing/fixture-dependent
routes were excluded from automated entry (HID/USB, immediate RF execution,
Doom direct-display handoff, companion links and active port probing).
BLE Sniffer and Exposure no longer reset on entry; the tested C5 session-start
path returned communication errors in that earlier UI pass. The subsequent
18 November C5 update corrected task memory placement and capture stream enable;
four passive capture entry/exit cycles received advertisements. See the current
[Bluetooth validation](../bluetooth/README.md). Those radio results are separate
from this navigation coverage.

On hardware, check each corrected path twice, including rapid re-entry and opening
then cancelling shutdown. For Wi-Fi, stop a scan, inspect its retained results,
then press BACK again. Do not equate these route checks with RF validation.

## Settings and Wi-Fi grouping

Settings exposes one Power entry; the old Battery route delegates to its same
open/close implementation. Deep sleep returns to Power. Theme is nested under
Interface, and P4 update/restart plus C5 maintenance share System & Firmware.
The update screen returns to that maintenance group.

Wi-Fi uses internal Scan & Recon and Authorized tests groups without starting
radios on entry. Returning from a leaf restores its group and selection; a second
BACK returns to Wi-Fi. The Connect screen returns to Wi-Fi, not radio preferences.
Handshake capture is owned by Packet capture; its BACK/error paths return there
with the Handshake row selected. EAPOL PCAP remains a separate filtered recorder.
Radio preference BACK queues the service request and waits for successful save;
failed apply/persistence retains the draft for retry. Explicit close detaches UI
and may queue remaining edits on programmatic navigation without blocking LVGL.
Host checks cover these menu transitions, automatic-save failure/retry, unified
power controls and both layouts/themes. Radio and battery services are mocked.

## Registered route inventory

“None” means no entry in `screen_close_fn`; inspect the linked source for fallback
cleanup and finite operations. This table records the reviewed route coverage and ownership boundaries; it is
not a list of validated hardware behaviors.

| Route | Implementation | Explicit close hook |
|---|---|---|
| `SCREEN_WARDRIVE` | [wardrive_ui_open](../../firmware_p4/components/Applications/ui/screens/wifi/wardrive_ui.c) | `wardrive_ui_stop` |
| `SCREEN_WIFI_ESP_SCAN` | [ui_wifi_esp_scan_open](../../firmware_p4/components/Applications/ui/screens/wifi/ui_wifi_esp_scan.c) | `ui_wifi_esp_scan_stop` |
| `SCREEN_HOME` | [ui_home_open](../../firmware_p4/components/Applications/ui/screens/home/home_ui.c) | `ui_home_close` |
| `SCREEN_WALLPAPER_SETTINGS` | [ui_wallpaper_settings_open](../../firmware_p4/components/Applications/ui/screens/settings/wallpaper_settings_ui.c) | `ui_wallpaper_settings_close` |
| `SCREEN_RF_AUDIO` | [ui_rf_audio_open](../../firmware_p4/components/Applications/ui/screens/subghz/rf_audio_ui.c) | `ui_rf_audio_close` |
| `SCREEN_MENU` | [ui_menu_open](../../firmware_p4/components/Applications/ui/screens/menu/menu_ui.c) | `ui_menu_close` |
| `SCREEN_WIFI_MENU` | [ui_wifi_menu_open](../../firmware_p4/components/Applications/ui/screens/wifi/wifi_ui.c) | None |
| `SCREEN_WIFI_CHANNELS` | [ui_wifi_channel_open](../../firmware_p4/components/Applications/ui/screens/wifi/wifi_channel_ui.c) | None |
| `SCREEN_WIFI_CLIENTS` | [ui_wifi_client_open](../../firmware_p4/components/Applications/ui/screens/wifi/wifi_client_ui.c) | None |
| `SCREEN_WIFI_SCAN_MENU` | [ui_wifi_scan_open](../../firmware_p4/components/Applications/ui/screens/wifi/wifi_scan_ui.c) | None |
| `SCREEN_WIFI_NAMES` | [ui_wifi_names_open](../../firmware_p4/components/Applications/ui/screens/wifi/wifi_names_ui.c) | None |
| `SCREEN_CONNECT_WIFI` | [ui_connect_wifi_open](../../firmware_p4/components/Applications/ui/screens/connect_wifi/connect_wifi_ui.c) | `ui_connect_wifi_close` |
| `SCREEN_BLE_MENU` | [ui_ble_menu_open](../../firmware_p4/components/Applications/ui/screens/bluetooth/ui_ble_menu.c) | None |
| `SCREEN_BLE_SCAN` | [ui_ble_scan_open](../../firmware_p4/components/Applications/ui/screens/bluetooth/ble_scan_ui.c) | `ui_ble_scan_close` |
| `SCREEN_GATT_EXPLORER` | [ui_gatt_explorer_open](../../firmware_p4/components/Applications/ui/screens/bluetooth/gatt_explorer_ui.c) | `ui_gatt_explorer_close` |
| `SCREEN_BLE_MOUSE_PAIRING` | [ui_ble_mouse_pairing_open](../../firmware_p4/components/Applications/ui/screens/bluetooth/ble_mouse_ui.c) | `ui_ble_mouse_stop` |
| `SCREEN_BLE_MOUSE` | [ui_ble_mouse_open](../../firmware_p4/components/Applications/ui/screens/bluetooth/ble_mouse_ui.c) | `ui_ble_mouse_stop` |
| `SCREEN_CONNECT_BLUETOOTH` | [ui_connect_bt_open](../../firmware_p4/components/Applications/ui/screens/connect_bluetooth/connect_bt_ui.c) | `ui_connect_bt_close` |
| `SCREEN_NFC_MENU` | [ui_nfc_menu_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_menu_ui.c) | None |
| `SCREEN_NFC_EMULATE` | [ui_nfc_emulate_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_emulate_ui.c) | `ui_nfc_emulate_stop` |
| `SCREEN_NFC_READ` | [ui_nfc_read_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_read_ui.c) | `ui_nfc_read_stop` |
| `SCREEN_NFC_SAVED` | [ui_nfc_saved_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_saved_ui.c) | `ui_nfc_saved_stop` |
| `SCREEN_NFC_WRITE` | [ui_nfc_write_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_write_ui.c) | `ui_nfc_write_stop` |
| `SCREEN_NFC_CONFIG` | [ui_nfc_config_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_config_ui.c) | None |
| `SCREEN_CARD_EMU` | [ui_card_emu_open](../../firmware_p4/components/Applications/ui/screens/nfc/card_emu_ui.c) | `ui_nfc_emulate_stop` |
| `SCREEN_POWER` | [ui_power_open](../../firmware_p4/components/Applications/ui/screens/power/power_ui.c) | `ui_power_close` |
| `SCREEN_SETTINGS` | [ui_settings_open](../../firmware_p4/components/Applications/ui/screens/settings/settings_ui.c) | None |
| `SCREEN_SETTINGS_DEV` | [ui_settings_open_dev](../../firmware_p4/components/Applications/ui/screens/settings/settings_ui.c) | None |
| `SCREEN_CONNECTION_SETTINGS` | [ui_connection_settings_open](../../firmware_p4/components/Applications/ui/screens/connection_settings/connection_settings_ui.c) | `ui_connection_settings_close` |
| `SCREEN_WIFI_SETTINGS` (Region: OK applies, BACK cancels country draft) | [ui_connection_radio_wifi_open](../../firmware_p4/components/Applications/ui/screens/connection_settings/connection_radio_ui.c) | `ui_connection_radio_close` |
| `SCREEN_BLUETOOTH_SETTINGS` | [ui_connection_radio_ble_open](../../firmware_p4/components/Applications/ui/screens/connection_settings/connection_radio_ui.c) | `ui_connection_radio_close` |
| `SCREEN_IR_MENU` | [ui_ir_menu_open](../../firmware_p4/components/Applications/ui/screens/infrared/ir_menu_ui.c) | None |
| `SCREEN_IR_RECEIVE` | [ui_ir_receive_open](../../firmware_p4/components/Applications/ui/screens/infrared/ir_receive_ui.c) | `ui_ir_receive_close` |
| `SCREEN_IR_SEND` | [ui_ir_send_open](../../firmware_p4/components/Applications/ui/screens/infrared/ir_send_ui.c) | `ui_ir_send_close` |
| `SCREEN_IR_REMOTE_TYPE` | [ui_ir_remote_type_open](../../firmware_p4/components/Applications/ui/screens/infrared/ir_remote_type_ui.c) | None |
| `SCREEN_IR_CONTROLLER` | [ui_ir_controller_open](../../firmware_p4/components/Applications/ui/screens/infrared/ir_controller_ui.c) | `ui_ir_controller_close` |
| `SCREEN_IR_SAVED` | [ui_ir_saved_open](../../firmware_p4/components/Applications/ui/screens/infrared/ir_saved_ui.c) | None |
| `SCREEN_IR_BURST` | [ui_ir_burst_open](../../firmware_p4/components/Applications/ui/screens/infrared/ir_burst_ui.c) | `ui_ir_burst_close` |
| `SCREEN_HAPTIC` | [ui_haptic_open](../../firmware_p4/components/Applications/ui/screens/haptic/haptic_ui.c) | None |
| `SCREEN_SPEAKER` | [ui_speaker_open](../../firmware_p4/components/Applications/ui/screens/audio/speaker_ui.c) | `ui_speaker_close` |
| `SCREEN_MIC_REC` | [ui_micrec_open](../../firmware_p4/components/Applications/ui/screens/audio/micrec_ui.c) | `ui_micrec_close` |
| `SCREEN_WAV_PLAYER` | [ui_wav_player_open](../../firmware_p4/components/Applications/ui/screens/audio/wav_player_ui.c) | `ui_wav_player_stop` |
| `SCREEN_MP4_PLAYER` | [ui_mp4_player_open](../../firmware_p4/components/Applications/ui/screens/video/mp4_player_ui.c) | `ui_mp4_player_stop` |
| `SCREEN_MP3_PLAYER` | [ui_mp3_player_open](../../firmware_p4/components/Applications/ui/screens/audio/mp3_player_ui.c) | `ui_mp3_player_stop` |
| `SCREEN_PLAYER` | [ui_wav_library_open](../../firmware_p4/components/Applications/ui/screens/audio/wav_library_ui.c) | None |
| `SCREEN_IMAGE_VIEWER` | [ui_image_viewer_open](../../firmware_p4/components/Applications/ui/screens/images/image_viewer_ui.c) | `ui_image_viewer_stop` |
| `SCREEN_USB_STORAGE` | [ui_usb_storage_open](../../firmware_p4/components/Applications/ui/screens/files/usb_storage_ui.c) | `ui_usb_storage_stop` |
| `SCREEN_SPECTRUM` | [ui_spectrum_open](../../firmware_p4/components/Applications/ui/screens/audio/spectrum_ui.c) | `ui_spectrum_close` |
| `SCREEN_LORA_CHAT` | [ui_lora_chat_open](../../firmware_p4/components/Applications/ui/screens/lora/lora_chat_ui.c) | `ui_lora_chat_close` |
| `SCREEN_GAMES_MENU` | [ui_games_menu_open](../../firmware_p4/components/Applications/ui/screens/games/games_menu_ui.c) | `ui_games_menu_close` |
| `SCREEN_APPS` | [ui_apps_open](../../firmware_p4/components/Applications/ui/screens/apps/apps_ui.c) | `ui_apps_close` |
| `SCREEN_SCRIPTS` | [ui_scripts_open](../../firmware_p4/components/Applications/ui/screens/dev/scripts_ui.c) | `ui_scripts_stop` |
| `SCREEN_GAME_SNAKE` | [ui_snake_open](../../firmware_p4/components/Applications/ui/screens/games/snake_ui.c) | `ui_snake_stop` |
| `SCREEN_GAME_BREAKOUT` | [ui_breakout_open](../../firmware_p4/components/Applications/ui/screens/games/breakout_ui.c) | `ui_breakout_stop` |
| `SCREEN_GAME_GB` | [ui_gb_open](../../firmware_p4/components/Applications/ui/screens/games/gb_ui.c) | `ui_gb_close` |
| `SCREEN_GAME_DOOM` | [ui_doom_real_open](../../firmware_p4/components/Applications/ui/screens/games/doom_real_ui.c) | None |
| `SCREEN_MUSE` | [ui_muse_open](../../firmware_p4/components/Applications/ui/screens/apps/muse_ui.c) | `ui_muse_stop` |
| `SCREEN_GROK_IDLE` | [ui_grok_idle_open](../../firmware_p4/components/Applications/ui/screens/apps/grok_idle_ui.c) | `ui_grok_idle_stop` |
| `SCREEN_OCTOBIT_STATUS` | [ui_octobit_status_open](../../firmware_p4/components/Applications/ui/screens/octobit/octobit_status_ui.c) | `ui_octobit_status_close` |
| `SCREEN_DEV_MENU` | [ui_dev_menu_open](../../firmware_p4/components/Applications/ui/screens/dev/dev_menu_ui.c) | None |
| `SCREEN_SUBGHZ_MENU` | [ui_subghz_menu_open](../../firmware_p4/components/Applications/ui/screens/subghz/subghz_menu_ui.c) | `ui_subghz_menu_stop` |
| `SCREEN_SUBGHZ_WATERFALL` | [ui_subghz_waterfall_open](../../firmware_p4/components/Applications/ui/screens/subghz/subghz_waterfall_ui.c) | `ui_subghz_waterfall_stop` |
| `SCREEN_SUBGHZ_SPECTRUM` | [ui_subghz_frequency_open](../../firmware_p4/components/Applications/ui/screens/subghz/subghz_frequency_ui.c) | `ui_subghz_frequency_stop` |
| `SCREEN_SUBGHZ_READ_CONTINUOUS` | [ui_subghz_receive_open](../../firmware_p4/components/Applications/ui/screens/subghz/subghz_receive_ui.c) | `ui_subghz_receive_stop` |
| `SCREEN_SUBGHZ_READ` | [ui_subghz_read_open](../../firmware_p4/components/Applications/ui/screens/subghz/subghz_read_ui.c) | `ui_subghz_read_stop` |
| `SCREEN_SUBGHZ_BRUTE` | [ui_subghz_brute_open](../../firmware_p4/components/Applications/ui/screens/subghz/subghz_brute_ui.c) | `ui_subghz_brute_stop` |
| `SCREEN_BLE_BEACON_SPAM` | [ui_beacon_spam_open](../../firmware_p4/components/Applications/ui/screens/bluetooth/ble_beacon_ui.c) | `ui_beacon_spam_stop` |
| `SCREEN_RFID_MENU` | [ui_rfid_menu_open](../../firmware_p4/components/Applications/ui/screens/rfid/rfid_menu_ui.c) | `ui_rfid_menu_stop` |
| `SCREEN_HID_MENU` | [hid_menu_ui_open](../../firmware_p4/components/Applications/ui/screens/hid/hid_menu_ui.c) | None (passive menu) |
| `SCREEN_BADUSB_MENU` | [ui_badusb_menu_open](../../firmware_p4/components/Applications/ui/screens/badusb/badusb_menu_ui.c) | None |
| `SCREEN_GPIO` | [ui_gpio_open](../../firmware_p4/components/Applications/ui/screens/gpio/gpio_ui.c) | `ui_gpio_close` |
| `SCREEN_FILES` | [ui_files_open](../../firmware_p4/components/Applications/ui/screens/files/files_ui.c) | `ui_files_close` |
| `SCREEN_WIFI_ATTACK_MENU` | [ui_wifi_attack_open](../../firmware_p4/components/Applications/ui/screens/wifi/wifi_attack_ui.c) | None |
| `SCREEN_WIFI_PACKETS_MENU` | [ui_wifi_packets_open](../../firmware_p4/components/Applications/ui/screens/wifi/wifi_packets_ui.c) | `ui_wifi_packets_close` |
| `SCREEN_WIFI_EVIL_TWIN` | [ui_wifi_evil_twin_open](../../firmware_p4/components/Applications/ui/screens/wifi/wifi_evil_twin_ui.c) | `ui_wifi_evil_twin_stop` |
| `SCREEN_COMPANION_PAIRING` | [ui_companion_pairing_open](../../firmware_p4/components/Applications/ui/screens/bluetooth/ble_companion_ui.c) | `ui_companion_pairing_stop` |
| `SCREEN_BLE_SPAM_SELECT` | [ui_ble_spam_select_open](../../firmware_p4/components/Applications/ui/screens/bluetooth/ble_spam_ui.c) | None |
| `SCREEN_BLE_SPAM` | [ui_ble_spam_open](../../firmware_p4/components/Applications/ui/screens/bluetooth/ble_spam_ui.c) | `ui_ble_spam_stop` |
| `SCREEN_DISPLAY_SETTINGS` | [ui_display_settings_open](../../firmware_p4/components/Applications/ui/screens/settings/display_settings_ui.c) | None |
| `SCREEN_INTERFACE_SETTINGS` | [ui_interface_settings_open](../../firmware_p4/components/Applications/ui/screens/settings/interface_settings_ui.c) | None |
| `SCREEN_SOUND_SETTINGS` | [ui_sound_settings_open](../../firmware_p4/components/Applications/ui/screens/settings/sound_settings_ui.c) | None |
| `SCREEN_DEEP_SLEEP` | [ui_deep_sleep_open](../../firmware_p4/components/Applications/ui/screens/settings/deep_sleep_ui.c) | `ui_deep_sleep_close` |
| `SCREEN_BATTERY_SETTINGS` | [ui_battery_settings_open](../../firmware_p4/components/Applications/ui/screens/settings/battery_settings_ui.c) | `ui_battery_settings_close` |
| `SCREEN_ABOUT_SETTINGS` | [ui_about_settings_open](../../firmware_p4/components/Applications/ui/screens/settings/about_settings_ui.c) | None |
| `SCREEN_STORAGE` | [ui_storage_settings_open](../../firmware_p4/components/Applications/ui/screens/settings/storage_settings_ui.c) | `ui_storage_settings_close` |
| `SCREEN_TIME` | [ui_time_open](../../firmware_p4/components/Applications/ui/screens/settings/time_settings_ui.c) | None |
| `SCREEN_THEME_SELECTOR` | [ui_theme_selector_open](../../firmware_p4/components/Applications/ui/screens/theme/theme_selector_ui.c) | None |
| `SCREEN_BLE_DETECT_MENU` | [ui_ble_detect_open](../../firmware_p4/components/Applications/ui/screens/bluetooth/ble_detect_ui.c) | None |
| `SCREEN_BLE_SNIFFER` | [ui_ble_sniffer_open](../../firmware_p4/components/Applications/ui/screens/bluetooth/ble_sniffer_ui.c) | `ui_ble_sniffer_stop` |
| `SCREEN_BLE_TRACKER` | [ui_ble_tracker_open](../../firmware_p4/components/Applications/ui/screens/bluetooth/ble_tracker_ui.c) | `ui_ble_tracker_stop` |
| `SCREEN_BLE_SKIMMER` | [ui_ble_skimmer_open](../../firmware_p4/components/Applications/ui/screens/bluetooth/ble_skimmer_ui.c) | `ui_ble_skimmer_stop` |
| `SCREEN_BLE_EXPOSURE` | [ui_ble_exposure_open](../../firmware_p4/components/Applications/ui/screens/bluetooth/ble_exposure_ui.c) | `ui_ble_exposure_stop` |
| `SCREEN_BLE_KEYBOARD` | [ui_ble_keyboard_open](../../firmware_p4/components/Applications/ui/screens/bluetooth/ble_keyboard_ui.c) | `ui_ble_keyboard_stop` |
| `SCREEN_BLE_FLOOD` | [ui_ble_flood_open](../../firmware_p4/components/Applications/ui/screens/bluetooth/ble_flood_ui.c) | `ui_ble_flood_stop` |
| `SCREEN_BLE_RADIO` | [ui_ble_radio_open](../../firmware_p4/components/Applications/ui/screens/bluetooth/ble_radio_ui.c) | None |
| `SCREEN_BLE_TRACK_DEVICE` | [ui_ble_track_device_open](../../firmware_p4/components/Applications/ui/screens/bluetooth/ble_track_device_ui.c) | `ui_ble_track_device_stop` |
| `SCREEN_BLE_SPAM_NAMES` | [ui_ble_spam_names_open](../../firmware_p4/components/Applications/ui/screens/bluetooth/ble_spam_names_ui.c) | None |
| `SCREEN_WIFI_PORT_SCAN` | [ui_wifi_port_scan_open](../../firmware_p4/components/Applications/ui/screens/wifi/wifi_port_scan_ui.c) | `ui_wifi_port_scan_close` |
| `SCREEN_WIFI_PROBE_MON` | [ui_wifi_probe_mon_open](../../firmware_p4/components/Applications/ui/screens/wifi/wifi_probe_mon_ui.c) | None |
| `SCREEN_WIFI_TARGET_CLIENTS` | [ui_wifi_target_clients_open](../../firmware_p4/components/Applications/ui/screens/wifi/wifi_target_clients_ui.c) | `wifi_live_scan_ui_close` |
| `SCREEN_WIFI_DEAUTH_DETECTOR` | [ui_wifi_deauth_detector_open](../../firmware_p4/components/Applications/ui/screens/wifi/wifi_deauth_detector_ui.c) | None |
| `SCREEN_WIFI_SIGNAL_LOCATOR` | [ui_wifi_signal_locator_open](../../firmware_p4/components/Applications/ui/screens/wifi/wifi_signal_locator_ui.c) | `ui_wifi_signal_locator_stop` |
| `SCREEN_NFC_SCAN` | [ui_nfc_scan_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_scan_ui.c) | `ui_nfc_scan_stop` |
| `SCREEN_SUBGHZ_SEND` | [ui_subghz_send_open](../../firmware_p4/components/Applications/ui/screens/subghz/subghz_send_ui.c) | `ui_subghz_send_stop` |
| `SCREEN_SYSTEM_UPDATE` | [ui_system_update_open](../../firmware_p4/components/Applications/ui/screens/settings/system_update_ui.c) | `ui_system_update_close` |
| `SCREEN_C5_STATUS` | [ui_c5_status_open](../../firmware_p4/components/Applications/ui/screens/settings/c5_status_ui.c) | None |
| `SCREEN_C5_CONSOLE` | [ui_c5_console_open](../../firmware_p4/components/Applications/ui/screens/settings/c5_console_ui.c) | `ui_c5_console_close` |
| `SCREEN_LED_CTRL` | [ui_led_ctrl_open](../../firmware_p4/components/Applications/ui/screens/settings/led_ctrl_ui.c) | None |
| `SCREEN_LORA_TRACEROUTE` | [ui_lora_traceroute_open](../../firmware_p4/components/Applications/ui/screens/lora/lora_traceroute_ui.c) | `ui_lora_traceroute_close` |
| `SCREEN_LORA_RNODE` | [ui_lora_rnode_open](../../firmware_p4/components/Applications/ui/screens/lora/lora_rnode_ui.c) | `ui_lora_rnode_close` |
| `SCREEN_LORA_MQTT` | [ui_lora_mqtt_open](../../firmware_p4/components/Applications/ui/screens/lora/lora_mqtt_ui.c) | `ui_lora_mqtt_close` |
| `SCREEN_DEV_CONSOLE` | [ui_dev_console_open](../../firmware_p4/components/Applications/ui/screens/dev/dev_console_ui.c) | `ui_dev_console_close` |
| `SCREEN_PC_MONITOR` | [pc_monitor_ui_open](../../firmware_p4/components/Applications/ui/screens/dev/pc_monitor_ui.c) | `pc_monitor_ui_stop` |
| `SCREEN_DEV_DIAG` | [ui_dev_diag_open](../../firmware_p4/components/Applications/ui/screens/dev/dev_diag_ui.c) | `ui_dev_diag_close` |
| `SCREEN_BOOT_MAP` | [ui_boot_map_open](../../firmware_p4/components/Applications/ui/screens/boot_report/boot_map_ui.c) | None |
| `SCREEN_CRASH_REPORT` | [ui_crash_report_open](../../firmware_p4/components/Applications/ui/screens/boot_report/crash_report_ui.c) | None |
| `SCREEN_NFC_BANKCARD` | [ui_nfc_bankcard_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_bankcard_ui.c) | `ui_nfc_bankcard_stop` |
| `SCREEN_NFC_DESFIRE` | [ui_nfc_desfire_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_desfire_ui.c) | `ui_nfc_protocol_lab_stop` |
| `SCREEN_NFC_ISO15693` | [ui_nfc_iso15693_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_iso15693_ui.c) | `ui_nfc_protocol_lab_stop` |
| `SCREEN_NFC_ULTRALIGHT` | [ui_nfc_ultralight_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_ultralight_ui.c) | `ui_nfc_protocol_lab_stop` |
| `SCREEN_NFC_NDEF` | [ui_nfc_ndef_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_ndef_ui.c) | `ui_nfc_protocol_lab_stop` |
| `SCREEN_NFC_PLUS` | [ui_nfc_plus_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_protocol_lab_ui.c) | `ui_nfc_protocol_lab_stop` |
| `SCREEN_NFC_ST25TB` | [ui_nfc_st25tb_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_protocol_lab_ui.c) | `ui_nfc_protocol_lab_stop` |
| `SCREEN_NFC_SLIX` | [ui_nfc_slix_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_protocol_lab_ui.c) | `ui_nfc_protocol_lab_stop` |
| `SCREEN_NFC_TEXKOM_EMULATE` | [ui_nfc_texkom_emulate_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_protocol_lab_ui.c) | `ui_nfc_protocol_lab_stop` |
| `SCREEN_NFC_V_EMULATE` | [ui_nfc_v_emulate_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_protocol_lab_ui.c) | `ui_nfc_protocol_lab_stop` |
| `SCREEN_NFC_TEXKOM` | [ui_nfc_texkom_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_protocol_lab_ui.c) | `ui_nfc_protocol_lab_stop` |
| `SCREEN_NFC_NTAG4XX` | [ui_nfc_ntag4xx_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_protocol_lab_ui.c) | `ui_nfc_protocol_lab_stop` |
| `SCREEN_NFC_ARCHIVE` | [ui_nfc_archive_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_protocol_lab_ui.c) | `ui_nfc_protocol_lab_stop` |
| `SCREEN_NFC_FELICA` | [ui_nfc_felica_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_felica_ui.c) | `ui_nfc_protocol_lab_stop` |
| `SCREEN_NFC_P2P` | [ui_nfc_p2p_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_p2p_ui.c) | `ui_nfc_p2p_stop` |
| `SCREEN_NFC_KEYDICT` | [ui_nfc_keydict_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_keydict_ui.c) | None |
| `SCREEN_NFC_APDU` | [ui_nfc_apdu_open](../../firmware_p4/components/Applications/ui/screens/nfc/nfc_apdu_ui.c) | `ui_nfc_apdu_stop` |
| `SCREEN_SUBGHZ_CONFIG` | [ui_subghz_config_open](../../firmware_p4/components/Applications/ui/screens/subghz/subghz_config_ui.c) | None |
| `SCREEN_IR_RAW` | [ui_ir_raw_open](../../firmware_p4/components/Applications/ui/screens/infrared/ir_raw_ui.c) | None |
| `SCREEN_LORA_CHANNELS` | [ui_lora_channels_open](../../firmware_p4/components/Applications/ui/screens/lora/lora_channels_ui.c) | None |
| `SCREEN_LORA_POSITION` | [ui_lora_position_open](../../firmware_p4/components/Applications/ui/screens/lora/lora_position_ui.c) | None |
| `SCREEN_LORA_TELEMETRY` | [ui_lora_telemetry_open](../../firmware_p4/components/Applications/ui/screens/lora/lora_telemetry_ui.c) | `ui_lora_telemetry_close` |
| `SCREEN_LORA_SECURE_DM` | [ui_lora_securedm_open](../../firmware_p4/components/Applications/ui/screens/lora/lora_securedm_ui.c) | `ui_lora_securedm_close` |
| `SCREEN_WIFI_HANDSHAKE` | [ui_wifi_handshake_open](../../firmware_p4/components/Applications/ui/screens/wifi/wifi_handshake_ui.c) | `ui_wifi_handshake_stop` |
| `SCREEN_WIFI_ETHERNET` | [ui_wifi_ethernet_open](../../firmware_p4/components/Applications/ui/screens/wifi/wifi_ethernet_ui.c) | `ui_wifi_ethernet_stop` |
| `SCREEN_WIFI_HOTSPOT` | [ui_wifi_hotspot_open](../../firmware_p4/components/Applications/ui/screens/wifi/wifi_hotspot_ui.c) | `ui_wifi_hotspot_stop` |
| `SCREEN_IMU_MONITOR` | [ui_imu_monitor_open](../../firmware_p4/components/Applications/ui/screens/imu/imu_monitor_ui.c) | `ui_imu_monitor_stop` |
| `SCREEN_SD_HEALTH` | [ui_sd_health_open](../../firmware_p4/components/Applications/ui/screens/settings/sd_health_ui.c) | `ui_sd_health_close` |
| `SCREEN_USB_MOUSE` | [ui_usb_mouse_open](../../firmware_p4/components/Applications/ui/screens/badusb/usb_mouse_ui.c) | `ui_usb_mouse_stop` |

## Capture workflows

NFC Read uses the approach/return loop derived from the supplied video while the actual NFC manager
searches. The native GIF is 160x148, 12 fps, 48 palette entries, 171,553 bytes; only empty
source margins were cropped. The first 1.5 seconds play forward/backward in a
three-second loop; the success phase belongs to the actual card event. The outside background is transparent; closed dark
details in the device remain opaque. Full-canvas frames and disposal mode 2 clear
the previous silhouette without trails. ARGB8888 preserves alpha while drawing,
at its native 160x148 size (scaled down only if the body is smaller). The asset is loaded once off the LVGL task into
checked PSRAM. The flash-reading task uses an internal stack because flash I/O
disables the cache temporarily. The existing field illustration is a missing/failed-asset
fallback. All GIF timers stop on success, error and exit, before block transactions
on the shared display/NFC SPI bus. A real card-found event alone shows a green
identification check for 700 ms, then the card information for 1,400 ms and actions.
This confirms identification, not that every protected block has been read.
Retry/timeout never produces success. Opening NFC Read starts a new scan.
The GIF and its notice are added to the assets LittleFS partition through a guarded
update that verifies the installed local image and preserves every existing file;
an application-only flash cannot install this asset.

IR capture Save and Sub-GHz capture Save now open the shared filename editor,
with a suggested stem and an explicit extension hint. BACK cancels the name;
Sub-GHz's existing automatic capture file remains on SD until a successful rename.
Name conflicts are reported without replacing an existing destination. Missing
Sub-GHz capture files no longer produce a false Saved confirmation. RFID read and
manual-entry saves now persist in `/sdcard/rfid` through the shared worker.
Read and load results return to their originating selection. Opening a
`.rfid` file at or below `/sdcard/rfid` through Files loads it for review.
In the same directory tree, `.raw` opens read-only analysis. Files under
[`/sdcard/lfrfid`](../rfid/README.md#archive-on-microsd) open record
metadata or RAW statistics only. On a format or size failure, Left or File
info requests metadata in the same directory tree. For a paired RAW analysis
it opens the part identified by the worker.
Continue shows the report. Back from review, report, failed admission or cancellation
returns to Files. A completed deletion also returns there. The folder match
respects the mount name and ignores the case
of the FatFS library directory. Files checks for truncation before dispatching
records or descending into folders. A new RFID menu entry clears this origin.
Normal entry checks the library root once without using the antenna. Opening
from Files skips this check so the selected operation can acquire the worker. The built-in library
uses the first row and Back to request a parent listing. A failed scan keeps
the confirmed folder and page. Return to RFID exits a missing folder.
A child starts at page one. A successful return restores the parent page
and focuses the child by name when still present. Find in library opens
the filename keyboard on a populated page. Confirm an exact name to focus
a visible file or folder. Only a second activation opens it. Save, Rename,
Edit and a verified write of a saved record use this lookup automatically
on timed return or Back from success. On failure, return to the previous list or Refresh if a mutation
invalidated it. A successful file load
opens Record directly. In the saved details report, OK or a tap opens the
data popup. Dismiss it to resume the report. Back returns to Record.
On load failure in the built-in library, OK returns
to the list and Back selects Saved files in the RFID menu. For format and size
errors, Left opens File info. Edit also offers this action when the selected
protocol differs from the stored Key type. Name style on
Record changes the suggestion for Save. Delete starts on Cancel and shows
up to seven bytes already in the editor.
In Read or Add manually the first row opens the catalog. Opening it focuses
the current protocol. Left/Right or the last row changes pages. Back cancels.
The direct Left/Right shortcuts in the editor also ask before clearing
entered data. On the prompt Keep preserves the selection and bytes. A switch
to the RFID home menu clears the completed ticket, file name and record.
Read starts again in Automatic. On the Read activity card, Up and taps
browse toward earlier events and Down toward later events. Moving past
the retained range restores status. OK and Back retain their actions.
Add manually remembers the last protocol.
Extra actions offers passive Detect external field, Tune carrier, fixed
ASK/PSK reading, signal reports, Analyze RAW file and Read EM4305 config.
The RAW browser uses its own filter for browsing and Find in library.
Continue opens the completed file report. **Analyze ASK + PSK** on the
individual report checks the matching pair. Continue then displays both
sections. Back restores the selected row, ascends one folder at a time and
returns from the root to Analyze RAW file in Extra actions.
Search library in Extra actions opens the filename keyboard. Results
show file and parent folder. File actions opens information, locates
the selected file in its record or RAW browser or starts RAW analysis. Back from the
results returns to Extra actions.
Browse archive starts with all matching files in `/sdcard/lfrfid`.
New search and the page controls stay inside the archive. A result opens
its report choices. Back returns to the result and then Extra actions.
Right or holding a library file in either browser opens File actions. Back
returns from the file report to actions, then to the selected row.
Extra actions > New folder accepts a relative path. File actions > Move
to folder opens the destination keyboard. Rename file preloads the
basename including its extension. Delete file goes directly to review.
Each review starts on Cancel. Back returns to File actions. The last
row confirms the change. When selected, the new name or destination
folder, or the name being deleted, remains visible above it.
A confirmed change refreshes the original browser or returns from a
search or favorite to Extra actions. A lost result invalidates the old list.
Add to favorites and Extra actions > Favorites both open the list for
the installed card. Reordering follows the selected path across pages.
Removing a shortcut leaves its file intact. Back from the list returns
to Extra actions.
The tuning editor
starts idle. Divider Q8 and High ticks edit the target in discrete steps.
The estimate rows are read-only. Back before Start returns to Extra actions. During tuning Back
requests Stop and waits for cleanup. Timer Hz and Timer duty show the last
completed LEDC sample and do not change the target when selected.
Continue after success opens the report.
Back from the report restores the editor. The
configuration query waits for a user action. Memory plan opens from Add
manually with only a protocol selected or directly from RFID record.
Continue on a successful job opens the report. Back restores the selection in
Add manually, RFID record or Extra actions and keeps the editor contents.
A successful read opens a summary after cleanup. More, OK and Right lead
to the record. Retry and Left offer the original selector, including a fixed
ASK or PSK selection. Back from an unsaved read's actions restores the
summary without starting a job. The original read counts survive a separate
details job and local edits. Back from this summary and Read again ask before
discarding an unsaved reading. Keep returns to the same summary or record.
A refused retry leaves the result intact. Discard on exit returns to the
RFID menu and retires the ticket. Timeout and cancellation offer Continue with the final activity counts.
Edit and Delete request confirmation with the saved path and protocol.
A missing label prevents submission. Rename and confirmed edits retain
the previous name or data on failure. An occupied destination offers Edit name on OK or touch
with the previous input intact. Back returns to the record. No request is
repeated until the edited name is submitted. Write target selection returns to the record. Back during an active job requests cancellation and
keeps the activity visible through cleanup. On a completed file listing, Back
and Continue both show the confirmed page. Failure keeps the previous cursor.
A failed refresh of an empty page shows Library unavailable on page one.
OK tries again. On a later page, Page unavailable retains Previous page and
Refresh. A successful empty result restores the normal empty message.
After a successful save, edit, rename or delete, Back or a 1.5-second
timeout opens the library, or Files for an external entry. Opening the
library restores focus to Saved on the next return to the RFID menu. A verified write
uses that destination for saved records and record review for unsaved ones.
Before timeout OK returns to review after file changes, to the library
after deletion or to target selection after a verified write. The automatic
refresh returns directly to the confirmed list, including the previous page
after removing the last entry on a later page. Errors and cancellations keep
the activity open. Closing the screen discards the pending return. Touch selects
the same saved row as OK. A stale list after a rename offers a fresh lookup.
OK retries from the empty state. Back from manual review preserves edits
without carrying an old file association. A new manual entry starts empty. See
[native RFID navigation](../rfid/README.md#native-navigation).
NFC identification already uses the contextual name editor and retains its own
storage semantics. No folder chooser is introduced.

Diagnostics uses two columns in landscape and a bounded body above the footer;
its timer now has a central close hook and a guarded DELETE fallback. Chip labels
the die temperature explicitly. Offline LoRa telemetry retains the scroll hint.

Run test_keyboard_ui.py, then test_ux_flows.py with the same host build directory:
the latter exercises naming callbacks, actual temporary-file
renames/collisions, and the Diagnostics layout with the pinned LVGL library in both
orientations. Diagnostics timer re-entry and stale-root deletion are covered.
