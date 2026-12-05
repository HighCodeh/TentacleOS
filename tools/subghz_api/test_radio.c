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

#include "radio_platform.h"
#include "../../firmware_p4/components/Drivers/cc1101/cc1101.c"

static uint8_t s_registers[256], s_pa[8], s_state;
static uint32_t s_v1, s_v2;
static int s_bad_readback_pin;
static unsigned s_transactions, s_fail_transaction, s_calibration_polls, s_rx_count;
static unsigned s_gpio_writes, s_fail_gpio;
static int64_t s_time_us;
static bool s_is_idle_stuck, s_is_calibration_stuck, s_is_rx_stuck;
static bool s_is_lock_failed, s_is_allocation_failed, s_is_gpio_config_failed;
static bool s_is_attach_failed, s_is_chip_missing, s_has_calibrated;
static esp_err_t s_error;
static bool s_is_packet_stuck, s_is_packet_underflow, s_bus_locked;
static unsigned s_packet_polls;
static unsigned s_register_writes[256], s_calibrations, s_calibration_transaction;
static uint8_t s_calibration_mdmcfg4, s_calibration_test2, s_calibration_test1;

TaskHandle_t xTaskGetCurrentTaskHandle(void) { return (void *)1; }

bool cc1101_lease_enter(void) { return true; }
void cc1101_lease_leave(void) {}
void cc1101_lease_record_error(esp_err_t error) {
  if (s_error == ESP_OK) s_error = error;
}
int64_t esp_timer_get_time(void) { return s_time_us; }
void ets_delay_us(uint32_t delay) { s_time_us += delay; }
void vTaskDelay(TickType_t ticks) { s_time_us += ticks * 1000; }
void *heap_caps_malloc(size_t size, unsigned caps) {
  assert(caps == MALLOC_CAP_DMA);
  return s_is_allocation_failed ? NULL : malloc(size);
}
bool spi_bus_lock_take(uint32_t timeout) {
  assert(!s_bus_locked);
  s_bus_locked = !s_is_lock_failed;
  return s_bus_locked;
}
void spi_bus_lock_give(void) { assert(s_bus_locked); s_bus_locked = false; }
esp_err_t gpio_config(const gpio_config_t *config) {
  assert(config->pin_bit_mask == ((1ULL << 17) | (1ULL << 18)));
  assert(config->mode == GPIO_MODE_INPUT_OUTPUT);
  return s_is_gpio_config_failed ? ESP_FAIL : ESP_OK;
}
esp_err_t gpio_set_level(int pin, uint32_t level) {
  assert(s_state == CC1101_MARCSTATE_IDLE);
  assert(level <= 1);
  if (++s_gpio_writes == s_fail_gpio) return ESP_FAIL;
  if (pin == 17) s_v1 = level;
  else { assert(pin == 18); s_v2 = level; }
  return ESP_OK;
}
int gpio_get_level(int pin) {
  assert(pin == 17 || pin == 18);
  int level = pin == 17 ? s_v1 : s_v2;
  return pin == s_bad_readback_pin ? !level : level;
}
esp_err_t spi_add_device(int host, int id, const spi_device_config_t *config) {
  assert(host == SPI3_HOST && id == SPI_DEVICE_CC1101 && config->clock_speed_hz == 1000000);
  return s_is_attach_failed ? ESP_FAIL : ESP_OK;
}
spi_device_handle_t spi_get_handle(int id) { return (void *)1; }

