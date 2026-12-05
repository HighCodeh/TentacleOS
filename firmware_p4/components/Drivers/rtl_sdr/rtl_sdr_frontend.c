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

// RTL2832 register sequencing adapted from Osmocom librtlsdr (GPL-2.0-or-later),
// Copyright (C) 2012 Steve Markgraf and Dimitri Stolnikov. See docs/rtl_sdr.
#include "rtl_sdr_frontend.h"
#include <stddef.h>
#include <string.h>
#include "upstream/tuner_fc0013.h"
#include "upstream/tuner_r82xx.h"
#include "upstream/rtlsdr_i2c.h"
#define BLOCK_USB       1U
#define BLOCK_SYSTEM    2U
#define BLOCK_I2C       6U
#define WRITE_FLAG      0x10U
#define CTRL_SYNC       0x0120U
#define CONTROL_DEMOD   0x3000U
#define CONTROL_DEMOD_1 0x300bU
#define USB_SYSTEM      0x2000U
#define USB_PACKET      0x2158U
#define USB_ENDPOINT    0x2148U
#define MIN_RATE        225001U
#define MAX_RATE        2400000U
#define RATE_GAP_LOW    300000U
#define RATE_GAP_HIGH   900000U
#define TUNER_BANDWIDTH 6000000U
#define MAX_PPM         200
#define CHECK(x)       \
  do {                 \
    if ((x) < 0)       \
      return ESP_FAIL; \
  } while (0)
static rtl_sdr_control_cb_t s_transfer;
static void *s_context;
static rtl_sdr_identity_t s_identity;
static struct r82xx_config s_r82_config;
static struct r82xx_priv s_r82;
static bool s_is_r82, s_initialized;
static uint32_t s_xtal;
static const int16_t FIR[] = {
    -54, -36, -41, -40, -32, -14, 14, 53, 101, 156, 215, 273, 327, 372, 404, 421};
