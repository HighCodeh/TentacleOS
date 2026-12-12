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

#include "host_link_diag.h"

#include <string.h>
#include <math.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "boot_report.h"
#include "battery_service.h"
#include "spi_bridge.h"
#include "sys_metrics.h"
#include "spi_protocol.h"

#define DIAG_METRICS_BYTES         48U
#define DIAG_EXTENDED_BYTES        52U
#define DIAG_EXTENDED_VERSION      2U
#define DIAG_FLAG_TEMPERATURE      8U
#define DIAG_TEMP_SCALE            1000.0f
#define DIAG_TEMP_MIN_C            (-100.0f)
#define DIAG_TEMP_MAX_C            200.0f
#define DIAG_FORMAT_VERSION        1U
#define DIAG_WORD_BYTES            4U
#define DIAG_STAGE_HEADER_BYTES    6U
#define DIAG_CRASH_HEADER_BYTES    24U
#define DIAG_TEXT_MAX              63U
#define DIAG_UPTIME_DIVISOR        1000000ULL
#define DIAG_FLAG_C5_ALIVE         1U
#define DIAG_FLAG_BOOTLOOP         2U
#define DIAG_FLAG_REQUIRED_OK      4U
#define DIAG_FLAG_CRASH            1U
#define DIAG_FLAG_COREDUMP         2U
#define DIAG_BATTERY_HEADER_BYTES  17U
#define DIAG_BATTERY_SOC_UNKNOWN   255U
#define DIAG_BATTERY_VALID         1U
#define DIAG_BATTERY_CURRENT_VALID 2U
#define DIAG_BATTERY_VOLTAGE_VALID 4U
#define DIAG_BATTERY_ESTIMATED     8U
#define DIAG_BATTERY_REQUESTED     16U
#define DIAG_BATTERY_MS_DIVISOR    1000ULL

static const char *TAG = "HOST_DIAG";

static void put_u32(uint8_t *out, uint32_t value) {
  memcpy(out, &value, sizeof(value));
}

static uint8_t metrics(uint8_t *out, uint16_t capacity, uint16_t *out_length) {
  if (capacity < DIAG_METRICS_BYTES)
    return SPI_STATUS_INVALID_ARG;
  memset(out, 0, DIAG_METRICS_BYTES);
  out[0] = DIAG_FORMAT_VERSION;
  out[1] = (spi_bridge_is_alive() ? DIAG_FLAG_C5_ALIVE : 0) |
           (boot_report_in_bootloop() ? DIAG_FLAG_BOOTLOOP : 0) |
           (boot_report_all_required_ok() ? DIAG_FLAG_REQUIRED_OK : 0);
  uint32_t values[] = {
      (uint32_t)((uint64_t)esp_timer_get_time() / DIAG_UPTIME_DIVISOR),
      heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
      heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
      heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
      heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
      heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
      heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM),
      heap_caps_get_free_size(MALLOC_CAP_DMA),
      boot_report_boot_count(),
      boot_report_panic_total(),
      boot_report_abnormal_boots(),
  };
  for (size_t index = 0; index < sizeof(values) / sizeof(values[0]); ++index)
    put_u32(out + DIAG_WORD_BYTES * (index + 1), values[index]);
  *out_length = DIAG_METRICS_BYTES;
  return SPI_STATUS_OK;
}

static uint8_t boot_map(uint8_t *out, uint16_t capacity, uint16_t *out_length) {
  int count = 0;
  const boot_stage_t *stages = boot_report_stages(&count);
  if (capacity < 1 || count < 0 || count > BOOT_REPORT_MAX_STAGES || (count != 0 && stages == NULL))
    return SPI_STATUS_ERROR;
  size_t offset = 1;
  out[0] = (uint8_t)count;
  for (int index = 0; index < count; ++index) {
    const char *name = stages[index].name != NULL ? stages[index].name : "";
    size_t length = strnlen(name, DIAG_TEXT_MAX);
    if (offset + DIAG_STAGE_HEADER_BYTES + length > capacity)
      return SPI_STATUS_ERROR;
    out[offset++] = stages[index].required;
    put_u32(out + offset, (uint32_t)stages[index].result);
    offset += DIAG_WORD_BYTES;
    out[offset++] = (uint8_t)length;
    memcpy(out + offset, name, length);
    offset += length;
  }
  *out_length = (uint16_t)offset;
  return SPI_STATUS_OK;
}