esp_err_t spi_device_transmit(spi_device_handle_t handle, spi_transaction_t *transaction) {
  assert(handle != NULL && s_bus_locked);
  if (++s_transactions == s_fail_transaction) return ESP_FAIL;
  const uint8_t *tx = transaction->flags & SPI_TRANS_USE_TXDATA
                          ? transaction->tx_data : transaction->tx_buffer;
  size_t length = transaction->length / 8;
  uint8_t reg = tx[0] & 0x3F;
  if (tx[0] & 0x80) {
    assert(length == 2 && transaction->flags & SPI_TRANS_USE_RXDATA);
    if (reg == CC1101_MARCSTATE) {
      if (s_packet_polls && !s_is_packet_stuck && !s_is_packet_underflow && --s_packet_polls == 0) {
        s_state = CC1101_MARCSTATE_IDLE;
        s_registers[CC1101_TXBYTES] = 0;
      }
      if (s_calibration_polls && !s_is_calibration_stuck && --s_calibration_polls == 0) {
        s_state = CC1101_MARCSTATE_IDLE;
        s_registers[CC1101_FSCAL3] = 0xEA;
        s_registers[CC1101_FSCAL2] = (s_registers[CC1101_FSCAL2] & 0x20) | 0x15;
        s_registers[CC1101_FSCAL1] = 0x2B;
        s_has_calibrated = true;
      }
      transaction->rx_data[1] = s_state;
    } else if (reg == CC1101_VERSION) {
      transaction->rx_data[1] = s_is_chip_missing ? 0xFF : 0x14;
    } else {
      transaction->rx_data[1] = s_registers[reg];
    }
  } else if (length == 1) {
    switch (reg) {
      case CC1101_SRES:
        memset(s_registers, 0, sizeof(s_registers));
        s_registers[CC1101_MDMCFG2] = 0x02;
        s_registers[CC1101_FSCAL2] = 0x0A;
        s_state = CC1101_MARCSTATE_IDLE;
        s_has_calibrated = false;
        break;
      case CC1101_SIDLE:
        if (!s_is_idle_stuck) s_state = CC1101_MARCSTATE_IDLE;
        break;
      case CC1101_SCAL:
        assert(s_state == CC1101_MARCSTATE_IDLE);
        ++s_calibrations;
        s_calibration_transaction = s_transactions;
        s_calibration_mdmcfg4 = s_registers[CC1101_MDMCFG4];
        s_calibration_test2 = s_registers[CC1101_TEST2];
        s_calibration_test1 = s_registers[CC1101_TEST1];
        if (s_registers[CC1101_TEST0] == 0x09)
          assert(s_registers[CC1101_FSCAL2] & 0x20);
        s_state = 0x08;
        s_calibration_polls = 3;
        s_has_calibrated = false;
        break;
      case CC1101_SRX:
        assert(s_has_calibrated);
        ++s_rx_count;
        s_state = s_is_rx_stuck ? 0x08 : CC1101_MARCSTATE_RX;
        break;
      case CC1101_STX:
        assert(s_has_calibrated);
        s_state = CC1101_MARCSTATE_TX;
        if (s_registers[CC1101_TXBYTES]) {
          s_packet_polls = 3;
          if (s_is_packet_underflow) s_registers[CC1101_TXBYTES] = 0x80;
        }
        break;
      case CC1101_SFTX:
        s_registers[CC1101_TXBYTES] = 0;
        s_packet_polls = 0;
        break;
      default: break;
    }
  } else {
    if (reg == CC1101_TXFIFO) {
      assert(s_state == CC1101_MARCSTATE_IDLE);
      s_registers[CC1101_TXBYTES] += length - 1;
    } else if (reg == CC1101_PATABLE) {
      assert(length == 9);
      memcpy(s_pa, tx + 1, sizeof(s_pa));
    } else {
      assert(s_state == CC1101_MARCSTATE_IDLE);
      for (size_t i = 1; i < length; ++i) {
        s_registers[reg + i - 1] = tx[i];
        s_register_writes[reg + i - 1] = s_transactions;
      }
    }
  }
  return ESP_OK;
}

esp_err_t spi_device_polling_transmit(spi_device_handle_t handle, spi_transaction_t *transaction) {
  assert(atomic_load(&s_scan_bus_owner) == xTaskGetCurrentTaskHandle());
  return spi_device_transmit(handle, transaction);
}

static void reset_test(void) {
  memset(s_registers, 0, sizeof(s_registers));
  memset(s_pa, 0, sizeof(s_pa));
  s_cc1101_spi = (void *)1;
  s_is_initialized = true;
  s_is_tuned = false;
  s_current_freq_hz = 433920000;
  s_current_modulation = CC1101_MOD_ASK;
  s_current_pa_dbm = 10;
  s_active_preset_id = 0;
  s_state = CC1101_MARCSTATE_IDLE;
  s_v1 = s_v2 = s_transactions = s_fail_transaction = s_calibration_polls = s_rx_count = 0;
  s_gpio_writes = s_fail_gpio = 0;
  s_time_us = 0;
  s_is_idle_stuck = s_is_calibration_stuck = s_is_rx_stuck = false;
  s_is_lock_failed = s_is_allocation_failed = s_is_gpio_config_failed = false;
  s_is_attach_failed = s_is_chip_missing = s_has_calibrated = false;
  s_error = ESP_OK;
  s_is_packet_stuck = s_is_packet_underflow = false;
  s_packet_polls = 0;
  memset(s_register_writes, 0, sizeof(s_register_writes));
  s_calibrations = s_calibration_transaction = 0;
  s_calibration_mdmcfg4 = s_calibration_test2 = s_calibration_test1 = 0;
}

static void check_filter_readback(uint8_t test2, uint8_t test1) {
  uint8_t observed = 0;
  assert(cc1101_get_register(CC1101_TEST2, &observed) == ESP_OK && observed == test2);
  assert(cc1101_get_register(CC1101_TEST1, &observed) == ESP_OK && observed == test1);
}

