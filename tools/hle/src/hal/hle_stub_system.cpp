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

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <arpa/inet.h>

extern "C" {
#include "esp_err.h"
#include "esp_log.h"
#include "esp_netif.h"
}

extern "C" {

esp_err_t ota_post_boot_check(void) { return ESP_OK; }
esp_err_t console_service_init(void) { return ESP_OK; }
esp_err_t esp_netif_str_to_ip4(const char *text, esp_ip4_addr_t *out) {
    if (text == nullptr || out == nullptr) return ESP_ERR_INVALID_ARG;
    return inet_pton(AF_INET, text, &out->addr) == 1 ? ESP_OK : ESP_FAIL;
}

// Companion USB/BLE transports need TinyUSB and C5 GATT. Keep the pairing UI
// available while reporting that no physical companion transport exists in HLE.
esp_err_t host_link_state_init(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t host_link_stream_init(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t host_link_init(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t host_link_cdc_init(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t host_link_log_init(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t host_link_c5log_init(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t host_link_ble_init(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t host_link_ble_start(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t host_link_ble_stop(void) { return ESP_ERR_NOT_SUPPORTED; }
bool host_link_ble_is_connected(void) { return false; }
bool host_link_ble_is_active(void) { return false; }
esp_err_t host_link_sec_get_psk_hex(char *out, size_t out_cap) {
    if (out != nullptr && out_cap > 0) {
        out[0] = '\0';
    }
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t c5_flasher_init(void) { return ESP_ERR_NOT_SUPPORTED; }
void c5_flasher_enter_bootloader(void) {}
void c5_flasher_reset_normal(void) {}
esp_err_t c5_flasher_update(const uint8_t *bin_data, uint32_t bin_size) {
    (void)bin_data; (void)bin_size;
    return ESP_ERR_NOT_SUPPORTED;
}


esp_err_t bad_usb_init(void) { return ESP_OK; }
esp_err_t bad_usb_deinit(void) { return ESP_OK; }
void bad_usb_wait_for_connection(void) {}
void ducky_set_layout(int layout) { (void)layout; }
void ducky_set_progress_callback(void (*cb)(int, int)) { (void)cb; }
void ducky_abort(void) {}
esp_err_t ducky_run_from_assets(const char *path) { (void)path; return ESP_OK; }

esp_err_t ledc_timer_config(const void *cfg) { (void)cfg; return ESP_OK; }
esp_err_t ledc_channel_config(const void *cfg) { (void)cfg; return ESP_OK; }
esp_err_t ledc_set_duty(int mode, int chan, int duty) { (void)mode; (void)chan; (void)duty; return ESP_OK; }
esp_err_t ledc_update_duty(int mode, int chan) { (void)mode; (void)chan; return ESP_OK; }
esp_err_t ledc_stop(int mode, int chan, uint32_t idle_level) {
    (void)mode; (void)chan; (void)idle_level;
    return ESP_OK;
}

esp_err_t esp_register_shutdown_handler(void (*handler)(void)) { (void)handler; return ESP_OK; }
esp_err_t esp_console_cmd_register(const void *cmd) { (void)cmd; return ESP_OK; }
esp_err_t esp_console_cmd_deregister(const char *cmd_name) { (void)cmd_name; return ESP_OK; }
bool esp_littlefs_mounted(const char *partition_label) { (void)partition_label; return true; }
static constexpr uint8_t HLE_BASE_MAC[6] = {0x02, 0x48, 0x4C, 0x45, 0x00, 0x01};
esp_err_t esp_efuse_mac_get_default(uint8_t *mac) {
    if (mac == nullptr) return ESP_ERR_INVALID_ARG;
    memcpy(mac, HLE_BASE_MAC, sizeof(HLE_BASE_MAC));
    return ESP_OK;
}

const char *esp_err_to_name(int err) {
    switch (err) {
    case ESP_OK: return "ESP_OK";
    case ESP_FAIL: return "ESP_FAIL";
    case ESP_ERR_NO_MEM: return "ESP_ERR_NO_MEM";
    case ESP_ERR_INVALID_ARG: return "ESP_ERR_INVALID_ARG";
    case ESP_ERR_INVALID_STATE: return "ESP_ERR_INVALID_STATE";
    case ESP_ERR_INVALID_SIZE: return "ESP_ERR_INVALID_SIZE";
    case ESP_ERR_NOT_FOUND: return "ESP_ERR_NOT_FOUND";
    case ESP_ERR_NOT_SUPPORTED: return "ESP_ERR_NOT_SUPPORTED";
    case ESP_ERR_TIMEOUT: return "ESP_ERR_TIMEOUT";
    case ESP_ERR_INVALID_RESPONSE: return "ESP_ERR_INVALID_RESPONSE";
    case ESP_ERR_INVALID_CRC: return "ESP_ERR_INVALID_CRC";
    case ESP_ERR_INVALID_VERSION: return "ESP_ERR_INVALID_VERSION";
    case ESP_ERR_INVALID_MAC: return "ESP_ERR_INVALID_MAC";
    case ESP_ERR_NOT_FINISHED: return "ESP_ERR_NOT_FINISHED";
    case ESP_ERR_NOT_ALLOWED: return "ESP_ERR_NOT_ALLOWED";
    case ESP_ERR_NVS_NOT_INITIALIZED: return "ESP_ERR_NVS_NOT_INITIALIZED";
    case ESP_ERR_NVS_NOT_FOUND: return "ESP_ERR_NVS_NOT_FOUND";
    case ESP_ERR_NVS_TYPE_MISMATCH: return "ESP_ERR_NVS_TYPE_MISMATCH";
    case ESP_ERR_NVS_READ_ONLY: return "ESP_ERR_NVS_READ_ONLY";
    case ESP_ERR_NVS_INVALID_NAME: return "ESP_ERR_NVS_INVALID_NAME";
    case ESP_ERR_NVS_INVALID_HANDLE: return "ESP_ERR_NVS_INVALID_HANDLE";
    case ESP_ERR_NVS_INVALID_LENGTH: return "ESP_ERR_NVS_INVALID_LENGTH";
    case ESP_ERR_NVS_NO_FREE_PAGES: return "ESP_ERR_NVS_NO_FREE_PAGES";
    case ESP_ERR_NVS_NEW_VERSION_FOUND: return "ESP_ERR_NVS_NEW_VERSION_FOUND";
    default: return "ESP_ERR_UNKNOWN";
    }
}
uint32_t esp_get_free_heap_size(void) { return 8 * 1024 * 1024; }
void spi_bus_free(int host) { (void)host; }
esp_err_t esp_littlefs_info(const char *label, size_t *total, size_t *used) {
    if (total) *total = 4 * 1024 * 1024;
    if (used) *used = 0;
    return ESP_OK;
}

void _esp_error_check_failed(int rc, const char *file, int line, const char *func, const char *expr) {
    if (rc != 0) {
        fprintf(stderr, "E [%s:%d] %s(): ESP_ERROR_CHECK failed: %s (err=0x%x)\n", file, line, func, expr, rc);
        exit(1);
    }
}

} // extern "C"
