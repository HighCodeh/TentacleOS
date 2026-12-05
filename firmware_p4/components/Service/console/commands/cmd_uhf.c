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

#include "console_service.h"
#include <stdlib.h>
#include <string.h>
#include "esp_console.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "led_control.h"
#include "uhf_service.h"
#include "bq25896.h"
#include "husb320.h"
#include "usb_uhf.h"

static const char *TAG = "UHF_CLI";
static int show_power(void) {
  uhf_power_config_t power;
  esp_err_t err = uhf_service_power_get(&power);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "USB current status failed: %s", esp_err_to_name(err));
    return 1;
  }
  ESP_LOGI(TAG,
           "UHF_POWER selected_ma=%u session_ma=%u persisted_ma=%u saved=%u",
           power.selected_ma,
           power.session_ma,
           power.persisted_ma,
           power.has_persisted);
  ESP_LOGI(TAG,
           "UHF_BENCH armed=%u armed_ma=%u armed_power_only=%u session=%u power_only=%u "
           "duration_ms=%u elapsed_ms=%lu",
           power.bench_armed,
           power.bench_current_ma,
           power.bench_power_only,
           power.bench_session,
           power.session_power_only,
           UHF_BENCH_DURATION_MS,
           (unsigned long)power.bench_elapsed_ms);
  return 0;
}

static int power_command(int argc, char **argv) {
  if (argc != 2) {
    bool save = argc == 4 && strcmp(argv[3], "save") == 0;
    uint16_t current_ma = 0;
    if (argc == 3 || save) {
      if (strcmp(argv[2], "500") == 0)
        current_ma = UHF_HOST_DEFAULT_MA;
      else if (strcmp(argv[2], "750") == 0)
        current_ma = UHF_HOST_TRIAL_MA;
      else if (strcmp(argv[2], "1400") == 0)
        current_ma = UHF_HOST_A7_MA;
    }
    if (current_ma == 0) {
      ESP_LOGW(TAG, "Usage: uhf power [500|750|1400] [save]; stop UHFView before changing");
      return 1;
    }
    esp_err_t err = uhf_service_power_set(current_ma, save);
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "USB current selection failed: %s", esp_err_to_name(err));
      return 1;
    }
  }
  return show_power();
}

static int bench_command(int argc, char **argv) {
  bool cancel = argc == 3 && strcmp(argv[2], "cancel") == 0;
  if (argc != 2 && !cancel) {
    ESP_LOGW(TAG,
             "Usage: uhf test1200|test1400|poweronly [cancel]; one session, 10 seconds, no save");
    return 1;
  }
  uint16_t current_ma =
      strcmp(argv[1], "test1400") == 0 ? UHF_HOST_PROBE_BENCH_MA : UHF_HOST_BENCH_MA;
  esp_err_t err;
  if (strcmp(argv[1], "poweronly") == 0)
    err = uhf_service_power_only_arm(!cancel);
  else
    err = cancel ? uhf_service_bench_arm(false) : uhf_service_bench_arm_current(current_ma);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Bench selection failed: %s", esp_err_to_name(err));
    return 1;
  }
  return show_power();
}

