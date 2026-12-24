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

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef int esp_err_t;
typedef void *TaskHandle_t;
typedef struct { uint8_t length; } spi_header_t;
enum { ESP_OK, ESP_FAIL, ESP_ERR_INVALID_STATE, ESP_ERR_NOT_SUPPORTED, ESP_ERR_TIMEOUT, ESP_ERR_NO_MEM, ESP_ERR_INVALID_RESPONSE, ESP_ERR_INVALID_CRC };
enum { SPI_ID_SYSTEM_PING, SPI_ID_SYSTEM_PROTO_VERSION, SPI_ID_SYSTEM_VERSION };
#define SPI_PROTOCOL_VERSION 2
#define SPI_BRIDGE_MODE_POLL 0
#define SPI_OTA_TRANSPORT_SPI 0
#define SYS_PRIO_SERVICE_LO 4
#define SYS_CORE_RADIO 0
#define pdPASS 1
#define pdMS_TO_TICKS(ms) (ms)
#define FIRMWARE_VERSION "test"
#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
#define ESP_LOGI(tag, ...) ((void)(tag))
static int64_t now = 10000000;
static bool alive = true, permitted = true, exclusive;
static int resets, lost, probes, begins, reconciles;
#define TEST_SLOW_BOOT_US 4059000
#define TEST_LONG_BOOT_US 20000000
#define TEST_US_PER_MS 1000
#define TEST_RETRY_MS 500
#define TEST_LINK_DOWN_PROBES 3
#define TEST_PHYSICAL_RESET_PROBES 5
static bool s_is_disabled, s_disable_during_wait;
static int s_protocol_checks;
static int64_t s_boot_duration_us, s_ready_at_us;
static esp_err_t s_protocol_result;
static esp_err_t ping_result, begin_result, reset_result, board_result;
static uint16_t peer_version = SPI_PROTOCOL_VERSION;
int64_t esp_timer_get_time(void) { return now; }
void vTaskDelay(int ticks) {
  now += (int64_t)ticks * 1000;
  if (s_disable_during_wait && ticks == TEST_RETRY_MS) s_is_disabled = true;
}
int xTaskCreatePinnedToCore(void (*fn)(void *), const char *name, int stack, void *arg,
                           int priority, TaskHandle_t *out, int core) { *out = (void *)1; return pdPASS; }
esp_err_t spi_bridge_master_init_mode(int mode) { return ESP_OK; }
esp_err_t board_service_init(void) { return ESP_OK; }
esp_err_t c5_flasher_init(void) { return ESP_OK; }
esp_err_t c5_flasher_update(const uint8_t *data, uint32_t size, uint8_t transport) { return ESP_OK; }
void led_signal_info(void) {}
void led_signal_error(void) {}
bool spi_bridge_is_alive(void) { return alive; }
void spi_bridge_set_alive(bool value) { alive = value; }
bool spi_bridge_recovery_permitted(void) { return permitted && !s_is_disabled; }
bool spi_bridge_recovery_is_disabled(void) { return s_is_disabled; }
esp_err_t spi_bridge_recovery_begin(uint32_t timeout) {
  begins++;
  if (begin_result != ESP_OK) return begin_result;
  assert(!exclusive); exclusive = true; alive = false;
  return ESP_OK;
}
void spi_bridge_recovery_finish(bool value) { assert(exclusive); exclusive = false; alive = value; }
void spi_session_link_lost(void) { assert(exclusive); lost++; }
esp_err_t board_pins_reset_c5(void) {
  assert(exclusive && lost > resets && !s_is_disabled);
  resets++;
  if (reset_result == ESP_OK) s_ready_at_us = now + s_boot_duration_us;
  return reset_result;
}
esp_err_t board_service_reconcile(void) { assert(exclusive); reconciles++; return board_result; }
esp_err_t spi_bridge_send_command(int id, const void *tx, uint8_t len, spi_header_t *hdr,
                                  uint8_t *out, size_t cap, uint32_t timeout) {
  if (id == SPI_ID_SYSTEM_PING) { probes++; hdr->length = 0; return ping_result; }
  if (id == SPI_ID_SYSTEM_PROTO_VERSION) {
    assert(exclusive && !s_is_disabled);
    ++s_protocol_checks;
    int64_t deadline = now + (int64_t)timeout * TEST_US_PER_MS;
    if (s_ready_at_us >= deadline) {
      now = deadline;
      return ESP_ERR_TIMEOUT;
    }
    if (now < s_ready_at_us) now = s_ready_at_us;
    if (s_protocol_result != ESP_OK) return s_protocol_result;
    assert(cap >= sizeof(peer_version));
    memcpy(out, &peer_version, sizeof(peer_version)); hdr->length = sizeof(peer_version); return ESP_OK;
  }
  assert(id == SPI_ID_SYSTEM_VERSION); out[0] = 0; hdr->length = 0; return ESP_OK;
}
/* PRODUCTION */
static void tick(void) { now += C5_MONITOR_PERIOD_MS * C5_US_PER_MS; monitor_once(); }
static void run_probes(unsigned count) {
  for (unsigned i = 0; i < count; ++i) tick();
}

