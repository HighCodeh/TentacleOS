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
#include "thermal_service.h"

static const char *TAG = "THERMAL_CLI";

static int command(int argc, char **argv) {
  if (argc == 2 && strcmp(argv[1], "status") == 0) {
    thermal_snapshot_t *s = heap_caps_malloc(sizeof(*s), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s == NULL)
      return 1;
    esp_err_t err = thermal_service_get(s);
    if (err == ESP_OK) {
      ESP_LOGI(
          TAG,
          "state=%lu running=%u error=%ld connected=%u seq=%lu frames=%lu age_ms=%lu bytes=%lu "
          "bad=%lu drops=%lu fps_milli=%lu min=%ld max=%ld center=%ld ambient=%ld detail=%s",
          (unsigned long)s->state,
          s->running,
          (long)s->error,
          s->connected,
          (unsigned long)s->sequence,
          (unsigned long)s->frames,
          (unsigned long)s->frame_age_ms,
          (unsigned long)s->bytes,
          (unsigned long)s->bad_frames,
          (unsigned long)s->dropped,
          (unsigned long)s->fps_milli,
          (long)s->min_centi_c,
          (long)s->max_centi_c,
          (long)s->center_centi_c,
          (long)s->ambient_centi_c,
          s->detail);
    } else
      ESP_LOGE(TAG, "Status: %s", esp_err_to_name(err));
    free(s);
    return err != ESP_OK;
  }
  ESP_LOGI(TAG, "thermal status; launch ThermalView from Apps for capture");
  return 1;
}

void register_thermal_commands(void) {
  const esp_console_cmd_t cmd = {
      .command = "thermal",
      .help = "USB thermal camera retained diagnostics",
      .func = command,
  };
  ESP_ERROR_CHECK(esp_console_cmd_register(&cmd));
}
