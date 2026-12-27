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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

#include "esp_console.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "frequency_analyzer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "cc1101.h"
#include "led_control.h"
#include "subghz_receiver.h"
#include "subghz_keeloq.h"
#include "subghz_protocol_registry.h"
#include "subghz_replay.h"
#include "subghz_spectrum.h"
#include "subghz_storage.h"

static const char *TAG = "SUBGHZ_CONSOLE";

#define SUBGHZ_RX_DEFAULT_S      10
#define SUBGHZ_SPEC_DEFAULT_N    5
#define SUBGHZ_POLL_MS           50
#define SUBGHZ_FINISH_TIMEOUT_MS 1000
#define SUBGHZ_STOP_TIMEOUT_MS   1000
#define SUBGHZ_US_PER_MS         1000LL
#define SUBGHZ_MS_PER_S          1000LL

static void report_rx_result(uint32_t *last_seq) {
  subghz_rx_result_t res;
  if (!subghz_receiver_get_result(&res) || res.seq == 0 || res.seq == *last_seq)
    return;
  *last_seq = res.seq;
  if (res.data.is_format_only)
    ESP_LOGI(TAG,
             "[%lu] %s bits=%u (format only, RX)",
             (unsigned long)res.seq,
             res.data.protocol_name,
             (unsigned)res.data.bit_count);
  else if (res.decoded)
    printf("  [%lu] %s serial=0x%lX btn=%u bits=%u raw=0x%lX\n",
           (unsigned long)res.seq,
           res.data.protocol_name ? res.data.protocol_name : "?",
           (unsigned long)res.data.serial,
           res.data.btn,
           res.data.bit_count,
           (unsigned long)res.data.raw_value);
  else
    ESP_LOGI(TAG, "[%lu] RAW captured in memory; not saved", (unsigned long)res.seq);
}

static bool parse_rx_uint(const char *text, uint32_t maximum, uint32_t *value) {
  if (text == NULL || text[0] < '0' || text[0] > '9')
    return false;
  char *end = NULL;
  unsigned long parsed = strtoul(text, &end, 0);
  if (*end != '\0' || parsed > maximum)
    return false;
  *value = (uint32_t)parsed;
  return true;
}