static void test_filter_bandwidth(void) {
  static const uint32_t WIDTHS_HZ[] = {812500, 650000, 541666, 464285, 406250, 325000,
                                      270833, 232142, 203125, 162500, 135416, 116071,
                                      101562, 81250, 67708, 58035};
  static const uint8_t PRESET_TEST2[] = {0, 0x81, 0x88, 0x81, 0x81, 0x88, 0x88};
  static const uint8_t PRESET_TEST1[] = {0, 0x35, 0x31, 0x35, 0x35, 0x31, 0x31};
  for (int preset = 1; preset < CC1101_PRESET_COUNT; ++preset) {
    reset_test();
    assert(cc1101_set_preset(preset, 433920000) == ESP_OK);
    check_filter_readback(PRESET_TEST2[preset], PRESET_TEST1[preset]);
    assert(s_calibrations == 1 && s_calibration_test2 == PRESET_TEST2[preset]);
    assert(s_calibration_test1 == PRESET_TEST1[preset]);
    assert(s_calibration_mdmcfg4 == s_registers[CC1101_MDMCFG4]);
  }
  for (unsigned width = 0; width < sizeof(WIDTHS_HZ) / sizeof(WIDTHS_HZ[0]); ++width) {
    uint8_t test2 = width < 5 ? 0x88 : 0x81;
    uint8_t test1 = width < 5 ? 0x31 : 0x35;
    reset_test();
    cc1101_radio_config_t config, observed;
    assert(cc1101_config_from_preset(CC1101_PRESET_OOK_270KHZ, &config) == ESP_OK);
    config.mdmcfg4 = (uint8_t)((width << 4) | (config.mdmcfg4 & 15));
    assert(cc1101_config_value(&config, CC1101_CONFIG_BANDWIDTH) == WIDTHS_HZ[width]);
    assert(cc1101_set_radio_config(&config, 433920000) == ESP_OK);
    assert(cc1101_get_radio_config(&observed) == ESP_OK && observed.mdmcfg4 == config.mdmcfg4);
    check_filter_readback(test2, test1);
    assert(s_calibrations == 1 && s_calibration_mdmcfg4 == config.mdmcfg4);
    assert(s_calibration_test2 == test2 && s_calibration_test1 == test1);
    assert(s_register_writes[CC1101_TEST2] < s_calibration_transaction);
    assert(s_register_writes[CC1101_TEST1] < s_calibration_transaction);
    assert(s_registers[CC1101_AGCCTRL2] == 0x03 && s_registers[CC1101_AGCCTRL1] == 0);
    assert(s_registers[CC1101_AGCCTRL0] == 0x40 && s_registers[CC1101_FIFOTHR] == 0x47);
    for (unsigned rate = 0; rate < 16; ++rate) {
      reset_test();
      memset(s_registers, 0xA5, sizeof(s_registers));
      s_registers[CC1101_MDMCFG4] = (uint8_t)rate;
      uint8_t before[256];
      memcpy(before, s_registers, sizeof(before));
      assert(cc1101_set_rx_bandwidth((float)WIDTHS_HZ[width] / 1000.0f) == ESP_OK);
      assert(s_registers[CC1101_MDMCFG4] == ((width << 4) | rate));
      check_filter_readback(test2, test1);
      for (unsigned reg = 0; reg < sizeof(before); ++reg)
        if (reg != CC1101_MDMCFG4 && reg != CC1101_TEST2 && reg != CC1101_TEST1)
          assert(s_registers[reg] == before[reg]);
      assert(s_calibrations == 0 && s_rx_count == 0 && s_gpio_writes == 0 && s_time_us == 0);
    }
  }
  for (int preset = CC1101_PRESET_OOK_270KHZ; preset <= CC1101_PRESET_OOK_650KHZ; ++preset) {
    reset_test();
    assert(cc1101_set_preset(preset, 433920000) == ESP_OK);
    unsigned failures[] = {s_register_writes[CC1101_TEST2], s_register_writes[CC1101_TEST1]};
    for (unsigned i = 0; i < sizeof(failures) / sizeof(failures[0]); ++i) {
      reset_test();
      s_fail_transaction = failures[i];
      assert(cc1101_set_preset(preset, 433920000) == ESP_FAIL);
      assert(s_transactions == failures[i] && !s_is_tuned && s_active_preset_id == 0);
      assert(s_calibrations == 0 && s_rx_count == 0);
    }
  }
  for (unsigned failure = 1; failure <= 4; ++failure) {
    reset_test();
    s_fail_transaction = failure;
    assert(cc1101_set_rx_bandwidth(650.0f) == ESP_FAIL && s_transactions == failure);
    assert(s_calibrations == 0 && s_rx_count == 0);
  }
  reset_test();
  uint8_t unchanged = 0xA5;
  s_fail_transaction = 1;
  assert(cc1101_get_register(CC1101_TEST2, &unchanged) == ESP_FAIL && unchanged == 0xA5);
}

