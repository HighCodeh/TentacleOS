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

#include "host_link_lora_lab.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_log.h"

#include "led_control.h"
#include "lora_lab.h"
#include "spi_protocol.h"

#define LAB_WIRE_BYTES   53U
#define LAB_START_BYTES  4U
#define LAB_PREFIX_BYTES 12U

static const char *TAG = "HOST_LORA_LAB";
static char s_owner;
static atomic_bool s_is_owned;
static atomic_bool s_is_stopping;

void host_lora_lab_stop(void) {
  if (!atomic_load(&s_is_owned))
    return;
  atomic_store(&s_is_stopping, true);
  if (lora_lab_stop_owned(&s_owner) == ESP_OK) {
    atomic_store(&s_is_owned, false);
    atomic_store(&s_is_stopping, false);
  }
}

bool host_lora_lab_is_active(void) {
  if (atomic_load(&s_is_stopping))
    host_lora_lab_stop();
  return atomic_load(&s_is_owned);
}

uint8_t host_lora_lab_handle(uint16_t command,
                             const uint8_t *payload,
                             uint16_t length,
                             uint8_t *out,
                             uint16_t capacity,
                             uint16_t *out_length) {
  if (out == NULL || out_length == NULL || (length != 0 && payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command == SPI_ID_LORACHAT_LAB_START) {
    if (length != LAB_START_BYTES)
      return SPI_STATUS_INVALID_ARG;
    if (host_lora_lab_is_active())
      return SPI_STATUS_BUSY;
    uint32_t frequency;
    memcpy(&frequency, payload, sizeof(frequency));
    bool is_owned = false;
    esp_err_t error = lora_lab_start_owned(frequency, &s_owner, &is_owned);
    atomic_store(&s_is_owned, is_owned);
    if (error != ESP_OK) {
      if (is_owned)
        host_lora_lab_stop();
      ESP_LOGW(TAG, "Radio Lab start failed: %s", esp_err_to_name(error));
      led_signal_warning();
      return error == ESP_ERR_INVALID_ARG     ? SPI_STATUS_INVALID_ARG
             : error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY
                                              : SPI_STATUS_ERROR;
    }
    ESP_LOGI(TAG, "Radio Lab start requested");
    led_signal_info();
    return SPI_STATUS_OK;
  }
  if (length != 0)
    return SPI_STATUS_INVALID_ARG;
  if (command == SPI_ID_LORACHAT_LAB_STOP) {
    if (capacity < 1)
      return SPI_STATUS_INVALID_ARG;
    host_lora_lab_stop();
    out[0] = host_lora_lab_is_active();
    *out_length = 1;
    return SPI_STATUS_OK;
  }
  if (command == SPI_ID_LORACHAT_LAB_RESET) {
    if (!host_lora_lab_is_active() || atomic_load(&s_is_stopping))
      return SPI_STATUS_BUSY;
    return lora_lab_reset_owned(&s_owner) == ESP_OK ? SPI_STATUS_OK : SPI_STATUS_BUSY;
  }
  if (command != SPI_ID_LORACHAT_LAB_STATUS)
    return SPI_STATUS_INVALID_ARG;
  if (capacity < LAB_WIRE_BYTES)
    return SPI_STATUS_INVALID_ARG;
  lora_lab_snapshot_t snapshot = {0};
  bool is_owned = host_lora_lab_is_active();
  if (is_owned)
    lora_lab_get_snapshot(&snapshot);
  memset(out, 0, LAB_WIRE_BYTES);
  out[0] = 1;
  out[1] = (uint8_t)snapshot.state;
  out[2] = is_owned;
  out[3] = atomic_load(&s_is_stopping);
  memcpy(out + 4, &snapshot.error, sizeof(int32_t));
  memcpy(out + 8, &snapshot.frequency_hz, sizeof(uint32_t));
  memcpy(out + 12, &snapshot.rssi_samples, sizeof(uint32_t));
  memcpy(out + 16, &snapshot.rx_packets, sizeof(uint32_t));
  memcpy(out + 20, &snapshot.rssi_now_dbm, sizeof(int16_t));
  memcpy(out + 22, &snapshot.rssi_min_dbm, sizeof(int16_t));
  memcpy(out + 24, &snapshot.rssi_max_dbm, sizeof(int16_t));
  memcpy(out + 26, &snapshot.rssi_avg_dbm, sizeof(int16_t));
  memcpy(out + 28, &snapshot.crc_errors, sizeof(uint16_t));
  memcpy(out + 30, &snapshot.header_errors, sizeof(uint16_t));
  out[32] = snapshot.chip_status;
  out[33] = snapshot.busy_level != 0;
  out[34] = snapshot.dio1_level != 0;
  out[35] = snapshot.last_packet_len;
  memcpy(out + 36, &snapshot.last_packet_rssi_dbm, sizeof(int16_t));
  out[38] = (uint8_t)snapshot.last_packet_snr_db;
  memcpy(out + 39, snapshot.last_packet_prefix, LAB_PREFIX_BYTES);
  memcpy(out + 51, &snapshot.device_errors, sizeof(uint16_t));
  *out_length = LAB_WIRE_BYTES;
  return SPI_STATUS_OK;
}