static int transfer(bool input, uint16_t value, uint16_t index, uint8_t *data, uint16_t length) {
  rtl_sdr_control_t r = {input, value, index, length, data};
  return s_transfer(s_context, &r) == length ? 0 : -1;
}
static int write_reg(uint8_t block, uint16_t address, uint16_t value, uint8_t length) {
  uint8_t data[2] = {(uint8_t)(length == 1 ? value : value >> 8), (uint8_t)value};
  return transfer(false, address, ((uint16_t)block << 8) | WRITE_FLAG, data, length);
}
static int demod(uint8_t page, uint8_t address, uint16_t value, uint8_t length) {
  uint8_t data[2] = {(uint8_t)(length == 1 ? value : value >> 8), (uint8_t)value};
  if (transfer(false, ((uint16_t)address << 8) | 0x20, WRITE_FLAG | page, data, length) < 0)
    return -1;
  return transfer(true, CTRL_SYNC, 0x0a, data, 1);
}
int rtlsdr_i2c_write_fn(void *dev, uint8_t addr, uint8_t *data, int length) {
  (void)dev;
  if (length < 1 || length > 255)
    return -1;
  return transfer(false, addr, (BLOCK_I2C << 8) | WRITE_FLAG, data, length) < 0 ? -1 : length;
}
int rtlsdr_i2c_read_fn(void *dev, uint8_t addr, uint8_t *data, int length) {
  (void)dev;
  if (length < 1 || length > 255)
    return -1;
  return transfer(true, addr, BLOCK_I2C << 8, data, length) < 0 ? -1 : length;
}
uint32_t rtlsdr_get_tuner_clock(void *dev) {
  (void)dev;
  return s_xtal;
}
int rtlsdr_check_dongle_model(void *dev, char *manufacturer, char *product) {
  (void)dev;
  (void)manufacturer;
  (void)product;
  return 0; // V4/V4L not supported by this adapter.
}
int rtlsdr_set_bias_tee_gpio(void *dev, int pin, int on) {
  (void)dev;
  (void)pin;
  (void)on;
  return -1;
}
static int chip_id(uint8_t address) {
  uint8_t reg = 0, value = 0;
  if (rtlsdr_i2c_write_fn(NULL, address, &reg, 1) < 0 ||
      rtlsdr_i2c_read_fn(NULL, address, &value, 1) < 0)
    return -1;
  return value;
}
static int set_if(uint32_t hz) {
  int32_t shift = -(int32_t)(((uint64_t)hz << 22) / s_xtal);
  if (demod(1, 0x19, (shift >> 16) & 0x3f, 1) < 0 || demod(1, 0x1a, (shift >> 8) & 255, 1) < 0)
    return -1;
  return demod(1, 0x1b, shift & 255, 1);
}
esp_err_t rtl_sdr_frontend_init(rtl_sdr_control_cb_t callback, void *context) {
  if (!callback)
    return ESP_ERR_INVALID_ARG;
  s_transfer = callback;
  s_context = context;
  s_xtal = RTL_SDR_XTAL_HZ;
  s_initialized = false;
  memset(&s_identity, 0, sizeof(s_identity));
  memset(&s_r82, 0, sizeof(s_r82));
  CHECK(write_reg(BLOCK_USB, USB_SYSTEM, 0x09, 1));
  CHECK(write_reg(BLOCK_USB, USB_PACKET, 0x0002, 2));
  CHECK(write_reg(BLOCK_USB, USB_ENDPOINT, 0x1002, 2));
  CHECK(write_reg(BLOCK_SYSTEM, CONTROL_DEMOD_1, 0x22, 1));
  CHECK(write_reg(BLOCK_SYSTEM, CONTROL_DEMOD, 0xe8, 1));
  CHECK(demod(1, 0x01, 0x14, 1));
  CHECK(demod(1, 0x01, 0x10, 1));
  CHECK(demod(1, 0x15, 0, 1));
  CHECK(demod(1, 0x16, 0, 2));
  for (unsigned i = 0; i < 6; i++)
    CHECK(demod(1, 0x16 + i, 0, 1));
  uint8_t fir[20];
  for (unsigned i = 0; i < 8; i++)
    fir[i] = (uint8_t)FIR[i];
  for (unsigned i = 0; i < 8; i += 2) {
    unsigned a = (uint16_t)FIR[8 + i] & 4095, b = (uint16_t)FIR[9 + i] & 4095;
    fir[8 + i * 3 / 2] = a >> 4;
    fir[9 + i * 3 / 2] = (a << 4) | ((b >> 8) & 15);
    fir[10 + i * 3 / 2] = b;
  }
  for (unsigned i = 0; i < sizeof(fir); i++)
    CHECK(demod(1, 0x1c + i, fir[i], 1));
  CHECK(demod(0, 0x19, 0x05, 1));
  CHECK(demod(1, 0x93, 0xf0, 1));
  CHECK(demod(1, 0x94, 0x0f, 1));
  CHECK(demod(1, 0x11, 0, 1));
  CHECK(demod(1, 0x04, 0, 1));
  CHECK(demod(0, 0x61, 0x60, 1));
  CHECK(demod(0, 0x06, 0x80, 1));
  CHECK(demod(1, 0xb1, 0x1b, 1));
  CHECK(demod(0, 0x0d, 0x83, 1));
  CHECK(demod(1, 0x01, 0x18, 1));
  int result = -1;
  s_is_r82 = chip_id(R820T_I2C_ADDR) == R82XX_CHECK_VAL;
  if (s_is_r82) {
    memcpy(s_identity.tuner, "R820T/R820T2", 12);
    s_identity.minimum_hz = 24000000;
    s_identity.maximum_hz = 1766000000;
    const int16_t gains[] = {0,   9,   14,  27,  37,  77,  87,  125, 144, 157,
                             166, 197, 207, 229, 254, 280, 297, 328, 338, 364,
                             372, 386, 402, 421, 434, 439, 445, 480, 496};
    memcpy(s_identity.gains, gains, sizeof(gains));
    s_identity.gain_count = sizeof(gains) / sizeof(gains[0]);
    s_r82_config = (struct r82xx_config){.i2c_addr = R820T_I2C_ADDR,
                                         .xtal = s_xtal,
                                         .rafael_chip = CHIP_R820T,
                                         .max_i2c_msg_len = 8};
    s_r82.cfg = &s_r82_config;
    if (demod(1, 0xb1, 0x1a, 1) == 0 && demod(0, 0x08, 0x4d, 1) == 0 &&
        set_if(R82XX_IF_FREQ) == 0 && demod(1, 0x15, 1, 1) == 0)
      result = r82xx_init(&s_r82);
  } else if (chip_id(FC0013_I2C_ADDR) == FC0013_CHECK_VAL) {
    memcpy(s_identity.tuner, "FC0013", 7);
    s_identity.minimum_hz = 24000000;
    s_identity.maximum_hz = 1100000000;
    const int16_t gains[] = {-99, -73, -65, -63, -60, -58, -54, 58,  61,  63,  65, 67,
                             68,  70,  71,  179, 181, 182, 184, 186, 188, 191, 197};
    memcpy(s_identity.gains, gains, sizeof(gains));
    s_identity.gain_count = sizeof(gains) / sizeof(gains[0]);
    result = fc0013_init(NULL);
  }
  int closed = demod(1, 0x01, 0x10, 1);
  if (!s_identity.gain_count)
    return ESP_ERR_NOT_SUPPORTED;
  if (result < 0 || closed < 0)
    return ESP_FAIL;
  s_initialized = true;
  return ESP_OK;
}
esp_err_t rtl_sdr_frontend_configure(const rtl_sdr_config_t *c) {
  if (!s_initialized)
    return ESP_ERR_INVALID_STATE;
  if (!c || c->frequency_hz < s_identity.minimum_hz || c->frequency_hz > s_identity.maximum_hz ||
      c->sample_rate < MIN_RATE || c->sample_rate > MAX_RATE ||
      (c->sample_rate > RATE_GAP_LOW && c->sample_rate <= RATE_GAP_HIGH) || c->ppm < -MAX_PPM ||
      c->ppm > MAX_PPM)
    return ESP_ERR_INVALID_ARG;
  bool gain_valid = c->automatic_gain;
  for (unsigned i = 0; i < s_identity.gain_count; i++)
    if (c->gain_tenth_db == s_identity.gains[i])
      gain_valid = true;
  if (!gain_valid)
    return ESP_ERR_INVALID_ARG;
  s_xtal = (uint32_t)((int64_t)RTL_SDR_XTAL_HZ + ((int64_t)RTL_SDR_XTAL_HZ * c->ppm) / 1000000);
  uint32_t ratio = (uint32_t)(((uint64_t)RTL_SDR_XTAL_HZ << 22) / c->sample_rate) & 0x0ffffffc;
  uint32_t real = ratio | ((ratio & 0x08000000) << 1);
  s_identity.actual_rate = (uint32_t)(((uint64_t)RTL_SDR_XTAL_HZ << 22) / real);
  CHECK(demod(1, 0x9f, ratio >> 16, 2));
  CHECK(demod(1, 0xa1, ratio & 65535, 2));
  int16_t correction = (int16_t)(-((int64_t)c->ppm * (1 << 24)) / 1000000);
  CHECK(demod(1, 0x3f, correction & 255, 1));
  CHECK(demod(1, 0x3e, (correction >> 8) & 63, 1));
  CHECK(demod(1, 0x01, 0x14, 1));
  CHECK(demod(1, 0x01, 0x10, 1));
  CHECK(demod(1, 0x01, 0x18, 1));
  int result;
  if (s_is_r82) {
    s_r82_config.xtal = s_xtal;
    result = r82xx_set_bandwidth(&s_r82, c->sample_rate, c->sample_rate);
    if (result >= 0)
      result = set_if(result);
    if (result >= 0)
      result = r82xx_set_freq(&s_r82, c->frequency_hz);
    if (result >= 0)
      result = r82xx_set_gain(&s_r82, !c->automatic_gain, c->gain_tenth_db);
  } else {
    result = fc0013_set_params(NULL, c->frequency_hz, TUNER_BANDWIDTH);
    if (result >= 0)
      result = fc0013_set_gain_mode(NULL, !c->automatic_gain);
    if (result >= 0 && !c->automatic_gain)
      result = fc0013_set_lna_gain(NULL, c->gain_tenth_db);
  }
  int closed = demod(1, 0x01, 0x10, 1);
  return result < 0 || closed < 0 ? ESP_FAIL : ESP_OK;
}
esp_err_t rtl_sdr_frontend_reset(bool test_pattern) {
  if (!s_initialized)
    return ESP_ERR_INVALID_STATE;
  CHECK(demod(0, 0x19, test_pattern ? 0x03 : 0x05, 1));
  CHECK(write_reg(BLOCK_USB, USB_ENDPOINT, 0x1002, 2));
  CHECK(write_reg(BLOCK_USB, USB_ENDPOINT, 0x0000, 2));
  return ESP_OK;
}
void rtl_sdr_frontend_identity(rtl_sdr_identity_t *out) {
  if (out)
    *out = s_identity;
}