static void test_paths(void) {
  // Unit 02018913 integration policy, docs/cc1101: 900-928 MHz retains RF2, not nominal RF3.
  const struct { uint32_t frequency; unsigned path, v1, v2; uint8_t pa; } cases[] = {
      {300000000, 1, 0, 0, 0xC2}, {315000000, 1, 0, 0, 0xC2}, {348000000, 1, 0, 0, 0xC2},
      {387000000, 2, 0, 1, 0xC0}, {433920000, 2, 0, 1, 0xC0}, {464000000, 2, 0, 1, 0xC0},
      {779000000, 4, 1, 1, 0xC5}, {868350000, 4, 1, 1, 0xC5}, {899999999, 4, 1, 1, 0xC5},
      {900000000, 2, 0, 1, 0xC3}, {915000000, 2, 0, 1, 0xC3}, {928000000, 2, 0, 1, 0xC3},
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    reset_test();
    s_state = CC1101_MARCSTATE_TX;
    assert(cc1101_rf_path_for_frequency(cases[i].frequency) == cases[i].path);
    cc1101_set_frequency(cases[i].frequency);
    assert(s_error == ESP_OK && s_is_tuned && s_has_calibrated);
    assert(s_state == CC1101_MARCSTATE_IDLE && s_v1 == cases[i].v1 && s_v2 == cases[i].v2);
    uint32_t word = (s_registers[CC1101_FREQ2] << 16) | (s_registers[CC1101_FREQ1] << 8) |
                    s_registers[CC1101_FREQ0];
    double actual = word * 26000000.0 / 65536.0;
    assert(actual <= cases[i].frequency && cases[i].frequency - actual < 397.0);
    assert(s_pa[0] == 0 && s_pa[1] == cases[i].pa);
    assert(s_registers[CC1101_FSCTRL0] == 0);
    cc1101_set_modulation(CC1101_MOD_2FSK);
    assert(s_error == ESP_OK && s_pa[0] == cases[i].pa && s_pa[1] == 0);
    if (cases[i].frequency >= 779000000) {
      cc1101_set_pa(0);
      assert(s_error == ESP_OK && s_pa[0] == (cases[i].frequency < 900000000 ? 0x50 : 0x8E));
    }
  }
  const uint32_t invalid[] = {0, 299999999, 348000001, 386999999, 464000001, 778999999,
                              928000001, UINT32_MAX};
  for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
    reset_test();
    cc1101_set_frequency(invalid[i]);
    assert(s_error == ESP_ERR_INVALID_ARG && s_transactions == 0 && s_gpio_writes == 0);
  }
  // Keep the four-branch truth table covered even though auto-tuning does not select RF3.
  const uint32_t levels[][2] = {{0, 0}, {0, 1}, {1, 0}, {1, 1}};
  uint32_t a, b;
  for (unsigned path = CC1101_RF_PATH_1; path < CC1101_RF_PATH_COUNT; ++path) {
    assert(cc1101_rf_path_levels(path, &a, &b));
    assert(a == levels[path - 1][0] && b == levels[path - 1][1]);
  }
  assert(!cc1101_rf_path_levels(CC1101_RF_PATH_NONE, &a, &b));
  assert(!cc1101_rf_path_levels(CC1101_RF_PATH_COUNT, &a, &b));
  assert(!cc1101_rf_path_levels(CC1101_RF_PATH_1, NULL, &b));
  assert(!cc1101_rf_path_levels(CC1101_RF_PATH_1, &a, NULL));
}

static void test_presets(void) {
  const uint8_t bandwidth[] = {0, 0x60, 0x10, 0x60, 0x60, 0x20, 0x00};
  const uint8_t deviation[] = {0, 0x15, 0x15, 0x04, 0x47, 0x57, 0x47};
  for (int preset = 1; preset < CC1101_PRESET_COUNT; ++preset) {
    reset_test();
    cc1101_set_preset(preset, 433920000);
    assert(s_error == ESP_OK && s_active_preset_id == preset && s_rx_count == 1);
    assert(s_state == CC1101_MARCSTATE_RX && s_registers[CC1101_FSCAL1] == 0x2B);
    assert(s_registers[CC1101_FSCAL3] == 0xEA && s_registers[CC1101_TEST0] == 0x09);
    assert((s_registers[CC1101_MDMCFG4] & 0xF0) == bandwidth[preset]);
    assert(s_registers[CC1101_DEVIATN] == deviation[preset]);
    assert(s_registers[CC1101_BSCFG] == (preset <= 4 ? 0x6C : 0x1C));
    bool is_flipper_am = preset == 1 || preset == 2;
    bool is_flipper_fm = preset == 3 || preset == 4;
    assert((s_registers[CC1101_MDMCFG2] & 7) == (is_flipper_fm ? 4 : 0));
    bool is_fsk = preset >= 3 && preset <= 5;
    assert(s_registers[CC1101_FOCCFG] == (is_fsk ? 0x16 : is_flipper_am ? 0x18 : 0x14));
    assert(s_registers[CC1101_FREND1] == (is_flipper_am ? 0xB6 : 0x56));
    assert(s_registers[CC1101_AGCCTRL2] == (preset == 1 ? 0x03 : preset <= 4 ? 0x07 : 0xC7));
    assert(s_registers[CC1101_AGCCTRL0] == (preset == 1 ? 0x40 : 0x91));
    assert(s_registers[CC1101_FIFOTHR] == (preset == 1 ? 0x47 : 0x07));
    assert(s_registers[CC1101_PKTCTRL0] == 0x32);
    assert(s_registers[CC1101_PKTCTRL1] == (preset <= 4 ? 0x04 : 0));
    assert(s_registers[CC1101_IOCFG0] == 0x0D && s_registers[CC1101_IOCFG2] == 0x2E);
    double rate = (256 + s_registers[CC1101_MDMCFG3]) *
                  (1U << (s_registers[CC1101_MDMCFG4] & 15)) * 26000000.0 / 268435456.0;
    assert(fabs(rate - (is_flipper_am ? 3793.72 : 4797.94)) < 0.01);
    cc1101_enter_tx_mode();
    assert(s_error == ESP_OK && s_state == CC1101_MARCSTATE_TX);
    cc1101_set_preset(CC1101_PRESET_IDLE, 0);
    assert(s_state == CC1101_MARCSTATE_IDLE && s_active_preset_id == 0);
  }
  reset_test();
  cc1101_set_preset(CC1101_PRESET_COUNT, 433920000);
  assert(s_error == ESP_ERR_INVALID_ARG && s_transactions == 0);
  reset_test();
  cc1101_set_preset(CC1101_PRESET_OOK_270KHZ, 315000000);
  assert(s_error == ESP_OK && s_registers[CC1101_TEST0] == 0x0B);
  cc1101_set_preset(CC1101_PRESET_OOK_270KHZ, 868350000);
  assert(s_error == ESP_OK && s_registers[CC1101_TEST0] == 0x09 && s_v1 == 1 && s_v2 == 1);
}

