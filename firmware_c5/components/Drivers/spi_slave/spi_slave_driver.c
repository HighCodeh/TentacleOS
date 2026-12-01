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

#include "spi_slave_driver.h"

#include <stdbool.h>
#include <stdatomic.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_slave.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_memory_utils.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/task.h"
#include "hal/gpio_ll.h"
#include "sdkconfig.h"
#if CONFIG_PM_ENABLE
#include "esp_pm.h"
#include "esp_sleep.h"
#include "board_pins.h"
#endif
#include "soc/soc_caps.h"

#include "pin_def.h"

static const char *TAG = "SPI_SLAVE_DRV";

// The atomic publication below is intentionally target-specific. In this C5
// IDF path, validated DMA buffers need neither heap allocation nor cache sync
// in spi_slave_queue_trans(). Revisit rather than silently porting to a target
// where the driver may allocate or block inside the critical section.
#if !CONFIG_IDF_TARGET_ESP32C5 || !CONFIG_FREERTOS_UNICORE || SOC_CACHE_INTERNAL_MEM_VIA_L1CACHE
#error "SPI paired publication requires single-core C5 without internal-memory cache"
#endif

#define SPI_PAIR_MAX_BYTES 2080u
static portMUX_TYPE s_pair_lock = portMUX_INITIALIZER_UNLOCKED;
static DRAM_ATTR portMUX_TYPE s_setup_diag_lock = portMUX_INITIALIZER_UNLOCKED;
static DRAM_ATTR spi_slave_setup_diag_t s_setup_diag;

#define SPI_PENDING_COUNT    3
#define SPI_RECOVERY_POLL_MS 10
static spi_slave_transaction_t *s_pending[SPI_PENDING_COUNT];
static bool s_has_unknown_owner;
#if CONFIG_PM_ENABLE
#define SPI_SLEEP_MIN_MHZ 80
#define SPI_SLEEP_MAX_MS  1000
static esp_pm_lock_handle_t s_wake_lock;
static _Atomic(TaskHandle_t) s_sleep_task;
static bool s_sleep_ready;
static bool s_wake_held;

static void cs_wakeup(void *arg) {
  (void)arg;
  gpio_intr_disable(GPIO_BRIDGE_CS_PIN);
  TaskHandle_t task = atomic_load(&s_sleep_task);
  if (task != NULL) {
    BaseType_t awakened = pdFALSE;
    vTaskNotifyGiveFromISR(task, &awakened);
    if (awakened)
      portYIELD_FROM_ISR();
  }
}

static esp_err_t init_sleep(void) {
  esp_err_t result = esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "bridge_awake", &s_wake_lock);
  if (result != ESP_OK)
    return result;
  result = esp_pm_lock_acquire(s_wake_lock);
  if (result != ESP_OK)
    return result;
  s_wake_held = true;
  result = gpio_isr_handler_add(GPIO_BRIDGE_CS_PIN, cs_wakeup, NULL);
  if (result != ESP_OK)
    return result;
  result = gpio_wakeup_enable(GPIO_BRIDGE_CS_PIN, GPIO_INTR_LOW_LEVEL);
  if (result != ESP_OK)
    return result;
  result = gpio_intr_disable(GPIO_BRIDGE_CS_PIN);
  if (result != ESP_OK)
    return result;
  result = esp_sleep_enable_gpio_wakeup();
  if (result != ESP_OK)
    return result;
  const esp_pm_config_t config = {.max_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
                                  .min_freq_mhz = SPI_SLEEP_MIN_MHZ,
                                  .light_sleep_enable = true};
  result = esp_pm_configure(&config);
  s_sleep_ready = result == ESP_OK;
  return result;
}
#endif

bool spi_slave_driver_sleep_ready(void) {
#if CONFIG_PM_ENABLE
  return s_sleep_ready;
#else
  return false;
#endif
}

static bool has_pending(void) {
  for (size_t i = 0; i < SPI_PENDING_COUNT; ++i)
    if (s_pending[i])
      return true;
  return false;
}

