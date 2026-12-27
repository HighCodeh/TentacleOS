#!/bin/bash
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

# Host LVGL fixtures; no device is accessed.
set -euo pipefail
repo="$(cd "$(dirname "$0")/../.." && pwd)"
source "$repo/tools/highboy/test_colors.sh"
if [ "$#" -eq 0 ] || [ "${1:-}" = '--renders' ]; then
  exec python3 "$repo/tools/highboy/ui_test_workspace.py" "$@" -- bash "$0" '{workspace}'
fi
if [ "$#" -gt 1 ] || [ -z "${1:-}" ] || [[ "$1" = -* ]]; then
  echo 'Usage: test_ui.command [--renders NEW-DIRECTORY | retained-host-build-directory]' >&2
  exit 2
fi
source "$repo/tools/highboy/test_workspace.sh"
test_workspace_enter "$0" "$@"
if [ ! -f "$repo/firmware_p4/managed_components/lvgl__lvgl/CMakeLists.txt" ]; then
  echo 'Build P4 first to resolve its pinned LVGL dependency.' >&2
  exit 2
fi
ui_test_dir="$1"
mkdir -p "$ui_test_dir"
failures=0
failed_groups=()
run_test() {
  test_print info '\nRUN: %s\n' "$*"
  if "$@"; then
    test_print pass 'PASS group: %s\n' "$*"
  else
    local status=$?
    test_print fail 'FAILED UI test: %s (exit=%s)\n' "$*" "$status" >&2
    failed_groups+=("$* (exit=$status)")
    failures=$((failures + 1))
  fi
}
run_test python3 "$repo/tools/highboy/tests/test_keyboard_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_ui_components.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_control_allocation_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_menu_allocation_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_chrome_allocation_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_gb_library_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_game_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_wav_player_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_time_settings_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_rfid_native_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_authentication_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_octobit_lifecycle_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_gatt_lifecycle_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_gpio_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_c5_status_lifecycle_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_files_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_text_viewer_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_ir_controls_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_ir_burst_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_ir_send_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_waves_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_ble_mouse_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_ble_keyboard_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_ble_scan_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_lora_lifecycle_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_lora_radio_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_lora_trace_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_lora_securedm_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_lora_telemetry_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_system_update_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_list_empty_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_sd_health_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_lora_connect_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_wifi_client_map_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_wifi_capture_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_wifi_portal_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_safe_mode_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_connect_bt_lifecycle_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_apps_lifecycle_ui.py" "$ui_test_dir"
run_test cmake -S "$repo/quartermaster/sim" -B "$ui_test_dir/quartermaster" -DCMAKE_BUILD_TYPE=Debug -DQM_BUILD_SIMULATOR=OFF -DQM_LVGL_DIR="$repo/firmware_p4/managed_components/lvgl__lvgl"
run_test cmake --build "$ui_test_dir/quartermaster" --parallel 2
run_test ctest --test-dir "$ui_test_dir/quartermaster" --output-on-failure --timeout 30
run_test python3 "$repo/tools/highboy/tests/test_image_viewer_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_usb_storage_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_ble_operation_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_ble_sniffer_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_script_output_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_console_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_carousel_geometry_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_wardrive_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_muse_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_ble_detector_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_nfc_write_lifecycle_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_nfc_apdu_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_speaker_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_micrec_layout_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_ux_flows.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_saved_capture_flows.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_home_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_hid_navigation_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/ota/test_update_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_dropdown_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_battery_layout.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_settings_navigation_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_nfc_guidance_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_nfc_read_flow_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_subghz_presets_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_subghz_send_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_subghz_single_read_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_subghz_read_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_subghz_brute_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/frequency_analyzer/test_waterfall_ui.py" --host-build "$ui_test_dir" --output "$ui_test_dir/waterfall"
run_test python3 "$repo/tools/frequency_analyzer/test_ui.py" --host-build "$ui_test_dir" --output "$ui_test_dir/frequency-analyzer"
run_test python3 "$repo/tools/highboy/tests/test_connection_settings_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_connections_lifecycle_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_wifi_saved_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_port_scanner_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_psk_qr_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_wifi_live_scan_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_esp_scan_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_packet_view_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_wifi_signal_locator_ui.py" "$ui_test_dir" "$ui_test_dir/locator"
run_test python3 "$repo/tools/highboy/tests/test_lora_nodes_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_lora_configs_ui.py" "$ui_test_dir"
run_test python3 "$repo/tools/highboy/tests/test_lora_notifications_ui.py" "$ui_test_dir"
printf 'UI host output: %s\n' "$ui_test_dir"

run_test python3 "$repo/tools/wallpaper/test_png.py" "$ui_test_dir"
if [ "$failures" -ne 0 ]; then
  printf "Failed groups:\n" >&2
  printf "  %s\n" "${failed_groups[@]}" >&2
  printf '%s UI test group(s) failed.\n' "$failures" >&2
  exit 1
fi
