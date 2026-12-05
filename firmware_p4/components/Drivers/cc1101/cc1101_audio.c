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

#include "cc1101_audio.h"
#include <string.h>
#include "cc1101.h"
#include "cc1101_rf_path.h"
#include "cc1101_bench.h"
#include "cc1101_lease.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#define AUDIO_FIFO_BYTES       (CC1101_AUDIO_PACKET_SIZE + 3U)
#define AUDIO_STATUS_READ      0x40U
#define AUDIO_STATE_MASK       0x1FU
#define AUDIO_IDLE             1U
#define AUDIO_RX               13U
#define AUDIO_RX_OVERFLOW      17U
#define AUDIO_FIFO_ERROR       0x80U
#define AUDIO_RSSI_OFFSET_HALF 148
#define AUDIO_RETRIES          4U
esp_err_t cc1101_audio_prepare(uint32_t frequency) {
  cc1101_bench_config_t config = {.frequency_hz = frequency,
                                  .power_dbm = 0,
                                  .path = cc1101_rf_path_for_frequency(frequency),
                                  .is_cw = false};
  if (!config.path)
    return ESP_ERR_INVALID_ARG;
  esp_err_t err = cc1101_bench_prepare(&config);
  if (err != ESP_OK)
    return err;
  /* TI packet mode: 38.383 kbit/s 2-FSK, 20.63 kHz deviation, 101.56 kHz BW.
     Variable 60-byte payload + length + two status bytes fits the 64-byte FIFO. */
  const uint8_t changes[][2] = {
      {CC1101_MDMCFG4, 0xCA}, {CC1101_PKTLEN, CC1101_AUDIO_PACKET_SIZE}, {CC1101_PKTCTRL0, 0x05}};
  for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); ++i) {
    cc1101_write_reg(changes[i][0], changes[i][1]);
    if (cc1101_read_reg(changes[i][0]) != changes[i][1])
      return ESP_ERR_INVALID_RESPONSE;
  }
  err = cc1101_lease_take_error();
  return err == ESP_OK ? cc1101_bench_enter(false) : err;
}
static esp_err_t receive(uint8_t *packet, bool *present, bool *crc_ok, int16_t *rssi) {
  if (!packet || !present || !crc_ok || !rssi)
    return ESP_ERR_INVALID_ARG;
  *present = *crc_ok = false;
  uint8_t state = cc1101_read_reg(CC1101_MARCSTATE | AUDIO_STATUS_READ) & AUDIO_STATE_MASK;
  *rssi = (int8_t)cc1101_read_reg(CC1101_RSSI | AUDIO_STATUS_READ) - AUDIO_RSSI_OFFSET_HALF;
  esp_err_t err = cc1101_lease_take_error();
  if (err != ESP_OK)
    return err;
  if (state == AUDIO_RX)
    return ESP_OK;
  uint8_t count = cc1101_read_reg(CC1101_RXBYTES | AUDIO_STATUS_READ);
  bool stable = false;
  for (unsigned i = 0; i < AUDIO_RETRIES; ++i) {
    uint8_t next = cc1101_read_reg(CC1101_RXBYTES | AUDIO_STATUS_READ);
    if (next == count) {
      stable = true;
      break;
    }
    count = next;
  }
  err = cc1101_lease_take_error();
  if (err != ESP_OK)
    return err;
  if (!stable)
    return ESP_OK;
  if (state == AUDIO_IDLE && count == AUDIO_FIFO_BYTES) {
    uint8_t bytes[AUDIO_FIFO_BYTES];
    cc1101_read_burst(CC1101_RXFIFO, bytes, sizeof(bytes));
    err = cc1101_lease_take_error();
    if (err != ESP_OK)
      return err;
    *present = true;
    *crc_ok =
        bytes[0] == CC1101_AUDIO_PACKET_SIZE && (bytes[AUDIO_FIFO_BYTES - 1] & AUDIO_FIFO_ERROR);
    *rssi = (int8_t)bytes[AUDIO_FIFO_BYTES - 2] - AUDIO_RSSI_OFFSET_HALF;
    if (*crc_ok)
      memcpy(packet, bytes + 1, CC1101_AUDIO_PACKET_SIZE);
  } else if (count) {
    *present = true; /* Malformed/overflow packet, counted as CRC/drop. */
  }
  return cc1101_bench_enter(false);
}