esp_err_t spi_slave_driver_sleep(uint32_t timeout_ms) {
#if CONFIG_PM_ENABLE
  if (!s_sleep_ready || !s_wake_held || has_pending() || s_has_unknown_owner)
    return ESP_ERR_INVALID_STATE;
  if (timeout_ms == 0 || timeout_ms > SPI_SLEEP_MAX_MS)
    return ESP_ERR_INVALID_ARG;
  esp_err_t result = spi_slave_disable(SPI2_HOST);
  if (result != ESP_OK)
    return result;
  (void)ulTaskNotifyTake(pdTRUE, 0);
  atomic_store(&s_sleep_task, xTaskGetCurrentTaskHandle());
  result = gpio_intr_enable(GPIO_BRIDGE_CS_PIN);
  if (result == ESP_OK && gpio_get_level(GPIO_BRIDGE_CS_PIN) != 0) {
    result = esp_pm_lock_release(s_wake_lock);
    if (result == ESP_OK) {
      s_wake_held = false;
      (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(timeout_ms));
      result = esp_pm_lock_acquire(s_wake_lock);
      s_wake_held = result == ESP_OK;
    }
  }
  gpio_intr_disable(GPIO_BRIDGE_CS_PIN);
  atomic_store(&s_sleep_task, NULL);
  esp_err_t resumed = spi_slave_enable(SPI2_HOST);
  // Re-enabling SPI also restores its APB lock, even if our guard failed.
  if (result != ESP_OK)
    return result;
  return resumed;
#else
  (void)timeout_ms;
  return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t spi_slave_driver_deep_sleep(void) {
#if CONFIG_PM_ENABLE
  if (!s_sleep_ready || !s_wake_held || has_pending() || s_has_unknown_owner)
    return ESP_ERR_INVALID_STATE;
  esp_err_t error = spi_slave_disable(SPI2_HOST);
  if (error != ESP_OK)
    return error;
  error = board_pins_prepare_deep_sleep();
  if (error == ESP_OK)
    error = esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  if (error == ESP_OK) {
    ESP_LOGI(TAG, "Native deep sleep; P4 reset pulse wakes C5");
    esp_deep_sleep_start();
  }
  esp_err_t restored = board_pins_cancel_deep_sleep();
  esp_err_t wake = esp_sleep_enable_gpio_wakeup();
  esp_err_t resumed = spi_slave_enable(SPI2_HOST);
  if (restored != ESP_OK)
    return restored;
  if (wake != ESP_OK)
    return wake;
  return resumed != ESP_OK ? resumed : error;
#else
  return ESP_ERR_NOT_SUPPORTED;
#endif
}

static bool release_pending(spi_slave_transaction_t *trans) {
  for (size_t i = 0; i < SPI_PENDING_COUNT; ++i) {
    if (trans && s_pending[i] == trans) {
      s_pending[i] = NULL;
      return true;
    }
  }
  s_has_unknown_owner = true;
  return false;
}

static esp_err_t queue_tracked(spi_slave_transaction_t *trans) {
  if (s_has_unknown_owner)
    return ESP_ERR_INVALID_STATE;
  size_t slot = SPI_PENDING_COUNT;
  for (size_t i = 0; i < SPI_PENDING_COUNT; ++i) {
    if (s_pending[i] == trans)
      return ESP_ERR_INVALID_STATE;
    if (!s_pending[i])
      slot = i;
  }
  if (slot == SPI_PENDING_COUNT)
    return ESP_ERR_NO_MEM;
  esp_err_t ret = spi_slave_queue_trans(SPI2_HOST, trans, 0);
  if (ret == ESP_OK)
    s_pending[slot] = trans;
  return ret;
}

esp_err_t spi_slave_driver_recover(uint32_t timeout_ms) {
  if (s_has_unknown_owner)
    return ESP_ERR_INVALID_STATE;
  int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
  while (has_pending()) {
    if (esp_timer_get_time() >= deadline)
      return ESP_ERR_TIMEOUT;
    spi_slave_transaction_t *result = NULL;
    esp_err_t ret = spi_slave_get_trans_result(SPI2_HOST, &result, 0);
    if (ret == ESP_ERR_TIMEOUT) {
      vTaskDelay(pdMS_TO_TICKS(SPI_RECOVERY_POLL_MS));
      continue;
    }
    if (ret != ESP_OK)
      return ret;
    if (!release_pending(result))
      return ESP_ERR_INVALID_RESPONSE;
  }
  return ESP_OK;
}

static void IRAM_ATTR post_setup_observe(spi_slave_transaction_t *trans) {
  if (!trans)
    return;
  // IDF invokes this AFTER spi_slave_hal_user_start(). An active CS here is
  // an overlap observation, not proof CS was low when arming began: the
  // master can assert CS in the interval before this register sample. Read
  // the register directly so the callback never depends on flash-resident
  // gpio_get_level(). No payload, allocation, logging or timing wait here.
  bool cs_low = gpio_ll_get_level(GPIO_LL_GET_HW(0), GPIO_BRIDGE_CS_PIN) == 0;
  portENTER_CRITICAL_ISR(&s_setup_diag_lock);
  if (trans->tx_buffer) {
    if (s_setup_diag.tx_armed != UINT32_MAX)
      s_setup_diag.tx_armed++;
    if (cs_low && s_setup_diag.tx_cs_low_after_setup != UINT32_MAX)
      s_setup_diag.tx_cs_low_after_setup++;
  }
  if (trans->rx_buffer) {
    if (s_setup_diag.rx_armed != UINT32_MAX)
      s_setup_diag.rx_armed++;
    if (cs_low && s_setup_diag.rx_cs_low_after_setup != UINT32_MAX)
      s_setup_diag.rx_cs_low_after_setup++;
  }
  portEXIT_CRITICAL_ISR(&s_setup_diag_lock);
}

esp_err_t spi_slave_driver_get_setup_diag(spi_slave_setup_diag_t *out) {
  if (!out)
    return ESP_ERR_INVALID_ARG;
  spi_slave_setup_diag_t snapshot;
  portENTER_CRITICAL(&s_setup_diag_lock);
  snapshot = s_setup_diag;
  portEXIT_CRITICAL(&s_setup_diag_lock);
  // A caller's destination need not be internal RAM. Keep its write outside
  // the interrupt-masked window; the captured values remain one snapshot.
  *out = snapshot;
  return ESP_OK;
}

static bool pair_buffer_valid(const void *data, size_t len) {
  return data && len && len <= SPI_PAIR_MAX_BYTES && !(len & 3u) && esp_ptr_word_aligned(data) &&
         esp_ptr_dma_capable(data);
}

esp_err_t spi_slave_driver_init(void) {
  spi_bus_config_t buscfg = {
      .miso_io_num = GPIO_BRIDGE_MISO_PIN,
      .mosi_io_num = GPIO_BRIDGE_MOSI_PIN,
      .sclk_io_num = GPIO_BRIDGE_SCLK_PIN,
      .quadwp_io_num = -1,
      .quadhd_io_num = -1,
  };

  spi_slave_interface_config_t slvcfg = {
      .mode = 0,
      .spics_io_num = GPIO_BRIDGE_CS_PIN,
      .queue_size = 3,
      .flags = 0,
      .post_setup_cb = post_setup_observe,
  };

  esp_err_t ret = spi_slave_initialize(SPI2_HOST, &buscfg, &slvcfg, SPI_DMA_CH_AUTO);
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "Failed to initialize SPI slave: %s", esp_err_to_name(ret));
    return ret;
  }

  // Successful initialization has no queued transaction yet. Do not clear
  // observations on a failed duplicate init of an already running driver.
  portENTER_CRITICAL(&s_setup_diag_lock);
  s_setup_diag = (spi_slave_setup_diag_t){0};
  portEXIT_CRITICAL(&s_setup_diag_lock);