static int subghz_rx(int argc, char **argv) {
  if (argc < 3 || argc > 6) {
    printf("usage: subghz rx <freq_hz> [seconds] [scan|read|raw] [preset1..4]\n");
    return 1;
  }
  uint32_t freq = 0;
  uint32_t seconds = SUBGHZ_RX_DEFAULT_S;
  uint32_t preset = CC1101_PRESET_OOK_650KHZ;
  if (!parse_rx_uint(argv[2], UINT32_MAX, &freq) ||
      (argc >= 4 && !parse_rx_uint(argv[3], INT_MAX, &seconds)) || seconds == 0) {
    printf("subghz: invalid frequency or positive seconds\n");
    return 1;
  }
  subghz_mode_t mode = SUBGHZ_MODE_SCAN;
  if (argc >= 5) {
    if (strcmp(argv[4], "raw") == 0)
      mode = SUBGHZ_MODE_RAW;
    else if (strcmp(argv[4], "read") == 0)
      mode = SUBGHZ_MODE_READ;
    else if (strcmp(argv[4], "scan") != 0) {
      printf("subghz: mode must be scan, read or raw\n");
      return 1;
    }
  }
  if (argc == 6 && (!parse_rx_uint(argv[5], 4, &preset) || preset == 0)) {
    printf("subghz: preset must be 1..4\n");
    return 1;
  }

  if (subghz_receiver_start(mode, (cc1101_preset_t)preset, freq) != ESP_OK) {
    printf("subghz: receiver start failed\n");
    return 1;
  }
  printf("subghz: listening on %lu Hz for %lu s...\n", (unsigned long)freq, (unsigned long)seconds);
  printf("subghz: mode=%s preset=%lu\n",
         mode == SUBGHZ_MODE_READ  ? "read"
         : mode == SUBGHZ_MODE_RAW ? "raw"
                                   : "scan",
         (unsigned long)preset);

  uint32_t last_seq = 0;
  TickType_t poll_ticks = pdMS_TO_TICKS(SUBGHZ_POLL_MS);
  if (poll_ticks == 0)
    poll_ticks = 1;
  int64_t deadline = esp_timer_get_time() + (int64_t)seconds * SUBGHZ_MS_PER_S * SUBGHZ_US_PER_MS;
  while (subghz_receiver_is_running() && esp_timer_get_time() < deadline) {
    report_rx_result(&last_seq);
    if (subghz_receiver_get_error() != ESP_OK)
      break;
    vTaskDelay(poll_ticks);
  }

  // Finish delivered data before cancellation; a still-pending DMA tail is not a result.
  deadline = esp_timer_get_time() + SUBGHZ_FINISH_TIMEOUT_MS * SUBGHZ_US_PER_MS;
  while (subghz_receiver_is_running() && esp_timer_get_time() < deadline &&
         subghz_receiver_get_error() == ESP_OK) {
    subghz_receiver_finish();
    report_rx_result(&last_seq);
    vTaskDelay(poll_ticks);
  }
  bool finish_timed_out = subghz_receiver_is_running() && subghz_receiver_get_error() == ESP_OK;
  subghz_receiver_stop();
  deadline = esp_timer_get_time() + SUBGHZ_STOP_TIMEOUT_MS * SUBGHZ_US_PER_MS;
  while (subghz_receiver_is_running() && esp_timer_get_time() < deadline) {
    report_rx_result(&last_seq);
    vTaskDelay(poll_ticks);
  }
  report_rx_result(&last_seq);
  esp_err_t error = subghz_receiver_get_error();
  if (subghz_receiver_is_running()) {
    ESP_LOGE(TAG, "RX cleanup timed out; receiver still owns the radio");
    led_signal_error();
    return 1;
  }
  if (error != ESP_OK) {
    ESP_LOGE(TAG, "RX failed: %s", esp_err_to_name(error));
    led_signal_error();
  } else if (finish_timed_out) {
    ESP_LOGW(TAG, "RX finalization timed out; pending capture cancelled");
    led_signal_warning();
  } else if (last_seq == 0) {
    ESP_LOGW(TAG, "RX ended without a completed capture");
    led_signal_warning();
  }
  subghz_receiver_discard();
  printf("subghz: stopped\n");
  return error != ESP_OK || finish_timed_out || last_seq == 0 ? 1 : 0;
}

static int subghz_spectrum(int argc, char **argv) {
  if (argc < 4) {
    printf("usage: subghz spectrum <center_hz> <span_hz> [lines]\n");
    return 1;
  }
  uint32_t center = (uint32_t)strtoul(argv[2], NULL, 0);
  uint32_t span = (uint32_t)strtoul(argv[3], NULL, 0);
  int lines = (argc >= 5) ? (int)strtoul(argv[4], NULL, 0) : SUBGHZ_SPEC_DEFAULT_N;

  subghz_spectrum_start(center, span);
  printf("subghz: spectrum @ %lu Hz span %lu Hz\n", (unsigned long)center, (unsigned long)span);

  subghz_spectrum_line_t line;
  int got = 0;
  for (int i = 0; i < 200 && got < lines; i++) {
    if (subghz_spectrum_get_line(&line)) {
      float peak = -200.0f;
      int peak_bin = 0;
      for (int b = 0; b < SPECTRUM_SAMPLES; b++) {
        if (line.dbm_values[b] > peak) {
          peak = line.dbm_values[b];
          peak_bin = b;
        }
      }
      uint32_t peak_freq = line.start_freq + (uint32_t)peak_bin * line.step_hz;
      printf("  peak %.0f dBm @ %lu Hz\n", peak, (unsigned long)peak_freq);
      got++;
    }
    vTaskDelay(pdMS_TO_TICKS(SUBGHZ_POLL_MS));
  }
  subghz_spectrum_stop();
  return 0;
}

static int subghz_list(void) {
  subghz_storage_init();
  subghz_storage_entry_t entries[32];
  int n = subghz_storage_list(entries, 32);
  if (n <= 0) {
    printf("subghz: no saved captures\n");
    return 0;
  }
  printf("subghz: %d capture(s):\n", n);
  for (int i = 0; i < n; i++)
    printf("  %-24s %-10s %lu Hz\n",
           entries[i].name,
           entries[i].protocol,
           (unsigned long)entries[i].frequency);
  return 0;
}