static void test_preset_transitions(void) {
  uint8_t expected[CC1101_PRESET_COUNT][CC1101_TEST0 + 1];
  for (int preset = 1; preset < CC1101_PRESET_COUNT; ++preset) {
    reset_test();
    assert(cc1101_set_preset(preset, 433920000) == ESP_OK);
    memcpy(expected[preset], s_registers, sizeof(expected[preset]));
  }
  for (int from = 1; from < CC1101_PRESET_COUNT; ++from) {
    for (int to = 1; to < CC1101_PRESET_COUNT; ++to) {
      reset_test();
      assert(cc1101_set_preset(from, 915000000) == ESP_OK);
      assert(cc1101_set_preset(CC1101_PRESET_IDLE, 0) == ESP_OK);
      // Simulate diagnostic/manual settings before selecting another complete preset.
      assert(cc1101_set_data_rate(100000) == ESP_OK);
      assert(cc1101_set_deviation(100) == ESP_OK);
      cc1101_set_manchester(true);
      cc1101_set_fec(true);
      cc1101_set_dc_filter_off(true);
      assert(cc1101_set_preset(to, 433920000) == ESP_OK);
      assert(memcmp(expected[to], s_registers, sizeof(expected[to])) == 0);
      assert(s_v1 == 0 && s_v2 == 1);
      bool is_fsk = to >= 3 && to <= 5;
      assert(s_pa[is_fsk ? 0 : 1] == 0xC0 && s_pa[is_fsk ? 1 : 0] == 0);
      assert(cc1101_get_active_preset_id() == to);
    }
  }
}

static void test_math(void) {
  reset_test();
  s_registers[CC1101_MDMCFG4] = 0x0B;
  cc1101_set_rx_bandwidth(100);
  assert(s_registers[CC1101_MDMCFG4] == 0xCB);
  s_registers[CC1101_MDMCFG1] = 0xAC;
  cc1101_set_chsp(200);
  assert(s_error == ESP_OK && (s_registers[CC1101_MDMCFG1] & 0xFC) == 0xAC);
  double spacing = (256 + s_registers[CC1101_MDMCFG0]) *
                   (1U << (s_registers[CC1101_MDMCFG1] & 3)) * 26000000.0 / 262144.0;
  assert(fabs(spacing - 200000) < 200);
  for (unsigned e = 0; e < 15; ++e) {
    float target = 511.75f * (1U << e) * 26000000.0f / 268435456.0f;
    cc1101_set_data_rate(target);
    assert((s_registers[CC1101_MDMCFG4] & 15) == e + 1);
    assert(s_registers[CC1101_MDMCFG3] == 0);
  }
  cc1101_set_data_rate(FLT_MAX);
  assert((s_registers[CC1101_MDMCFG4] & 15) == 15 && s_registers[CC1101_MDMCFG3] == 255);
  cc1101_set_data_rate(FLT_MIN);
  assert((s_registers[CC1101_MDMCFG4] & 15) == 0 && s_registers[CC1101_MDMCFG3] == 0);
  cc1101_set_deviation(FLT_MAX);
  assert(s_registers[CC1101_DEVIATN] == 0x77);
  cc1101_set_deviation(FLT_MIN);
  assert(s_registers[CC1101_DEVIATN] == 0);
  cc1101_set_chsp(FLT_MAX);
  assert((s_registers[CC1101_MDMCFG1] & 3) == 3 && s_registers[CC1101_MDMCFG0] == 255);
  cc1101_set_chsp(FLT_MIN);
  assert((s_registers[CC1101_MDMCFG1] & 3) == 0 && s_registers[CC1101_MDMCFG0] == 0);
  cc1101_set_rx_bandwidth(FLT_MAX);
  assert((s_registers[CC1101_MDMCFG4] & 0xF0) == 0);
  cc1101_set_rx_bandwidth(FLT_MIN);
  assert((s_registers[CC1101_MDMCFG4] & 0xF0) == 0xF0);
  const float invalid[] = {0, -1, NAN, INFINITY};
  esp_err_t (*setters[])(float) = {cc1101_set_rx_bandwidth, cc1101_set_data_rate,
                            cc1101_set_deviation, cc1101_set_chsp};
  for (size_t i = 0; i < sizeof(setters) / sizeof(setters[0]); ++i) {
    for (size_t j = 0; j < sizeof(invalid) / sizeof(invalid[0]); ++j) {
      reset_test();
      setters[i](invalid[j]);
      assert(s_error == ESP_ERR_INVALID_ARG && s_transactions == 0);
    }
  }
}