esp_err_t cc1101_audio_receive(uint8_t *packet, bool *present, bool *crc_ok, int16_t *rssi) {
  return receive(packet, present, crc_ok, rssi);
}

esp_err_t cc1101_audio_receive_live(uint8_t *packet, bool *present, bool *crc_ok, int16_t *rssi) {
  if (!packet || !present || !crc_ok || !rssi)
    return ESP_ERR_INVALID_ARG;
  *present = *crc_ok = false;
  uint8_t count = cc1101_read_reg(CC1101_RXBYTES | AUDIO_STATUS_READ);
  bool stable = false;
  for (unsigned i = 0; i < AUDIO_RETRIES; ++i) {
    uint8_t next = cc1101_read_reg(CC1101_RXBYTES | AUDIO_STATUS_READ);
    if (next == count) {
      stable = true;
      break;
    }
    count = next;
  }
  esp_err_t err = cc1101_lease_take_error();
  if (err != ESP_OK || !stable)
    return err;
  if (count & AUDIO_FIFO_ERROR) {
    *present = true;
    return cc1101_bench_enter(false);
  }
  if (count < AUDIO_FIFO_BYTES)
    return ESP_OK;
  uint8_t bytes[AUDIO_FIFO_BYTES];
  cc1101_read_burst(CC1101_RXFIFO, bytes, sizeof(bytes));
  err = cc1101_lease_take_error();
  if (err != ESP_OK)
    return err;
  *present = true;
  *crc_ok =
      bytes[0] == CC1101_AUDIO_PACKET_SIZE && (bytes[AUDIO_FIFO_BYTES - 1] & AUDIO_FIFO_ERROR);
  *rssi = (int8_t)bytes[AUDIO_FIFO_BYTES - 2] - AUDIO_RSSI_OFFSET_HALF;
  if (*crc_ok)
    memcpy(packet, bytes + 1, CC1101_AUDIO_PACKET_SIZE);
  if (bytes[0] != CC1101_AUDIO_PACKET_SIZE)
    return cc1101_bench_enter(false);
  return ESP_OK;
}

esp_err_t cc1101_audio_prepare_live(uint32_t frequency) {
  esp_err_t err = cc1101_audio_prepare(frequency);
  if (err != ESP_OK)
    return err;
  cc1101_strobe(CC1101_SIDLE);
  vTaskDelay(1);
  /* 249.94 kbit/s, 126.95 kHz deviation, 541.67 kHz bandwidth.
     The frequency was calibrated by prepare; avoid recalibrating every packet. */
  const uint8_t live_changes[][2] = {{CC1101_MDMCFG4, 0x2D},
                                     {CC1101_MDMCFG3, 0x3B},
                                     {CC1101_DEVIATN, 0x62},
                                     {CC1101_MCSM0, 0x08},
                                     {CC1101_FSCTRL1, 0x0C},
                                     {CC1101_FREND1, 0xB6},
                                     {CC1101_FOCCFG, 0x1D},
                                     {CC1101_BSCFG, 0x1C},
                                     {CC1101_AGCCTRL0, 0xB0},
                                     {CC1101_MCSM1, 0x0C}};
  for (size_t i = 0; i < sizeof(live_changes) / sizeof(live_changes[0]); ++i) {
    cc1101_write_reg(live_changes[i][0], live_changes[i][1]);
    if (cc1101_read_reg(live_changes[i][0]) != live_changes[i][1])
      return ESP_ERR_INVALID_RESPONSE;
  }
  cc1101_strobe(CC1101_SCAL);
  vTaskDelay(pdMS_TO_TICKS(5));
  err = cc1101_lease_take_error();
  return err == ESP_OK ? cc1101_bench_enter(false) : err;
}