static int analyzer_status(void) {
  frequency_analyzer_snapshot_t snapshot;
  frequency_analyzer_get_snapshot(&snapshot);
  ESP_LOGI(TAG,
           "Analyzer: running=%u mode=%s phase=%u error=%s threshold=%d dBm",
           frequency_analyzer_is_running(),
           frequency_analyzer_mode_name(snapshot.mode),
           (unsigned)snapshot.phase,
           esp_err_to_name(snapshot.error),
           snapshot.threshold_dbm);
  ESP_LOGI(TAG,
           "Frequency=%lu Hz RSSI=%.1f dBm progress=%u/%u sweeps=%lu samples=%lu hits=%lu",
           (unsigned long)snapshot.frequency_hz,
           (double)snapshot.rssi_dbm,
           snapshot.progress,
           snapshot.total,
           (unsigned long)snapshot.sweeps,
           (unsigned long)snapshot.samples,
           (unsigned long)snapshot.detections);
  ESP_LOGI(TAG,
           "Last sweep=%lu us refinement=%lu us",
           (unsigned long)snapshot.sweep_us,
           (unsigned long)snapshot.refine_us);
  return 0;
}

static int cmd_subghz(int argc, char **argv) {
  if (argc < 2) {
    printf("usage: subghz <rx|spectrum|analyzer|list|replay|delete|selftest>\n");
    printf("  rx <freq_hz> [seconds] [scan|read|raw] [preset1..4]  finite receiver window\n");
    printf("  spectrum <center> <span> [lines] RSSI sweep, print peak per line\n");
    printf("  list                             list saved captures\n");
    printf("  replay <name>                    replay a saved capture\n");
    printf("  delete <name>                    delete a saved capture\n");
    printf("  selftest                         check codecs in memory (no radio TX)\n");
    return 1;
  }

  if (strcmp(argv[1], "analyzer") == 0)
    return analyzer_status();
  if (strcmp(argv[1], "rx") == 0)
    return subghz_rx(argc, argv);
  if (strcmp(argv[1], "spectrum") == 0)
    return subghz_spectrum(argc, argv);
  if (strcmp(argv[1], "list") == 0)
    return subghz_list();

  if (strcmp(argv[1], "selftest") == 0) {
    char report[192];
    bool ok = subghz_protocol_registry_selftest(report, sizeof(report));
    printf("%s", report);

    char kreport[288];
    subghz_keeloq_load_mfkeys();
    bool kok = subghz_keeloq_selftest(kreport, sizeof(kreport));
    printf("%s", kreport);

    bool all = ok && kok;
    printf("subghz: selftest %s\n", all ? "PASS" : "FAIL");
    return all ? 0 : 1;
  }

  if (strcmp(argv[1], "replay") == 0) {
    if (argc < 3) {
      printf("usage: subghz replay <name>\n");
      return 1;
    }
    subghz_storage_init();
    esp_err_t r = subghz_replay_file(argv[2]);
    printf("subghz: replay %s\n", r == ESP_OK ? "sent" : "failed");
    return r == ESP_OK ? 0 : 1;
  }

  if (strcmp(argv[1], "delete") == 0) {
    if (argc < 3) {
      printf("usage: subghz delete <name>\n");
      return 1;
    }
    subghz_storage_init();
    esp_err_t r = subghz_storage_delete(argv[2]);
    printf("subghz: delete %s\n", r == ESP_OK ? "ok" : "failed");
    return r == ESP_OK ? 0 : 1;
  }

  printf("subghz: unknown subcommand '%s'\n", argv[1]);
  return 1;
}

void register_subghz_commands(void) {
  const esp_console_cmd_t cmd_subghz_def = {
      .command = "subghz",
      .help =
          "Sub-GHz (CC1101): subghz rx | spectrum | analyzer | list | replay | delete | selftest",
      .hint = NULL,
      .func = &cmd_subghz,
  };
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_console_cmd_register(&cmd_subghz_def));
}