static void test_custom_config(void) {
  reset_test();
  cc1101_radio_config_t config, observed;
  assert(cc1101_config_from_preset(CC1101_PRESET_OOK_270KHZ, &config) == ESP_OK);
  assert(cc1101_config_value(&config, CC1101_CONFIG_BANDWIDTH) == 270833);
  assert(cc1101_config_value(&config, CC1101_CONFIG_DATA_RATE) == 3794);
  assert(!cc1101_config_is_custom(&config) && !cc1101_config_is_fsk(&config));
  assert(cc1101_config_step(&config, CC1101_CONFIG_DEVIATION, 1) == ESP_ERR_NOT_SUPPORTED);
  assert(!cc1101_config_is_custom(&config));
  assert(cc1101_config_step(&config, CC1101_CONFIG_LNA_GAIN, 1) == ESP_OK);
  assert(config.agcctrl2 == 0x0B);
  assert(cc1101_config_step(&config, CC1101_CONFIG_DVGA_GAIN, 1) == ESP_OK);
  assert(config.agcctrl2 == 0x4B);
  assert(cc1101_config_step(&config, CC1101_CONFIG_BANDWIDTH, 1) == ESP_OK);
  assert(cc1101_config_value(&config, CC1101_CONFIG_DATA_RATE) == 3794);
  assert(cc1101_config_value(&config, CC1101_CONFIG_BANDWIDTH) == 325000);
  for (unsigned i = 0; i < 26; ++i) {
    uint32_t before = cc1101_config_value(&config, CC1101_CONFIG_DATA_RATE);
    assert(cc1101_config_step(&config, CC1101_CONFIG_DATA_RATE, 1) == ESP_OK);
    assert(cc1101_config_value(&config, CC1101_CONFIG_DATA_RATE) != before);
    assert(cc1101_config_value(&config, CC1101_CONFIG_BANDWIDTH) == 325000);
    assert(cc1101_config_validate(&config) == ESP_OK);
  }
  assert(cc1101_config_is_custom(&config));
  assert(cc1101_set_radio_config(&config, 915000000) == ESP_OK);
  assert(cc1101_get_radio_config(&observed) == ESP_OK);
  assert(observed.mdmcfg4 == config.mdmcfg4 && observed.mdmcfg3 == config.mdmcfg3);
  assert(observed.deviatn == config.deviatn && observed.agcctrl2 == config.agcctrl2);
  assert(s_v1 == 0 && s_v2 == 1 && s_registers[CC1101_FSCAL1] == 0x2B);
  assert(s_registers[CC1101_AGCCTRL0] == 0x40);
  unsigned transactions = s_transactions;
  config.deviatn |= 0x80;
  assert(cc1101_set_radio_config(&config, 433920000) == ESP_ERR_INVALID_ARG);
  assert(s_transactions == transactions);
  assert(cc1101_config_from_preset(CC1101_PRESET_2FSK_47KHZ, &config) == ESP_OK);
  assert(cc1101_config_step(&config, CC1101_CONFIG_DEVIATION, -1) == ESP_OK);
  assert(config.deviatn == 0x46);
  reset_test();
  assert(cc1101_set_radio_config(&config, 433920000) == ESP_OK);
  unsigned total = s_transactions;
  for (unsigned failure = 1; failure <= total; ++failure) {
    reset_test(); s_fail_transaction = failure;
    assert(cc1101_set_radio_config(&config, 433920000) == ESP_FAIL);
    assert(!s_is_tuned && s_active_preset_id == CC1101_PRESET_IDLE);
  }
  reset_test();
  assert(cc1101_set_radio_config(&config, 433920000) == ESP_OK);
  assert(cc1101_set_preset(CC1101_PRESET_OOK_650KHZ, 433920000) == ESP_OK);
  assert(cc1101_get_radio_config(&observed) == ESP_OK && !cc1101_config_is_custom(&observed));
  observed.agcctrl2 = 0xAB;
  s_fail_transaction = s_transactions + 1;
  assert(cc1101_get_radio_config(&observed) == ESP_FAIL && observed.agcctrl2 == 0xAB);
}

static void test_vco_thresholds(void) {
  const uint32_t thresholds[] = {322880000, 430500000, 861000000};
  for (size_t i = 0; i < sizeof(thresholds) / sizeof(thresholds[0]); ++i) {
    reset_test();
    cc1101_set_frequency(thresholds[i]);
    assert(s_error == ESP_OK && s_registers[CC1101_TEST0] == 0x09);
    assert(s_registers[CC1101_FSCAL2] & 0x20);
    cc1101_set_frequency(thresholds[i] - 1);
    assert(s_error == ESP_OK && s_registers[CC1101_TEST0] == 0x0B);
  }
}

