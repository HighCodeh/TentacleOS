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

// Services whose hardware or crypto backend is absent in HLE: report unavailable, never success.
#include "auth_crypto.h"
#include "auth_service.h"
#include "board_pins.h"
#include "c5_update.h"
#include "companion_session.h"
#include "firmware_crypto.h"
#include "lf_rfid.h"
#include "lf_rfid_rmt.h"
#include "mf_classic_emu.h"
#include "mf_desfire.h"
#include "mf_ultralight.h"
#include "mic_recording_buffer.h"
#include "mic_recording_capture.h"
#include "mic_recording_playback.h"
#include "mic_recording_store.h"
#include "nfc_crypto.h"
#include "ota_migration.h"
#include "ota_online.h"
#include "sdr_spectrum.h"
#include "spectrum_ui.h"
#include "t2t_emu.h"
#include "tusb_desc.h"
#include "usb_app_host.h"
#include "wifi_evil_twin_ui.h"
#include "wifi_live_scan_ui.h"
#include "wifi_packets_ui.h"
#include "wifi_signal_locator_ui.h"

void auth_crypto_wipe(void *data, size_t size) {
    firmware_crypto_wipe(data, size);
}
esp_err_t auth_service_close(uint32_t ticket) {
    (void)ticket;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t auth_service_confirm(uint32_t ticket, uint32_t presence_ticket, bool is_allow) {
    (void)ticket;
    (void)presence_ticket;
    (void)is_allow;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t auth_service_open(auth_service_owner_t owner, const char *password, bool is_create, uint32_t *out_ticket) {
    (void)owner;
    (void)password;
    (void)is_create;
    if (out_ticket != NULL) *out_ticket = (uint32_t){0};
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t auth_service_peek(uint32_t ticket, auth_service_snapshot_t *out_snapshot) {
    (void)ticket;
    if (out_snapshot != NULL) *out_snapshot = (auth_service_snapshot_t){0};
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t auth_service_snapshot(uint32_t ticket, auth_service_snapshot_t *out_snapshot) {
    (void)ticket;
    if (out_snapshot != NULL) *out_snapshot = (auth_service_snapshot_t){0};
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t auth_service_submit(uint32_t ticket, auth_service_op_t operation, uint32_t id, const char *text) {
    (void)ticket;
    (void)operation;
    (void)id;
    (void)text;
    return ESP_ERR_NOT_SUPPORTED;
}
uint32_t auth_service_ticket(void) {
    return 0;
}
esp_err_t board_pins_cancel_sleep(void) {
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t board_pins_hold_c5_controls(void) {
    return ESP_ERR_NOT_SUPPORTED;
}
void board_pins_note_c5_sleep(bool may_sleep) {
    (void)may_sleep;
}
esp_err_t board_pins_prepare_light_sleep(void) {
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t board_pins_prepare_sleep(void) {
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t board_pins_wake_c5(void) {
    return ESP_ERR_NOT_SUPPORTED;
}
bool busb_host_claim(void) {
    return false;
}
void busb_host_release(void) {}
bool busb_msc_is_exposed(void) {
    return false;
}
void c5_update_get(c5_update_snapshot_t *out_snapshot) {
    if (out_snapshot != NULL) *out_snapshot = (c5_update_snapshot_t){0};
}
esp_err_t c5_update_start(uint32_t *out_generation) {
    if (out_generation != NULL) *out_generation = (uint32_t){0};
    return ESP_ERR_NOT_SUPPORTED;
}
void companion_session_get(companion_session_snapshot_t *out_snapshot) {
    if (out_snapshot != NULL) *out_snapshot = (companion_session_snapshot_t){0};
}
bool companion_session_is_exclusive(void) {
    return false;
}
esp_err_t companion_session_start(companion_transport_t transport) {
    (void)transport;
    return ESP_ERR_NOT_SUPPORTED;
}
void companion_session_stop(void) {}
companion_c5_action_t companion_session_take_c5_request(void) {
    return 0;
}
bool companion_session_take_deep_sleep_request(void) {
    return false;
}
bool companion_session_take_power_off_request(void) {
    return false;
}
esp_err_t lf_rfid_check_idle_outputs(lf_rfid_idle_levels_t *out_levels) {
    if (out_levels != NULL) *out_levels = (lf_rfid_idle_levels_t){0};
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t lf_rfid_field_pause(void) {
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t lf_rfid_field_resume(uint32_t frequency_hz, uint16_t duty_permille) {
    (void)frequency_hz;
    (void)duty_permille;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t lf_rfid_field_stop_checked(void) {
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t lf_rfid_rmt_close(void) {
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t lf_rfid_rmt_open(lf_rfid_rmt_mode_t mode) {
    (void)mode;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t lf_rfid_rmt_receive_read(lf_rfid_rmt_pulse_t *out_pulses, size_t capacity, size_t *out_count, bool *out_complete) {
    (void)capacity;
    if (out_pulses != NULL) *out_pulses = (lf_rfid_rmt_pulse_t){0};
    if (out_count != NULL) *out_count = (size_t){0};
    if (out_complete != NULL) *out_complete = (bool){0};
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t lf_rfid_rmt_receive_start(void) {
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t lf_rfid_rmt_transmit(const lf_rfid_rmt_pulse_t *pulses, size_t count) {
    (void)pulses;
    (void)count;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t lf_rfid_rmt_transmit_status(bool *out_done) {
    if (out_done != NULL) *out_done = (bool){0};
    return ESP_ERR_NOT_SUPPORTED;
}
hb_nfc_err_t mf_desfire_get_version(mf_desfire_session_t *session, mf_desfire_version_t *out) {
    (void)session;
    if (out != NULL) *out = (mf_desfire_version_t){0};
    return HB_NFC_ERR_INTERNAL;
}
hb_nfc_err_t mf_desfire_poller_init(const nfc_iso14443a_data_t *card, mf_desfire_session_t *session) {
    (void)card;
    (void)session;
    return HB_NFC_ERR_INTERNAL;
}
hb_nfc_err_t mf_desfire_select_application(mf_desfire_session_t *session, const mf_desfire_aid_t *aid) {
    (void)session;
    (void)aid;
    return HB_NFC_ERR_INTERNAL;
}
hb_nfc_err_t mf_desfire_transceive_native(mf_desfire_session_t *session, uint8_t cmd, const uint8_t *data, size_t data_len, uint8_t *out, size_t out_max, size_t *out_len, uint16_t *sw) {
    (void)session;
    (void)cmd;
    (void)data;
    (void)data_len;
    (void)out_max;
    (void)sw;
    if (out != NULL) *out = (uint8_t){0};
    if (out_len != NULL) *out_len = (size_t){0};
    return HB_NFC_ERR_INTERNAL;
}
esp_err_t mful_aes_auth(t2t_aes_session_t *session, const uint8_t *key, uint8_t key_number, bool secure) {
    (void)session;
    (void)key;
    (void)key_number;
    (void)secure;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t mful_aes_read_card(t2t_aes_session_t *session, const uint8_t version[8], nfc_t2t_file_t *out_card) {
    (void)session;
    (void)version;
    if (out_card != NULL) *out_card = (nfc_t2t_file_t){0};
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t mful_aes_write_page(t2t_aes_session_t *session, uint8_t page, const uint8_t data[4]) {
    (void)session;
    (void)page;
    (void)data;
    return ESP_ERR_NOT_SUPPORTED;
}
int mful_get_version(uint8_t out[8]) {
    (void)out;
    return 0;
}
uint16_t mful_i2c_pages(const uint8_t version[8]) {
    (void)version;
    return 0;
}
bool mful_is_aes(const uint8_t version[8]) {
    (void)version;
    return false;
}
int mful_pwd_auth(const uint8_t pwd[4], uint8_t pack[2]) {
    (void)pwd;
    (void)pack;
    return 0;
}
int mful_read_all(uint8_t *data, int max_pages) {
    (void)data;
    (void)max_pages;
    return 0;
}
int mful_read_i2c(const uint8_t version[8], uint8_t *out_data, size_t capacity) {
    (void)version;
    (void)capacity;
    if (out_data != NULL) *out_data = (uint8_t){0};
    return 0;
}
int mful_read_pages(uint8_t page, uint8_t out[18]) {
    (void)page;
    (void)out;
    return 0;
}
hb_nfc_err_t mful_ulc_auth(const uint8_t key[16]) {
    (void)key;
    return HB_NFC_ERR_INTERNAL;
}
uint16_t mful_version_pages(const uint8_t version[8]) {
    (void)version;
    return 0;
}
esp_err_t mic_recording_buffer_acquire(mic_recording_buffer_t *buffer) {
    (void)buffer;
    return ESP_ERR_NOT_SUPPORTED;
}
size_t mic_recording_buffer_count(const mic_recording_buffer_t *buffer) {
    (void)buffer;
    return 0;
}
esp_err_t mic_recording_buffer_create(mic_recording_buffer_t **out_buffer) {
    (void)out_buffer;
    return ESP_ERR_NOT_SUPPORTED;
}
bool mic_recording_buffer_is_retired(const mic_recording_buffer_t *buffer) {
    (void)buffer;
    return false;
}
void mic_recording_buffer_release(mic_recording_buffer_t *buffer) {
    (void)buffer;
}
void mic_recording_buffer_retire(mic_recording_buffer_t *buffer) {
    (void)buffer;
}
int16_t *mic_recording_buffer_samples(mic_recording_buffer_t *buffer) {
    (void)buffer;
    return NULL;
}
esp_err_t mic_recording_buffer_set_count(mic_recording_buffer_t *buffer, size_t count) {
    (void)buffer;
    (void)count;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t mic_recording_capture_run(const void *owner, int16_t *pcm, size_t capacity, int32_t target, mic_recording_capture_cancel_cb_t cancel, mic_recording_capture_level_cb_t level, void *context, size_t *out_captured) {
    (void)owner;
    (void)pcm;
    (void)capacity;
    (void)target;
    (void)cancel;
    (void)level;
    (void)context;
    if (out_captured != NULL) *out_captured = (size_t){0};
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t mic_recording_playback_run(const int16_t *pcm, size_t count, bool is_looping, mic_recording_playback_cancel_cb_t cancel, mic_recording_playback_progress_cb_t progress, void *context) {
    (void)pcm;
    (void)count;
    (void)is_looping;
    (void)cancel;
    (void)progress;
    (void)context;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t mic_recording_store_save(const int16_t *pcm, size_t count, char *out_path, size_t path_capacity) {
    (void)pcm;
    (void)count;
    (void)path_capacity;
    if (out_path != NULL) *out_path = (char){0};
    return ESP_ERR_NOT_SUPPORTED;
}
bool nfc_aes_cbc_crypt(const nfc_cbc_params_t *p, const uint8_t *in, size_t len, uint8_t *out) {
    (void)p;
    (void)in;
    (void)len;
    if (out != NULL) *out = (uint8_t){0};
    return false;
}
int nfc_aes_cmac( const uint8_t *key, size_t key_len, const uint8_t *msg, size_t msg_len, uint8_t tag[16]) {
    (void)key;
    (void)key_len;
    (void)msg;
    (void)msg_len;
    (void)tag;
    return -1;
}
bool nfc_aes_ecb_encrypt(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]) {
    (void)key;
    (void)in;
    (void)out;
    return false;
}
size_t nfc_iso9797_pad_method1(const uint8_t *in, size_t in_len, uint8_t *out, size_t out_max) {
    (void)in;
    (void)in_len;
    (void)out_max;
    if (out != NULL) *out = (uint8_t){0};
    return 0;
}
int nfc_memcmp_ct(const void *a, const void *b, size_t n) {
    const uint8_t *left = a;
    const uint8_t *right = b;
    uint8_t difference = 0;
    for (size_t i = 0; i < n; ++i) difference |= (uint8_t)(left[i] ^ right[i]);
    return difference;
}
esp_err_t ota_migration_recovery_state(ota_recovery_state_t *out_state) {
    if (out_state == NULL) return ESP_ERR_INVALID_ARG;
    *out_state = OTA_RECOVERY_IDLE;
    return ESP_OK;
}
void ota_online_cancel(void) {}
void ota_online_get(ota_online_snapshot_t *out) {
    if (out != NULL) *out = (ota_online_snapshot_t){0};
}
void ota_online_load_server(char *out, size_t capacity) {
    (void)capacity;
    if (out != NULL) *out = (char){0};
}
esp_err_t ota_online_normalize_server(const char *input, char *out, size_t capacity) {
    (void)input;
    (void)capacity;
    if (out != NULL) *out = (char){0};
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t ota_online_start(ota_online_action_t action, const char *server, bool ethernet) {
    (void)action;
    (void)server;
    (void)ethernet;
    return ESP_ERR_NOT_SUPPORTED;
}
void sdr_spectrum_cancel_owner(void *owner) {
    (void)owner;
}
esp_err_t sdr_spectrum_diagnostics(void *owner, uint32_t session, char *out_stage, uint32_t capacity) {
    (void)owner;
    (void)session;
    (void)capacity;
    if (out_stage != NULL) *out_stage = (char){0};
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t sdr_spectrum_poll(void *owner, uint32_t session, sdr_spectrum_frame_t *out_frame) {
    (void)owner;
    (void)session;
    if (out_frame != NULL) *out_frame = (sdr_spectrum_frame_t){0};
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t sdr_spectrum_start(void *owner, uint32_t *out_session) {
    (void)owner;
    if (out_session != NULL) *out_session = (uint32_t){0};
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t sdr_spectrum_stop(void *owner, uint32_t session) {
    (void)owner;
    (void)session;
    return ESP_ERR_NOT_SUPPORTED;
}
void t2t_emu_capture_password(bool enabled) {
    (void)enabled;
}
hb_nfc_err_t t2t_emu_configure_target(void) {
    return HB_NFC_ERR_INTERNAL;
}
uint8_t *t2t_emu_get_mem(void) {
    return NULL;
}
bool t2t_emu_has_error(void) {
    return false;
}
hb_nfc_err_t t2t_emu_init(const t2t_emu_config_t *cfg) {
    (void)cfg;
    return HB_NFC_ERR_INTERNAL;
}
hb_nfc_err_t t2t_emu_load_memory(const uint8_t *memory, size_t length, bool read_only) {
    (void)memory;
    (void)length;
    (void)read_only;
    return HB_NFC_ERR_INTERNAL;
}
void t2t_emu_run_step(void) {}
hb_nfc_err_t t2t_emu_snapshot(t2t_emu_config_t *out_config, uint8_t *out_memory, size_t length) {
    (void)length;
    if (out_config != NULL) *out_config = (t2t_emu_config_t){0};
    if (out_memory != NULL) *out_memory = (uint8_t){0};
    return HB_NFC_ERR_INTERNAL;
}
hb_nfc_err_t t2t_emu_start(void) {
    return HB_NFC_ERR_INTERNAL;
}
void t2t_emu_stop(void) {}
bool t2t_emu_take_password(uint8_t out_pwd[4]) {
    (void)out_pwd;
    return false;
}
void ui_spectrum_close(void) {}
void ui_wifi_common_portal_open(void) {}
void ui_wifi_evil_twin_stop(void) {}
void ui_wifi_packets_close(void) {}
void ui_wifi_signal_locator_stop(void) {}
esp_err_t usb_app_host_cancel(usb_app_host_t *host, uint32_t ticket) {
    (void)host;
    (void)ticket;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t usb_app_host_collect(usb_app_host_t *host, uint32_t ticket, tos_usb_result_t *out_result, void *data, uint32_t capacity) {
    (void)host;
    (void)ticket;
    (void)data;
    (void)capacity;
    if (out_result != NULL) *out_result = (tos_usb_result_t){0};
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t usb_app_host_create(const tos_usb_config_t *config, usb_app_host_t **out_host) {
    (void)config;
    (void)out_host;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t usb_app_host_destroy(usb_app_host_t *host) {
    (void)host;
    return ESP_ERR_NOT_SUPPORTED;
}
void usb_app_host_snapshot(usb_app_host_t *host, tos_usb_snapshot_t *out_snapshot) {
    (void)host;
    if (out_snapshot != NULL) *out_snapshot = (tos_usb_snapshot_t){0};
}
void usb_app_host_step(usb_app_host_t *host) {
    (void)host;
}
esp_err_t usb_app_host_submit(usb_app_host_t *host, const tos_usb_request_t *request, const void *data, uint32_t size, uint32_t *out_ticket) {
    (void)host;
    (void)request;
    (void)data;
    (void)size;
    if (out_ticket != NULL) *out_ticket = (uint32_t){0};
    return ESP_ERR_NOT_SUPPORTED;
}
void usb_mux_bind_controls(const board_control_ops_t *ops) {
    (void)ops;
}
void usb_mux_init(void) {}
bool usb_mux_is_native(void) {
    return false;
}
esp_err_t usb_mux_request_native(bool native) {
    (void)native;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t usb_mux_result(void) {
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t usb_mux_set_host(bool enabled) {
    (void)enabled;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t usb_mux_set_native(bool native) {
    (void)native;
    return ESP_ERR_NOT_SUPPORTED;
}
void wifi_live_scan_ui_close(void) {}