#if CONFIG_PM_ENABLE
  esp_err_t sleep_result = init_sleep();
  if (sleep_result != ESP_OK)
    ESP_LOGW(TAG, "Sleep unavailable; bridge stays awake: %s", esp_err_to_name(sleep_result));
#endif
  ESP_LOGI(TAG, "SPI slave driver initialized");
  return ESP_OK;
}

esp_err_t spi_slave_driver_transmit(const uint8_t *tx_data, uint8_t *rx_data, size_t len) {
  spi_slave_transaction_t t = {
      .length = len * 8,
      .tx_buffer = tx_data,
      .rx_buffer = rx_data,
  };
  return spi_slave_transmit(SPI2_HOST, &t, portMAX_DELAY);
}

esp_err_t spi_slave_driver_queue(spi_slave_transaction_t *trans,
                                 const uint8_t *tx_data,
                                 uint8_t *rx_data,
                                 size_t len) {
  if (!trans || has_pending() || s_has_unknown_owner)
    return ESP_ERR_INVALID_STATE;
  memset(trans, 0, sizeof(*trans));
  trans->length = len * 8;
  trans->tx_buffer = tx_data;
  trans->rx_buffer = rx_data;
  return queue_tracked(trans);
}

esp_err_t spi_slave_driver_wait(void) {
  spi_slave_transaction_t *result = NULL;
  esp_err_t ret = spi_slave_get_trans_result(SPI2_HOST, &result, portMAX_DELAY);
  if (ret == ESP_OK && !release_pending(result))
    return ESP_ERR_INVALID_RESPONSE;
  return ret;
}

