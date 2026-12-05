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

#include "console_service.h"
#include <string.h>
#include "esp_console.h"
#include "esp_log.h"
#include "wardrive.h"
#include "usb_gps.h"
#include "ui_manager.h"
static const char *TAG = "WARDRIVE_CLI";
static int command(int argc, char **argv) {
  if (argc == 2 && !strcmp(argv[1], "open")) {
    ui_switch_screen(SCREEN_WARDRIVE);
    return 0;
  }
  if ((argc == 2 || argc == 3) && !strcmp(argv[1], "start")) {
    if (argc == 3 && strcmp(argv[2], "usb") && strcmp(argv[2], "uart"))
      return 1;
    wardrive_gps_source_t source =
        argc == 3 && !strcmp(argv[2], "usb") ? WARDRIVE_GPS_USB : WARDRIVE_GPS_UART;
    esp_err_t err = wardrive_start_with_gps(0, source);
    ESP_LOGI(
        TAG, "start GPS=%s: %s", source == WARDRIVE_GPS_USB ? "USB" : "UART", esp_err_to_name(err));
    return err == ESP_OK ? 0 : 1;
  }
  if (argc == 2 && !strcmp(argv[1], "stop")) {
    wardrive_stop();
    return 0;
  }
  if (argc == 2 && !strcmp(argv[1], "pause")) {
    wardrive_pause(true);
    return 0;
  }
  if (argc == 2 && !strcmp(argv[1], "resume")) {
    wardrive_pause(false);
    return 0;
  }
  if (argc > 2 || (argc == 2 && strcmp(argv[1], "status")))
    return 1;
  wardrive_status_t status;
  wardrive_get_status(&status);
  ESP_LOGI(TAG,
           "running=%u cycles=%lu saved=%lu located=%lu buffered=%lu fix=%u gps_bytes=%lu error=%s "
           "path=%s",
           status.running,
           (unsigned long)status.cycles,
           (unsigned long)status.saved,
           (unsigned long)status.located,
           (unsigned long)status.buffered,
           status.has_fix,
           (unsigned long)status.gps_bytes,
           esp_err_to_name(status.radio_error),
           status.path);
  ESP_LOGI(
      TAG,
      "WiFi: paused=%u scanning=%u unique=%lu observations=%lu scan_errors=%lu storage_errors=%lu",
      status.paused,
      status.scanning,
      (unsigned long)status.unique,
      (unsigned long)status.observations,
      (unsigned long)status.scan_errors,
      (unsigned long)status.storage_errors);
  ESP_LOGI(TAG,
           "source=%s online=%u fix=%u sats=%u visible=%u gps_error=%s usb_state=%u lost=%lu %s",
           status.gps_source == WARDRIVE_GPS_USB ? "USB" : "UART",
           status.gps_online,
           status.has_fix,
           status.satellites,
           status.visible,
           esp_err_to_name(status.gps_error),
           status.usb.state,
           (unsigned long)status.usb.dropped,
           status.usb.detail);
  if (status.gps_source == WARDRIVE_GPS_USB) {
    usb_gps_status_t usb;
    usb_gps_get_status(&usb);
    ESP_LOGI(
        TAG,
        "USB trace: seen=%lu ublox=%lu opened=%lu packets=%lu bytes=%lu last=%04x:%04x open=%s",
        (unsigned long)usb.devices_seen,
        (unsigned long)usb.receivers_seen,
        (unsigned long)usb.opens,
        (unsigned long)usb.packets,
        (unsigned long)usb.bytes,
        usb.vid,
        usb.pid,
        esp_err_to_name(usb.open_error));
    ESP_LOGI(TAG,
             "USB last check: attached=%u powered=%u native_route=%u generation=%lu",
             status.usb.attached,
             status.usb.powered,
             status.usb.native_route,
             (unsigned long)status.usb.generation);
  }
  if (status.has_fix)
    ESP_LOGI(TAG,
             "position=%.6f,%.6f HDOP=%.1f speed=%.1f km/h",
             status.fix.latitude,
             status.fix.longitude,
             status.fix.hdop,
             status.fix.speed_kmh);
  return 0;
}
void register_wardrive_commands(void) {
  const esp_console_cmd_t cmd = {.command = "wardrive",
                                 .help = "open | start [usb|uart] | stop | pause | resume | status",
                                 .func = command};
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_console_cmd_register(&cmd));
}
