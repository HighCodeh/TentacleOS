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
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "qm_console.h"
#include "quartermaster_commands.h"
#include "spi_protocol.h"
#include "ui_manager.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "QUARTERMASTER_CLI";
static int command(int argc, char **argv) {
  qm_console_request_t request;
  if (!qm_console_parse(argc, argv, &request)) {
    puts("Invalid Quartermaster arguments. Use: quartermaster help");
    return 1;
  }
  if (request.help) {
    fputs(qm_console_help(), stdout);
    return 0;
  }
  if (request.open) {
    if (ui_current_screen() != SCREEN_QUARTERMASTER)
      ui_switch_screen(SCREEN_QUARTERMASTER);
    puts("Quartermaster screen requested; background work continues.");
    return 0;
  }
  uint8_t *reply = heap_caps_malloc(QUARTERMASTER_REPLY_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!reply) {
    qm_credentials_wipe(&request, sizeof(request));
    ESP_LOGE(TAG, "Response allocation failed");
    puts("Quartermaster response memory unavailable; command not executed.");
    return 1;
  }
  uint16_t length = 0;
  uint8_t result = quartermaster_command_handle(QUARTERMASTER_OWNER_CONSOLE,
                                                request.control ? SPI_ID_HOST_QUARTERMASTER_CONTROL
                                                                : SPI_ID_HOST_QUARTERMASTER_STATUS,
                                                request.payload,
                                                request.length,
                                                reply,
                                                QUARTERMASTER_REPLY_BYTES,
                                                &length);
  qm_credentials_wipe(&request, sizeof(request));
  if (result == SPI_STATUS_OK && length > 0 && length < QUARTERMASTER_REPLY_BYTES &&
      reply[length] == 0)
    puts((char *)reply);
  else {
    if (result == SPI_STATUS_BUSY)
      puts("Quartermaster busy: another owner, a reserved resource or cleanup is active. Check "
           "status.");
    else if (result == SPI_STATUS_INVALID_ARG)
      puts("Quartermaster rejected the arguments.");
    else if (result == SPI_STATUS_UNSUPPORTED)
      puts("Quartermaster operation unsupported in this mode.");
    else
      puts("Quartermaster result unconfirmed. Check status before retrying a mutation.");
    free(reply);
    return 1;
  }
  free(reply);
  return 0;
}
void register_quartermaster_commands(void) {
  const esp_console_cmd_t cmd = {
      .command = "quartermaster",
      .help = "Wardrive, alerts, logs, uploads, settings and receivers; use quartermaster help",
      .func = command};
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_console_cmd_register(&cmd));
}