esp_err_t spi_slave_driver_queue_response_and_receive(spi_slave_transaction_t *tx_trans,
                                                      const uint8_t *tx_data,
                                                      size_t tx_len,
                                                      spi_slave_transaction_t *rx_trans,
                                                      uint8_t *rx_data,
                                                      size_t rx_len) {
  // Reject descriptor/length/alignment errors before entering the critical
  // section, avoiding the IDF driver's error-logging paths while interrupts
  // are masked. The queue is initialized once and has three slots; the sole
  // caller has already reaped both prior transactions before entering here.
  if (!tx_trans || !rx_trans || tx_trans == rx_trans || !pair_buffer_valid(tx_data, tx_len) ||
      !pair_buffer_valid(rx_data, rx_len))
    return ESP_ERR_INVALID_ARG;
  uintptr_t tx_addr = (uintptr_t)tx_data, rx_addr = (uintptr_t)rx_data;
  if ((tx_addr <= rx_addr && rx_addr - tx_addr < tx_len) ||
      (rx_addr < tx_addr && tx_addr - rx_addr < rx_len))
    return ESP_ERR_INVALID_ARG;

  if (has_pending() || s_has_unknown_owner)
    return ESP_ERR_INVALID_STATE;
  memset(tx_trans, 0, sizeof(*tx_trans));
  memset(rx_trans, 0, sizeof(*rx_trans));
  tx_trans->length = tx_len * 8;
  tx_trans->tx_buffer = tx_data;
  rx_trans->length = rx_len * 8;
  rx_trans->rx_buffer = rx_data;

  // C5 is single-core: neither task preemption nor the SPI setup ISR can
  // expose the response before the next receive has been queued. These are
  // strictly nonblocking calls; never use portMAX_DELAY within this section.
  portENTER_CRITICAL(&s_pair_lock);
  esp_err_t ret = queue_tracked(tx_trans);
  if (ret == ESP_OK)
    ret = queue_tracked(rx_trans);
  portEXIT_CRITICAL(&s_pair_lock);
  return ret;
}

esp_err_t spi_slave_driver_wait_for_ticks(spi_slave_transaction_t *expected, TickType_t ticks) {
  if (!expected)
    return ESP_ERR_INVALID_ARG;
  spi_slave_transaction_t *result = NULL;
  esp_err_t ret = spi_slave_get_trans_result(SPI2_HOST, &result, ticks);
  if (ret != ESP_OK)
    return ret;
  if (!release_pending(result) || result != expected)
    return ESP_ERR_INVALID_RESPONSE;
  if (result->trans_len != expected->length)
    return ESP_ERR_INVALID_SIZE;
  return ESP_OK;
}

void spi_slave_driver_set_irq(int level) {
  (void)level; // V2.03 has no IRQ trace.
}

esp_err_t spi_slave_driver_wait_for(spi_slave_transaction_t *expected) {
  return spi_slave_driver_wait_for_ticks(expected, portMAX_DELAY);
}
