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

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "esp_err.h"
#include "ota_version.h"

#include "audio_i2s.h"
#include "bad_ble.h"
#include "bad_usb.h"
#include "board_pins.h"
#include "boot_sound.h"
#include "c5_flasher.h"
#include "ducky_parser.h"
#include "firmware_crypto.h"
#include "hb_nfc_spi.h"
#include "hb_nfc_v_rx.h"
#include "host_link.h"
#include "host_link_dispatch.h"
#include "host_link_local_rf.h"
#include "host_link_rf.h"
#include "host_link_sec.h"
#include "host_pc_monitor.h"
#include "lf_rfid.h"
#include "media_thumb.h"
#include "mp3_player_ui.h"
#include "ota_service.h"
#include "qmi8658a.h"
#include "spectrum_ui.h"
#include "tos_elf.h"
#include "tusb_desc.h"
#include "usb_ethernet.h"
#include "usb_mouse_ui.h"
#include "usb_msc.h"
#include "driver/gpio.h"
#include "driver/ledc.h"

__asm__(".globl _binary_subghz_listening_gif_start\n"
        "_binary_subghz_listening_gif_start:\n"
        ".incbin \"" HLE_LISTENING_GIF "\"\n"
        ".globl _binary_subghz_listening_gif_end\n"
        "_binary_subghz_listening_gif_end:\n"
        ".byte 0\n");

esp_err_t gpio_input_enable(gpio_num_t gpio_num) {
    (void)gpio_num;
    return ESP_OK;
}
esp_err_t gpio_sleep_sel_dis(gpio_num_t gpio_num) {
    (void)gpio_num;
    return ESP_OK;
}
esp_err_t ledc_timer_pause(ledc_mode_t speed_mode, ledc_timer_t timer_sel) {
    (void)speed_mode; (void)timer_sel;
    return ESP_OK;
}
esp_err_t ledc_timer_resume(ledc_mode_t speed_mode, ledc_timer_t timer_sel) {
    (void)speed_mode; (void)timer_sel;
    return ESP_OK;
}

esp_err_t tos_elf_load(const uint8_t *elf, size_t elf_len, tos_elf_image_t *out) {
    (void)elf; (void)elf_len; (void)out;
    return ESP_ERR_NOT_SUPPORTED;
}
int tos_elf_call(const tos_elf_image_t *img, const tos_api_t *api) {
    (void)img; (void)api;
    return -1;
}
void tos_elf_unload(tos_elf_image_t *img) { (void)img; }

esp_err_t busb_init(void) { return ESP_ERR_NOT_SUPPORTED; }
bool busb_host_owned(void) { return false; }

