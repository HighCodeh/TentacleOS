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
#include "esp_console.h"
#include "esp_log.h"
#include "sdr_service.h"
#include <string.h>
#include <stdlib.h>
static const char *TAG = "SDR_CLI";
static int command(int argc, char **argv) {
  if (argc == 2 && !strcmp(argv[1], "stop")) {
    sdr_service_stop();
    return 0;
  }
  if (argc == 2 && !strcmp(argv[1], "status")) {
    sdr_snapshot_t s;
    sdr_service_get(&s);
    ESP_LOGI(TAG,
             "state=%lu running=%d error=%lu tuner=%s freq=%lu rate=%lu bytes=%llu Bps=%lu "
             "blocks=%lu frames=%lu pattern_errors=%lu clip=%lu/1000 detail=%s",
             (unsigned long)s.state,
             sdr_service_running(),
             (unsigned long)s.error,
             s.identity.tuner,
             (unsigned long)s.applied_frequency,
             (unsigned long)s.actual_rate,
             (unsigned long long)s.received_bytes,
             (unsigned long)s.bytes_per_second,
             (unsigned long)s.blocks,
             (unsigned long)s.sequence,
             (unsigned long)s.pattern_errors,
             (unsigned long)s.clipped_per_mille,
             s.detail);
    return 0;
  }
  if (argc >= 2 && (!strcmp(argv[1], "start") || !strcmp(argv[1], "test"))) {
    sdr_config_t c = {.frequency_hz = 100000000,
                      .sample_rate = 1024000,
                      .automatic_gain = true,
                      .squelch_dbfs = -120,
                      .volume = 60};
    if (argc > 2) {
      char *end = NULL;
      unsigned long f = strtoul(argv[2], &end, 10);
      if (*end || f > UINT32_MAX)
        return 1;
      c.frequency_hz = f;
    }
    if (argc > 3) {
      char *end = NULL;
      unsigned long rate = strtoul(argv[3], &end, 10);
      if (*end || rate > UINT32_MAX)
        return 1;
      c.sample_rate = rate;
    }
    c.test_pattern = !strcmp(argv[1], "test");
    esp_err_t ret = sdr_service_start(&c);
    ESP_LOGI(TAG, "start=%s", esp_err_to_name(ret));
    return ret != ESP_OK;
  }
  ESP_LOGI(TAG, "sdr status | stop | start [Hz] [rate] | test [Hz] [rate]");
  return 1;
}
void register_sdr_commands(void) {
  const esp_console_cmd_t cmd = {
      .command = "sdr", .help = "RTL-SDR receiver and USB counter test", .func = command};
  ESP_ERROR_CHECK(esp_console_cmd_register(&cmd));
}