static void test_failures(void) {
  reset_test();
  cc1101_set_preset(CC1101_PRESET_OOK_270KHZ, 433920000);
  unsigned total = s_transactions;
  for (unsigned failure = 1; failure <= total; ++failure) {
    reset_test();
    s_fail_transaction = failure;
    cc1101_set_preset(CC1101_PRESET_OOK_270KHZ, 433920000);
    assert(s_error == ESP_FAIL && !s_is_tuned && s_active_preset_id == 0);
    assert(s_state != CC1101_MARCSTATE_RX && s_state != CC1101_MARCSTATE_TX);
    unsigned rx_count = s_rx_count;
    cc1101_enter_rx_mode();
    cc1101_enter_tx_mode();
    assert(s_rx_count == rx_count && s_state != CC1101_MARCSTATE_TX);
  }
  reset_test(); s_state = CC1101_MARCSTATE_RX; s_is_idle_stuck = true;
  cc1101_set_frequency(868350000);
  assert(s_error == ESP_ERR_TIMEOUT && s_gpio_writes == 0 && s_time_us <= 101000);
  reset_test(); s_is_calibration_stuck = true;
  cc1101_set_preset(CC1101_PRESET_OOK_270KHZ, 868350000);
  assert(s_error == ESP_ERR_TIMEOUT && !s_is_tuned && s_rx_count == 0 && s_time_us < 110000);
  reset_test(); s_is_rx_stuck = true;
  cc1101_set_preset(CC1101_PRESET_OOK_270KHZ, 868350000);
  assert(s_error == ESP_ERR_TIMEOUT && !s_is_tuned && s_state == CC1101_MARCSTATE_IDLE);
  reset_test(); s_is_lock_failed = true;
  cc1101_set_frequency(433920000);
  assert(s_error == ESP_ERR_TIMEOUT && s_transactions == 0 && s_gpio_writes == 0);
  for (unsigned pin = 1; pin <= 2; ++pin) {
    reset_test(); s_fail_gpio = pin;
    cc1101_set_frequency(433920000);
    assert(s_error == ESP_FAIL && !s_is_tuned && !s_has_calibrated);
  }
  reset_test(); s_is_allocation_failed = true;
  cc1101_set_frequency(433920000);
  assert(s_error == ESP_ERR_NO_MEM && !s_is_tuned && !s_has_calibrated);
}

static void test_initialization(void) {
  for (unsigned failure = 0; failure < 4; ++failure) {
    reset_test(); s_cc1101_spi = NULL; s_is_initialized = false;
    s_is_gpio_config_failed = failure == 1;
    s_is_attach_failed = failure == 2;
    s_is_chip_missing = failure == 3;
    cc1101_init();
    assert(cc1101_is_initialized() == (failure == 0));
    assert((s_error == ESP_OK) == (failure == 0));
    s_is_gpio_config_failed = s_is_attach_failed = s_is_chip_missing = false;
    s_error = ESP_OK;
    cc1101_init();
    assert(s_error == ESP_OK && cc1101_is_initialized() && s_is_tuned);
    s_is_chip_missing = true;
    assert(cc1101_recover() == ESP_ERR_NOT_FOUND && !cc1101_is_initialized());
  }
}

static void test_packets(void) {
  const uint8_t packet[] = {1, 2, 3};
  reset_test();
  assert(cc1101_set_frequency(433920000) == ESP_OK);
  assert(cc1101_send_data(NULL, 3) == ESP_ERR_INVALID_ARG);
  assert(cc1101_send_data(packet, 0) == ESP_ERR_INVALID_ARG);
  assert(cc1101_send_data(packet, 62) == ESP_ERR_INVALID_ARG);
  s_registers[CC1101_PKTCTRL0] = 0x32;
  assert(cc1101_send_data(packet, sizeof(packet)) == ESP_ERR_NOT_SUPPORTED);
  s_registers[CC1101_PKTCTRL0] = 1;
  s_error = ESP_OK;
  unsigned before = s_transactions;
  assert(cc1101_send_data(packet, sizeof(packet)) == ESP_OK);
  unsigned transfers = s_transactions - before;
  assert(s_state == CC1101_MARCSTATE_IDLE && s_registers[CC1101_TXBYTES] == 0);
  for (unsigned i = 1; i <= transfers; ++i) {
    reset_test();
    assert(cc1101_set_frequency(433920000) == ESP_OK);
    s_registers[CC1101_PKTCTRL0] = 1;
    s_fail_transaction = s_transactions + i;
    assert(cc1101_send_data(packet, sizeof(packet)) == ESP_FAIL);
  }
  reset_test();
  assert(cc1101_set_frequency(433920000) == ESP_OK);
  s_registers[CC1101_PKTCTRL0] = 1;
  s_is_packet_stuck = true;
  int64_t before_time = s_time_us;
  assert(cc1101_send_data(packet, sizeof(packet)) == ESP_ERR_TIMEOUT);
  assert(s_time_us - before_time >= 2000000 && s_time_us - before_time <= 2001000);
  assert(s_state == CC1101_MARCSTATE_IDLE && s_registers[CC1101_TXBYTES] == 0);
  s_is_packet_stuck = false;
  s_is_packet_underflow = true;
  assert(cc1101_send_data(packet, sizeof(packet)) == ESP_FAIL);
  assert(s_state == CC1101_MARCSTATE_IDLE && s_registers[CC1101_TXBYTES] == 0);
  uint8_t value = 42;
  s_fail_transaction = s_transactions + 1;
  assert(cc1101_get_register(CC1101_RSSI | 0x40, &value) == ESP_FAIL && value == 42);
  assert(cc1101_get_register(CC1101_RSSI, NULL) == ESP_ERR_INVALID_ARG);
}