int main(void) {
  tick(); assert(resets == 0 && probes == 1);
  ping_result = ESP_ERR_NO_MEM;
  run_probes(TEST_LINK_DOWN_PROBES); assert(resets == 0 && s_failures == 0);
  ping_result = ESP_ERR_TIMEOUT;
  tick(); assert(resets == 0);
  ping_result = ESP_OK; tick(); assert(s_failures == 0);
  ping_result = ESP_ERR_TIMEOUT;
  tick(); tick(); assert(resets == 0);
  begin_result = ESP_ERR_TIMEOUT; tick(); assert(resets == 0 && begins == 1);
  begin_result = ESP_OK;
  permitted = false; tick(); assert(resets == 0 && s_failures == 0);
  permitted = true;

  // A C5 boot in progress must retire the old session without another reset.
  run_probes(TEST_LINK_DOWN_PROBES);
  assert(!alive && !exclusive && lost == 1 && resets == 0);
  tick(); assert(!alive && resets == 0 && lost == 1);
  ping_result = ESP_OK; tick();
  assert(alive && resets == 0 && reconciles == 1 && s_failures == 0);

  ping_result = ESP_ERR_TIMEOUT;
  run_probes(TEST_PHYSICAL_RESET_PROBES - 1);
  permitted = false; tick();
  assert(!alive && !exclusive && resets == 0 && s_failures == 0);
  permitted = true;
  run_probes(TEST_PHYSICAL_RESET_PROBES - 1);
  assert(resets == 0);
  begin_result = ESP_ERR_TIMEOUT; tick();
  assert(!exclusive && resets == 0);
  begin_result = ESP_OK;

  // Model the 4059 ms between physical reset and confirmed link in the P4 log.
  s_boot_duration_us = TEST_SLOW_BOOT_US;
  int checks = s_protocol_checks;
  tick();
  assert(resets == 1 && alive && reconciles == 2 && s_protocol_checks == checks + 3);
  assert(!exclusive && now == s_ready_at_us);
  run_probes(TEST_PHYSICAL_RESET_PROBES); assert(resets == 1);
  now = s_next_reset_us;
  reset_result = ESP_FAIL; tick(); assert(resets == 2 && !alive && s_resets == 2);
  ping_result = ESP_OK; tick(); assert(alive && resets == 2);
  ping_result = ESP_ERR_TIMEOUT;
  for (int i = 0; i < 100; i++) tick();
  assert(resets == 2 && !alive); // C5 success never replenishes P4's budget.
  ping_result = ESP_OK; peer_version = 99;
  tick(); assert(!alive && resets == 2);
  peer_version = SPI_PROTOCOL_VERSION; board_result = ESP_ERR_NOT_SUPPORTED;
  tick(); assert(!alive && resets == 2);
  board_result = ESP_OK; tick(); assert(alive && resets == 2);
  assert(!exclusive);

  // Independent P4 boot with an unresponsive peer and bounded post-reset waits.
  s_resets = 0; s_next_reset_us = 0;
  reset_result = ESP_OK;
  checks = s_protocol_checks;
  s_boot_duration_us = TEST_LONG_BOOT_US;
  ping_result = ESP_ERR_INVALID_CRC;
  run_probes(TEST_PHYSICAL_RESET_PROBES);
  assert(!alive && !exclusive && s_resets == 1 && s_protocol_checks == checks + 3);
  now = s_ready_at_us;
  ping_result = ESP_OK; tick(); assert(alive && s_resets == 1);
  now = s_next_reset_us;
  checks = s_protocol_checks;
  s_boot_duration_us = 0;
  s_protocol_result = ESP_ERR_NO_MEM;
  ping_result = ESP_FAIL;
  run_probes(TEST_PHYSICAL_RESET_PROBES);
  assert(!alive && !exclusive && s_resets == 2 && s_protocol_checks == checks + 1);
  s_resets = 0; s_next_reset_us = 0;
  s_protocol_result = ESP_OK;
  peer_version = 99;
  run_probes(TEST_PHYSICAL_RESET_PROBES);
  assert(!alive && !exclusive && s_resets == 1 && s_protocol_checks == checks + 2);
  peer_version = SPI_PROTOCOL_VERSION;
  now = s_next_reset_us;
  checks = s_protocol_checks;
  s_boot_duration_us = TEST_LONG_BOOT_US;
  s_disable_during_wait = true;
  run_probes(TEST_PHYSICAL_RESET_PROBES);
  assert(s_is_disabled && !alive && !exclusive && s_protocol_checks == checks + 1);
  puts("PASS: peer self-restart, stale session retirement, slow boot, bounded retries and shutdown");
  puts("PASS: P4 recovery threshold, drain refusal, maintenance, cooldown, lifetime budget, failed GPIO and renegotiation");
}