static int command(int argc, char **argv) {
  if (argc >= 2 && (strcmp(argv[1], "test1200") == 0 || strcmp(argv[1], "test1400") == 0 ||
                    strcmp(argv[1], "poweronly") == 0))
    return bench_command(argc, argv);
  if (argc >= 2 && strcmp(argv[1], "power") == 0)
    return power_command(argc, argv);
  if (argc != 2 || strcmp(argv[1], "status") != 0) {
    ESP_LOGI(TAG,
             "uhf status | power [500|750|1400] [save] | test1200|test1400|poweronly [cancel]");
    return 1;
  }
  uhf_snapshot_t *s = heap_caps_malloc(sizeof(*s), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (s == NULL) {
    ESP_LOGE(TAG, "Status buffer unavailable");
    led_signal_error();
    return 1;
  }
  esp_err_t err = uhf_service_get(s);
  if (err == ESP_OK) {
    ESP_LOGI(TAG,
             "state=%lu running=%u error=%ld connected=%u paused=%u seq=%lu tags=%lu reads=%lu "
             "age_ms=%lu reports=%lu vendor=%lu bad=%lu drops=%lu detail=%s",
             (unsigned long)s->state,
             s->running,
             (long)s->error,
             s->connected,
             s->paused,
             (unsigned long)s->sequence,
             (unsigned long)s->stored_tags,
             (unsigned long)s->total_reads,
             (unsigned long)s->last_read_age_ms,
             (unsigned long)s->report_count,
             (unsigned long)s->vendor_report_count,
             (unsigned long)s->malformed_reports,
             (unsigned long)s->dropped_tags,
             s->detail);
    for (uint32_t i = 0; i < s->stored_tags && i < UHF_MAX_TAGS; i++)
      ESP_LOGI(TAG,
               "TAG %lu id=%.*s reads=%lu first_ms=%lu last_ms=%lu",
               (unsigned long)i,
               (int)(UHF_TAG_BYTES - 1),
               s->tags[i].text,
               (unsigned long)s->tags[i].reads,
               (unsigned long)s->tags[i].first_seen_ms,
               (unsigned long)s->tags[i].last_seen_ms);
  } else {
    ESP_LOGE(TAG, "Status: %s", esp_err_to_name(err));
    led_signal_error();
  }
  (void)show_power();
  usb_uhf_status_t usb;
  usb_uhf_get_status(&usb);
  ESP_LOGI(TAG,
           "UHF_USB descriptor_seen=%lu rejected=%lu new=%lu opened=%lu vid=%04X pid=%04X ep0=%u "
           "stage=%s interface=%u stage_ms=%lu error=%s",
           (unsigned long)usb.descriptors_seen,
           (unsigned long)usb.descriptors_rejected,
           (unsigned long)usb.new_devices,
           (unsigned long)usb.devices_seen,
           usb.enumerated_vid,
           usb.enumerated_pid,
           usb.ep0_packet_bytes,
           usb_uhf_open_stage_name(usb.open_stage),
           usb.open_interface,
           (unsigned long)usb.open_stage_ms,
           esp_err_to_name(usb.open_error));
  uhf_power_guard_t guard;
  if (uhf_service_guard_get(&guard) == ESP_OK && guard.sequence != 0) {
    ESP_LOGI(TAG,
             "UHF_GUARD seq=%lu reason=%s checked_us=%lld sampled_us=%lld age_us=%lld get=%u "
             "valid=%u voltage=%u gauge_source=%u gauge=%u adc=%u",
             (unsigned long)guard.sequence,
             uhf_service_guard_reason_name(guard.reason),
             (long long)guard.checked_at_us,
             (long long)guard.sampled_at_us,
             (long long)guard.age_us,
             guard.get_ok,
             guard.valid,
             guard.voltage_valid,
             guard.voltage_from_gauge,
             guard.gauge_valid,
             guard.adc_valid);
    ESP_LOGI(TAG,
             "UHF_GUARD battery_mv=%u charger_mv=%u boost=%u thermal=%u latched=%02X live=%02X "
             "combined=%02X vbus_enum=%u good=%u vbus_mv=%u status=%02X limit_ma=%u",
             guard.battery_mv,
             guard.charger_mv,
             guard.boost_fault,
             guard.thermal_regulation,
             guard.fault_latched,
             guard.fault_live,
             guard.fault,
             guard.vbus,
             guard.vbus_good,
             guard.vbus_mv,
             guard.raw_status,
             guard.boost_limit_ma);
    ESP_LOGI(TAG,
             "UHF_GUARD pg=%u charge=%u otg_reported=%u hiz=%u recovery=%u ntc=%u current_valid=%u "
             "net_ma=%d status_text=%s",
             guard.power_good,
             guard.charge_enabled,
             guard.otg_enabled,
             guard.hiz_enabled,
             guard.recovery_required,
             guard.ntc_state,
             guard.current_valid,
             guard.current_ma,
             guard.status);
    ESP_LOGI(TAG,
             "UHF_GUARD reg02=%02X reg03=%02X reg0a=%02X",
             guard.raw_adc_control,
             guard.raw_power_control,
             guard.raw_boost_control);
  }
  bq25896_host_diagnostic_t power;
  if (bq25896_host_diagnostic_get(&power) == ESP_OK && power.sequence != 0) {
    ESP_LOGI(TAG,
             "USB_POWER seq=%lu t_ms=%lld stage=%s error=%s limit_ma=%u min_mv=%u",
             (unsigned long)power.sequence,
             (long long)(power.attempted_at_us / 1000),
             bq25896_host_stage_name(power.stage),
             esp_err_to_name(power.error),
             power.current_limit_ma,
             power.minimum_mv);
    ESP_LOGI(TAG,
             "USB_POWER attached=%u telemetry=%u adc=%u voltage=%u gauge=%u battery_mv=%u "
             "recovery=%u vbus=%u",
             power.attached,
             power.has_telemetry,
             power.adc_valid,
             power.voltage_valid,
             power.voltage_from_gauge,
             power.battery_mv,
             power.is_recovery_required,
             power.vbus_good);
    ESP_LOGI(TAG,
             "USB_POWER reg11=%02X valid=%u status=%02X startup_status=%u telemetry_latched=%02X "
             "telemetry_live=%02X",
             power.reg11,
             power.has_reg11,
             power.status,
             power.has_startup_status,
             power.fault_latched,
             power.fault_live);
    ESP_LOGI(TAG,
             "USB_POWER startup_latched=%02X valid=%u startup_live=%02X valid=%u otg_command=%d "
             "reg03=%02X valid=%u",
             power.startup_fault_latched,
             power.has_startup_fault_latched,
             power.startup_fault,
             power.has_startup_fault,
             power.otg_command,
             power.startup_reg03,
             power.has_startup_reg03);
  }
  husb320_host_diagnostic_t cc;
  if (husb320_host_diagnostic_get(&cc) == ESP_OK && cc.sequence != 0) {
    ESP_LOGI(TAG,
             "USB_CC seq=%lu t_ms=%lld attempts=%u first=%s/%s last=%s/%s",
             (unsigned long)cc.sequence,
             (long long)(cc.sampled_at_us / 1000),
             cc.attempts,
             husb320_host_reason_name(cc.first.reason),
             esp_err_to_name(cc.first.error),
             husb320_host_reason_name(cc.last.reason),
             esp_err_to_name(cc.last.error));
    ESP_LOGI(
        TAG,
        "USB_CC first role=%02X status=%02X type=%02X check=%02X valid=%X reg=%02X attached=%u",
        cc.first.role,
        cc.first.status,
        cc.first.type,
        cc.first.check,
        cc.first.valid,
        cc.first.last_reg,
        cc.first.attached);
    ESP_LOGI(TAG,
             "USB_CC last role=%02X status=%02X type=%02X check=%02X valid=%X reg=%02X attached=%u",
             cc.last.role,
             cc.last.status,
             cc.last.type,
             cc.last.check,
             cc.last.valid,
             cc.last.last_reg,
             cc.last.attached);
  }
  free(s);
  return err != ESP_OK;
}
void register_uhf_commands(void) {
  const esp_console_cmd_t cmd = {
      .command = "uhf",
      .help = "UHF diagnostics and idle USB current selection",
      .func = command,
  };
  ESP_ERROR_CHECK(esp_console_cmd_register(&cmd));
}