static void test_scan_rssi(void) {
  reset_test();
  float dbm = 42;
  assert(cc1101_scan_rssi(315000000, NULL) == ESP_ERR_INVALID_ARG);
  assert(cc1101_scan_rssi(500000000, &dbm) == ESP_ERR_INVALID_ARG);
  s_registers[CC1101_RSSI] = 200;
  assert(cc1101_scan_rssi(315000000, &dbm) == ESP_OK);
  assert(dbm == cc1101_convert_rssi(200) && s_rx_count == 1);
  assert(atomic_load(&s_scan_bus_owner) == NULL && !s_bus_locked);
  unsigned transactions = s_transactions;
  for (unsigned i = 1; i <= transactions; ++i) {
    reset_test(); s_fail_transaction = i; dbm = 42;
    assert(cc1101_scan_rssi(315000000, &dbm) == ESP_FAIL);
    assert(dbm == 42 && atomic_load(&s_scan_bus_owner) == NULL && !s_bus_locked);
  }
  reset_test(); s_is_lock_failed = true;
  assert(cc1101_scan_rssi(315000000, &dbm) == ESP_ERR_TIMEOUT);
  assert(atomic_load(&s_scan_bus_owner) == NULL && !s_bus_locked);
  reset_test(); s_is_calibration_stuck = true;
  assert(cc1101_scan_rssi(315000000, &dbm) == ESP_ERR_TIMEOUT);
  assert(atomic_load(&s_scan_bus_owner) == NULL && !s_bus_locked);
}

static void test_diagnostic_rf_path(void) {
  const uint32_t frequencies[] = {315000000, 433920000, 868350000, 915000000};
  const uint32_t automatic_v1[] = {0, 0, 1, 0};
  const uint32_t automatic_v2[] = {0, 1, 1, 1};
  for (unsigned f = 0; f < 4; ++f) {
    reset_test();
    assert(cc1101_set_preset(CC1101_PRESET_2FSK_47KHZ, frequencies[f]) == ESP_OK);
    uint8_t before[47], pa_before[8];
    memcpy(before, s_registers, sizeof(before));
    memcpy(pa_before, s_pa, sizeof(pa_before));
    int requested_pa = s_current_pa_dbm;
    unsigned calibrations = s_calibrations;
    for (uint8_t path = 1; path <= 4; ++path) {
      s_state = CC1101_MARCSTATE_RX;
      int64_t start = s_time_us;
      assert(cc1101_diag_select_rf_path(path) == ESP_OK);
      assert(s_state == CC1101_MARCSTATE_IDLE && s_time_us - start >= 5);
      assert(s_v1 == (path >= 3) && s_v2 == (path == 2 || path == 4));
      assert(s_current_freq_hz == frequencies[f] && s_current_pa_dbm == requested_pa);
      assert(memcmp(before, s_registers, sizeof(before)) == 0 && memcmp(pa_before, s_pa, sizeof(pa_before)) == 0);
      assert(s_calibrations == calibrations);
      assert(cc1101_diag_select_rf_path(0) == ESP_OK);
      assert(s_v1 == automatic_v1[f] && s_v2 == automatic_v2[f]);
    }
    unsigned transactions = s_transactions, gpio_writes = s_gpio_writes;
    assert(cc1101_diag_select_rf_path(5) == ESP_ERR_INVALID_ARG);
    assert(s_transactions == transactions && s_gpio_writes == gpio_writes);
  }
  for (unsigned pin = 1; pin <= 2; ++pin) {
    reset_test();
    assert(cc1101_set_frequency(433920000) == ESP_OK);
    s_fail_gpio = s_gpio_writes + pin;
    assert(cc1101_diag_select_rf_path(3) == ESP_FAIL);
    s_fail_gpio = 0;
    assert(cc1101_diag_select_rf_path(0) == ESP_OK && s_v1 == 0 && s_v2 == 1);
  }
  for (int pin = 17; pin <= 18; ++pin) {
    reset_test();s_bad_readback_pin = pin;
    assert(cc1101_diag_select_rf_path(3) == ESP_FAIL);
    s_bad_readback_pin = 0;
    assert(cc1101_diag_select_rf_path(0) == ESP_OK);
  }
  reset_test();s_state = CC1101_MARCSTATE_RX;s_is_idle_stuck = true;
  assert(cc1101_diag_select_rf_path(4) == ESP_ERR_TIMEOUT && s_gpio_writes == 0);
  puts("PASS: diagnostic four-path override enters IDLE, settles5us, preserves PA/modem/frequency, restores prototype auto path and propagates GPIO write/readback mismatch/IDLE failures");
}

int main(void) {
  test_diagnostic_rf_path();
  test_filter_bandwidth();
#ifdef CC1101_TEST_FILTER_BANDWIDTH
  test_presets();
  test_preset_transitions();
  test_math();
  test_failures();
  test_initialization();
  test_packets();
  test_scan_rssi();
  puts("PASS: CC1101 TEST2/TEST1 readback; six presets including FSK95; 16 filter widths and 16 rate exponents; 325 kHz boundary; pre-calibration ordering; SPI failures; unrelated registers unchanged");
#else
  test_scan_rssi();
  for (unsigned raw = 0; raw <= UINT8_MAX; ++raw) {
    float expected = (raw >= 128 ? (int)raw - 256 : (int)raw) / 2.0f - 74.0f;
    assert(cc1101_convert_rssi(raw) == expected);
  }
  test_paths();
  test_presets();
  test_preset_transitions();
  test_math();
  test_custom_config();
  test_vco_thresholds();
  test_failures();
  test_initialization();
  test_packets();
  puts("PASS: production CC1101 prototype RF1/RF2/RF4 tuning, four-branch GPIO truth table, modem math, preset ordering, timeouts, SPI/GPIO failures and recovery");
#endif
}