static uint8_t last_crash(uint8_t *out, uint16_t capacity, uint16_t *out_length) {
  const crash_info_t *info = boot_report_crash();
  if (info == NULL)
    return SPI_STATUS_BUSY;
  const crash_info_t crash = *info;
  const char *reason = boot_report_reason_str(crash.reason);
  if (reason == NULL)
    reason = "Unknown";
  size_t reason_length = strnlen(reason, DIAG_TEXT_MAX);
  size_t task_length = strnlen(crash.task, sizeof(crash.task));
  size_t size = DIAG_CRASH_HEADER_BYTES + task_length + reason_length;
  if (size > capacity)
    return SPI_STATUS_INVALID_ARG;
  out[0] = (crash.crash ? DIAG_FLAG_CRASH : 0) | (crash.has_coredump ? DIAG_FLAG_COREDUMP : 0);
  out[1] = (uint8_t)crash.reason;
  const uint32_t values[] = {crash.pc, crash.mcause, crash.mtval, crash.ra, crash.sp};
  size_t offset = 2;
  for (size_t index = 0; index < sizeof(values) / sizeof(values[0]); ++index) {
    put_u32(out + offset, values[index]);
    offset += DIAG_WORD_BYTES;
  }
  out[offset++] = (uint8_t)task_length;
  out[offset++] = (uint8_t)reason_length;
  memcpy(out + offset, crash.task, task_length);
  memcpy(out + offset + task_length, reason, reason_length);
  *out_length = (uint16_t)size;
  return SPI_STATUS_OK;
}

static uint8_t battery_status(uint8_t *out, uint16_t capacity, uint16_t *out_length) {
  battery_charge_snapshot_t snapshot = {0};
  bool is_valid = battery_service_get_charge(&snapshot);
  const char *reason = snapshot.status != NULL ? snapshot.status : "Battery data unavailable";
  size_t length = strnlen(reason, DIAG_TEXT_MAX);
  if (capacity < DIAG_BATTERY_HEADER_BYTES + length)
    return SPI_STATUS_INVALID_ARG;
  memset(out, 0, DIAG_BATTERY_HEADER_BYTES);
  out[0] = DIAG_FORMAT_VERSION;
  out[1] = (is_valid ? DIAG_BATTERY_VALID : 0) |
           (snapshot.current_valid ? DIAG_BATTERY_CURRENT_VALID : 0) |
           (snapshot.voltage_valid ? DIAG_BATTERY_VOLTAGE_VALID : 0) |
           (is_valid && !snapshot.gauge_valid ? DIAG_BATTERY_ESTIMATED : 0) |
           (snapshot.requested ? DIAG_BATTERY_REQUESTED : 0);
  out[2] = is_valid && snapshot.soc >= 0 && snapshot.soc <= 100 ? (uint8_t)snapshot.soc
                                                                : DIAG_BATTERY_SOC_UNKNOWN;
  memcpy(out + 4, &snapshot.battery_voltage_mv, sizeof(uint16_t));
  memcpy(out + 6, &snapshot.battery_current_ma, sizeof(int16_t));
  uint16_t selected = battery_service_charge_limit();
  uint16_t effective = battery_service_effective_charge_limit();
  memcpy(out + 8, &selected, sizeof(selected));
  memcpy(out + 10, &effective, sizeof(effective));
  int64_t now = esp_timer_get_time();
  uint64_t age = snapshot.sampled_at_us > 0 && now >= snapshot.sampled_at_us
                     ? (uint64_t)(now - snapshot.sampled_at_us) / DIAG_BATTERY_MS_DIVISOR
                     : UINT32_MAX;
  put_u32(out + 12, age > UINT32_MAX ? UINT32_MAX : (uint32_t)age);
  out[16] = (uint8_t)length;
  memcpy(out + DIAG_BATTERY_HEADER_BYTES, reason, length);
  *out_length = (uint16_t)(DIAG_BATTERY_HEADER_BYTES + length);
  return SPI_STATUS_OK;
}

uint8_t host_diag_handle(uint16_t command,
                         const uint8_t *payload,
                         uint16_t length,
                         uint8_t *out,
                         uint16_t capacity,
                         uint16_t *out_length) {
  if (out == NULL || out_length == NULL)
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (length != 0) {
    if (command != SPI_ID_HOST_DIAGNOSTICS || length != 1 || payload == NULL ||
        payload[0] != DIAG_EXTENDED_VERSION || capacity < DIAG_EXTENDED_BYTES)
      return SPI_STATUS_INVALID_ARG;
    uint8_t status = metrics(out, capacity, out_length);
    if (status != SPI_STATUS_OK)
      return status;
    out[0] = DIAG_EXTENDED_VERSION;
    put_u32(out + DIAG_METRICS_BYTES, 0);
    float celsius = 0.0f;
    if (sys_metrics_die_temp_c(&celsius) && isfinite(celsius) && celsius >= DIAG_TEMP_MIN_C &&
        celsius <= DIAG_TEMP_MAX_C) {
      out[1] |= DIAG_FLAG_TEMPERATURE;
      put_u32(out + DIAG_METRICS_BYTES, (uint32_t)(int32_t)(celsius * DIAG_TEMP_SCALE));
    }
    *out_length = DIAG_EXTENDED_BYTES;
    return SPI_STATUS_OK;
  }
  switch (command) {
    case SPI_ID_HOST_BATTERY_STATUS:
      return battery_status(out, capacity, out_length);
    case SPI_ID_HOST_DIAGNOSTICS:
      return metrics(out, capacity, out_length);
    case SPI_ID_HOST_BOOT_MAP:
      return boot_map(out, capacity, out_length);
    case SPI_ID_HOST_LAST_CRASH:
      return last_crash(out, capacity, out_length);
    default:
      ESP_LOGD(TAG, "Unsupported diagnostic command: %u", command);
      return SPI_STATUS_UNSUPPORTED;
  }
}