esp_err_t board_pins_init(void) { return ESP_OK; }
esp_err_t board_pins_prepare_download_p4(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t board_pins_reset_c5(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t board_pins_download_c5(void) { return ESP_ERR_NOT_SUPPORTED; }

esp_err_t hb_nfc_spi_init(const hb_nfc_spi_config_t *config) {
    (void)config;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t hb_nfc_spi_deinit(void) { return ESP_OK; }
esp_err_t hb_nfc_spi_reg_read(uint8_t addr, uint8_t *out_value) {
    (void)addr; (void)out_value;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t hb_nfc_spi_reg_read_many(uint8_t addr, uint8_t *out_values, size_t count) {
    (void)addr; (void)out_values; (void)count;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t hb_nfc_spi_reg_write(uint8_t addr, uint8_t value) {
    (void)addr; (void)value;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t hb_nfc_spi_reg_read_b(uint8_t addr, uint8_t *out_value) {
    (void)addr; (void)out_value;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t hb_nfc_spi_reg_write_b(uint8_t addr, uint8_t value) {
    (void)addr; (void)value;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t hb_nfc_spi_reg_modify(uint8_t addr, uint8_t mask, uint8_t value) {
    (void)addr; (void)mask; (void)value;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t hb_nfc_spi_fifo_load(const uint8_t *data, size_t len) {
    (void)data; (void)len;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t hb_nfc_spi_fifo_read(uint8_t *data, size_t len) {
    (void)data; (void)len;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t hb_nfc_spi_direct_cmd(uint8_t cmd) {
    (void)cmd;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t hb_nfc_spi_pt_mem_write(uint8_t prefix, const uint8_t *data, size_t len) {
    (void)prefix; (void)data; (void)len;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t hb_nfc_spi_pt_mem_read(uint8_t *out_data, size_t len) {
    (void)out_data; (void)len;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t hb_nfc_spi_prepare_target_v(gpio_num_t irq_pin) {
    (void)irq_pin;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t hb_nfc_spi_target_v_exchange(hb_nfc_spi_v_reply_cb_t reply, void *context) {
    (void)reply; (void)context;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t hb_nfc_spi_capture_gaps(uint16_t *out_gaps, size_t capacity, size_t *out_count) {
    (void)out_gaps; (void)capacity;
    if (out_count != NULL) *out_count = 0;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t hb_nfc_spi_prepare_target_tx(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t hb_nfc_spi_prepare_classic_tx(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t hb_nfc_spi_target_transaction_begin(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t hb_nfc_spi_target_transaction_end(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t hb_nfc_spi_prepare_target_short_tx(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t hb_nfc_spi_target_tx_bits(const uint8_t *packed, size_t bits) {
    (void)packed; (void)bits;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t hb_nfc_spi_target_v(const uint8_t *frame, size_t length, hb_nfc_v_codec_rate_t rate,
                              bool sof_only) {
    (void)frame; (void)length; (void)rate; (void)sof_only;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t hb_nfc_spi_target_pulses(const uint16_t *low_cycles, size_t count) {
    (void)low_cycles; (void)count;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t hb_nfc_spi_raw_xfer(const uint8_t *tx, uint8_t *rx, size_t len) {
    (void)tx; (void)rx; (void)len;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t hb_nfc_v_rx_init(gpio_num_t pin) {
    (void)pin;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t hb_nfc_v_rx_deinit(void) { return ESP_OK; }
esp_err_t hb_nfc_v_rx_capture(uint8_t *buffer, size_t capacity, size_t *out_length, bool *out_slot,
                              int64_t *out_eof_us) {
    (void)buffer; (void)capacity; (void)out_length; (void)out_slot; (void)out_eof_us;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t qmi8658a_init(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t qmi8658a_start(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t qmi8658a_stop(void) { return ESP_OK; }
esp_err_t qmi8658a_set_odr(uint8_t odr_bits) {
    (void)odr_bits;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t qmi8658a_read(qmi8658a_sample_t *out) {
    (void)out;
    return ESP_ERR_NOT_SUPPORTED;
}
bool qmi8658a_is_ready(void) { return false; }
uint8_t qmi8658a_revision(void) { return 0; }

esp_err_t lf_rfid_init(void) { return ESP_ERR_NOT_SUPPORTED; }
void lf_rfid_deinit(void) {}
esp_err_t lf_rfid_field_start(uint32_t frequency_hz, uint16_t duty_permille) {
    (void)frequency_hz; (void)duty_permille;
    return ESP_ERR_NOT_SUPPORTED;
}
void lf_rfid_field_stop(void) {}
bool lf_rfid_field_is_on(void) { return false; }
uint32_t lf_rfid_field_frequency(void) { return 0; }
esp_err_t lf_rfid_measure(uint32_t window_ms, lf_rfid_field_report_t *out) {
    (void)window_ms; (void)out;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t lf_rfid_listen_external(uint32_t window_ms, lf_rfid_field_report_t *out) {
    (void)window_ms; (void)out;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t lf_rfid_modulation_test(uint32_t rate_hz,
                                  uint32_t duration_ms,
                                  lf_rfid_field_report_t *external_field) {
    (void)rate_hz; (void)duration_ms; (void)external_field;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t lf_rfid_capture_edges(uint32_t duration_ms,
                                lf_rfid_edge_t *edges,
                                size_t capacity,
                                size_t *out_count) {
    (void)duration_ms; (void)edges; (void)capacity;
    if (out_count != NULL) *out_count = 0;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t lf_rfid_self_test(lf_rfid_self_test_t *out) {
    (void)out;
    return ESP_ERR_NOT_SUPPORTED;
}

void audio_i2s_bind_controls(const board_control_ops_t *ops) { (void)ops; }
esp_err_t audio_i2s_init(void) { return ESP_ERR_NOT_SUPPORTED; }
void audio_i2s_set_volume(uint8_t pct) { (void)pct; }
esp_err_t audio_i2s_play_song(const audio_note_t *notes, int count, float amp) {
    (void)notes; (void)count; (void)amp;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t audio_i2s_play_song_cb(
    const audio_note_t *notes, int count, float amp, audio_song_progress_cb_t cb, void *ctx) {
    (void)notes; (void)count; (void)amp; (void)cb; (void)ctx;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t audio_i2s_play_tone(float freq_hz, int dur_ms, float amp) {
    (void)freq_hz; (void)dur_ms; (void)amp;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t audio_i2s_play_pcm(const int16_t *pcm, size_t n_samples, uint32_t sample_rate) {
    (void)pcm; (void)n_samples; (void)sample_rate;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t audio_i2s_mic_record(int16_t *out,
                               size_t max_samples,
                               uint32_t sample_rate,
                               size_t *out_captured,
                               audio_mic_level_cb_t cb,
                               void *ctx) {
    (void)out; (void)max_samples; (void)sample_rate; (void)cb; (void)ctx;
    if (out_captured != NULL) *out_captured = 0;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t audio_i2s_mic_stream_start(uint32_t sample_rate) {
    (void)sample_rate;
    return ESP_ERR_NOT_SUPPORTED;
}
int audio_i2s_mic_stream_read(int16_t *buf, int max_samples) {
    (void)buf; (void)max_samples;
    return 0;
}
void audio_i2s_mic_stream_stop(void) {}
esp_err_t audio_i2s_stream_start(uint32_t sample_rate) {
    (void)sample_rate;
    return ESP_ERR_NOT_SUPPORTED;
}
int audio_i2s_stream_write(const int16_t *pcm, int n_samples) {
    (void)pcm; (void)n_samples;
    return 0;
}
void audio_i2s_stream_stop(void) {}
void audio_play_chime(void) {}
void audio_click(void) {}

esp_err_t boot_sound_play(const char *path) {
    (void)path;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t usb_ethernet_start(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t usb_ethernet_poll(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t usb_ethernet_stop(void) { return ESP_OK; }
bool usb_ethernet_link(uint8_t out_mac[6]) {
    (void)out_mac;
    return false;
}
bool usb_ethernet_identity(uint16_t *out_vid, uint16_t *out_pid) {
    (void)out_vid; (void)out_pid;
    return false;
}
size_t usb_ethernet_receive(uint8_t *out_frame) {
    (void)out_frame;
    return 0;
}
esp_err_t usb_ethernet_transmit(const uint8_t *frame, size_t length) {
    (void)frame; (void)length;
    return ESP_ERR_NOT_SUPPORTED;
}

usb_msc_state_t usb_msc_get_state(void) { return USB_MSC_IDLE; }
bool usb_msc_host_connected(void) { return false; }
bool usb_msc_host_ejected(void) { return false; }
void usb_msc_enter(void) {}
void usb_msc_exit(void) {}

bool media_thumb_decode_jpeg(const uint8_t *jpeg, size_t len, media_thumb_t *out) {
    (void)jpeg; (void)len;
    if (out != NULL) memset(out, 0, sizeof(*out));
    return false;
}
void media_thumb_free(media_thumb_t *t) { (void)t; }

void ui_mp3_player_set_path(const char *path) { (void)path; }
void ui_mp3_player_set_return(int screen) { (void)screen; }
void ui_mp3_player_set_index(int index) { (void)index; }
void ui_mp3_player_open(void) {}
void ui_mp3_player_stop(void) {}
void ui_spectrum_open(void) {}
void ui_usb_mouse_open(void) {}
void ui_usb_mouse_stop(void) {}

void firmware_crypto_wipe(void *data, size_t size) {
    volatile uint8_t *bytes = data;
    while (size-- > 0) *bytes++ = 0;
}
esp_err_t firmware_crypto_sha256(firmware_crypto_span_t input, uint8_t out_data[32]) {
    (void)input; (void)out_data;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t firmware_crypto_mac(firmware_crypto_span_t key,
                              firmware_crypto_span_t input,
                              psa_algorithm_t algorithm,
                              uint8_t *out_data) {
    (void)key; (void)input; (void)algorithm; (void)out_data;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t firmware_crypto_hkdf(const firmware_crypto_hkdf_t *params, uint8_t *out_data, size_t size) {
    (void)params; (void)out_data; (void)size;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t firmware_crypto_cipher(const firmware_crypto_cipher_t *params,
                                 firmware_crypto_span_t input,
                                 uint8_t *out_data) {
    (void)params; (void)input; (void)out_data;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t firmware_crypto_aead(const firmware_crypto_aead_t *params,
                               firmware_crypto_span_t input,
                               uint8_t *out_data) {
    (void)params; (void)input; (void)out_data;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t firmware_crypto_x25519(const uint8_t private_key[32],
                                 const uint8_t peer[32],
                                 uint8_t out_data[32]) {
    (void)private_key; (void)peer; (void)out_data;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t firmware_crypto_x25519_generate(uint8_t out_private_key[32], uint8_t out_public_key[32]) {
    (void)out_private_key; (void)out_public_key;
    return ESP_ERR_NOT_SUPPORTED;
}

bool host_link_is_ble_transport(void) { return false; }
esp_err_t host_link_register(const host_link_handler_t *h) {
    (void)h;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t host_link_unregister(uint8_t category, uint8_t op_min) {
    (void)category; (void)op_min;
    return ESP_ERR_NOT_FOUND;
}
bool host_link_sec_is_authenticated(void) { return false; }
esp_err_t host_local_rf_call(host_local_rf_cb_t callback, void *context) {
    (void)callback; (void)context;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t host_local_rf_execute(host_rf_request_t *request) {
    (void)request;
    return ESP_ERR_NOT_SUPPORTED;
}
bool host_local_rf_is_ready(void) { return false; }
bool host_local_rf_lock(uint32_t timeout_ms) {
    (void)timeout_ms;
    return false;
}
void host_local_rf_unlock(void) {}
bool host_pc_monitor_get(host_pc_monitor_snapshot_t *out_snapshot) {
    (void)out_snapshot;
    return false;
}
esp_err_t host_rf_nfc_block(host_rf_nfc_block_t *request) {
    (void)request;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t c5_flasher_enter_download(void) { return ESP_ERR_NOT_SUPPORTED; }
void c5_flasher_progress(uint32_t *sent, uint32_t *total) {
    if (sent != NULL) *sent = 0;
    if (total != NULL) *total = 0;
}
esp_err_t c5_flasher_reboot(void) { return ESP_ERR_NOT_SUPPORTED; }
void c5_flasher_release_uart(void) {}
esp_err_t c5_flasher_sync(void) { return ESP_ERR_NOT_SUPPORTED; }
void c5_passthrough_run(void) {}
esp_err_t c5_flasher_rom_flash(void) { return ESP_ERR_NOT_SUPPORTED; }

esp_err_t bad_ble_init(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t bad_ble_deinit(void) { return ESP_OK; }
bool bad_ble_wait_for_connection_ex(bad_ble_abort_cb_t should_abort) {
    (void)should_abort;
    return false;
}
bool bad_usb_wait_for_connection_ex(bad_usb_abort_cb_t should_abort) {
    (void)should_abort;
    return false;
}
esp_err_t ducky_run_from_sdcard(const char *path) {
    (void)path;
    return ESP_ERR_NOT_SUPPORTED;
}
void ducky_set_output_mode(ducky_output_mode_t mode) { (void)mode; }

const char *ota_get_current_version(void) { return FIRMWARE_VERSION; }
esp_err_t ota_start_update(ota_progress_cb_t progress_cb) {
    (void)progress_cb;
    return ESP_ERR_NOT_SUPPORTED;
}
bool ota_update_available(void) { return false; }
