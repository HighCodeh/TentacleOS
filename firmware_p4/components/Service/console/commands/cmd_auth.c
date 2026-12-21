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

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "esp_console.h"
#include "esp_log.h"

#include "auth_service.h"
#include "host_link.h"
#include "led_control.h"

#define DECIMAL_BASE 10U
#define COMMAND_ARGS 2
#define VALUE_ARGS   3
#define CONFIRM_ARGS 4

static const char *TAG = "CMD_AUTH";
// esp_console_run serializes UART and Host Link command handlers.
static uint32_t s_ticket;

static void usage(void) {
  puts("auth vault | status | lock\n"
       "auth create PASSWORD --confirm | unlock PASSWORD\n"
       "auth next [ID] | previous [ID] | add OTPAUTH_URI\n"
       "auth code ID | hotp ID | delete ID --confirm\n"
       "auth passkey start | stop\n"
       "auth password NEW_PASSWORD --confirm | backup NAME | erase --confirm\n"
       "Backups: /sdcard/authentication.backups/NAME.bin (never overwritten).\n"
       "Work is asynchronous: auth status reports completion and renews the 30s lease.\n"
       "Passkey registration/login starts in a FIDO2 client and requires physical OK.");
}

static int failed(esp_err_t result) {
  ESP_LOGW(TAG, "Authenticator console request: %s", esp_err_to_name(result));
  led_signal_warning();
  printf("Authenticator: %s. No automatic retry; use auth status.\n", esp_err_to_name(result));
  return 1;
}

static bool parse_id(const char *text, uint32_t *out_id) {
  if (text == NULL || *text == '\0')
    return false;
  uint32_t value = 0;
  for (; *text != '\0'; ++text) {
    if (*text < '0' || *text > '9')
      return false;
    uint32_t digit = (uint32_t)(*text - '0');
    if (value > (AUTH_VAULT_RECORD_COUNT - digit) / DECIMAL_BASE)
      return false;
    value = value * DECIMAL_BASE + digit;
  }
  *out_id = value;
  return true;
}

static void show(const auth_service_snapshot_t *state) {
  static const char *const PHASES[] = {"locked", "opening", "ready", "closing"};
  const char *phase = state->phase < AUTH_SERVICE_PHASE_COUNT ? PHASES[state->phase] : "unknown";
  printf("Vault: %s; owner=%u ticket=%" PRIu32 " revision=%" PRIu32
         " operation=%u pending=%u error=%s\n",
         phase,
         state->owner,
         state->ticket,
         state->revision,
         state->operation,
         state->is_busy,
         esp_err_to_name(state->error));
  printf("USB authenticator: %s; connected=%u; physical confirmation=%u; clock=%s\n",
         state->is_passkey ? "active" : "stopped",
         state->is_connected,
         state->is_presence,
         state->is_time_synced ? "synchronized" : "not synchronized");
  if (state->entry.id != 0)
    printf("Account %" PRIu32 ": %s / %s (%s, %u digits, %" PRIu32 "s)\n",
           state->entry.id,
           state->entry.issuer,
           state->entry.label,
           state->entry.type == AUTH_OTP_HOTP ? "HOTP" : "TOTP",
           state->entry.digits,
           state->entry.period);
  if (state->code[0] != '\0')
    printf("OTP: %s; remaining=%" PRIu32 "s\n", state->code, state->remaining_seconds);
}

static esp_err_t owned(auth_service_snapshot_t *out) {
  if (s_ticket == 0)
    return ESP_ERR_INVALID_STATE;
  esp_err_t result = auth_service_peek(s_ticket, out);
  if (result != ESP_OK || out->owner != AUTH_SERVICE_CONSOLE || out->phase == AUTH_SERVICE_LOCKED) {
    s_ticket = 0;
    return ESP_ERR_INVALID_STATE;
  }
  return ESP_OK;
}

static int status(void) {
  auth_service_snapshot_t state = {0};
  esp_err_t result = s_ticket != 0 ? auth_service_peek(s_ticket, &state) : ESP_ERR_INVALID_STATE;
  if (result == ESP_OK && state.owner == AUTH_SERVICE_CONSOLE) {
    result = auth_service_snapshot(s_ticket, &state);
    if (state.phase == AUTH_SERVICE_LOCKED)
      s_ticket = 0;
  } else {
    s_ticket = 0;
    uint32_t ticket = auth_service_ticket();
    if (ticket == 0) {
      puts("Vault: locked. Use auth vault to inspect microSD file presence.");
      return 0;
    }
    result = auth_service_peek(ticket, &state);
  }
  if (result != ESP_OK)
    return failed(result);
  show(&state);
  bool is_end = state.error == ESP_ERR_NOT_FOUND &&
                (state.operation == AUTH_SERVICE_NEXT || state.operation == AUTH_SERVICE_PREVIOUS);
  return state.error == ESP_OK || is_end ? 0 : 1;
}

static int command(int argc, char **argv) {
  if (argc < COMMAND_ARGS) {
    usage();
    return 1;
  }
  const char *action = argv[1];
  if (argc == COMMAND_ARGS && strcmp(action, "help") == 0) {
    usage();
    return 0;
  }
  if (argc == COMMAND_ARGS && strcmp(action, "vault") == 0) {
    bool is_present = false;
    esp_err_t result = auth_vault_probe(&is_present);
    if (result != ESP_OK)
      return failed(result);
    puts(is_present ? "Vault files present; unlock verifies their integrity."
                    : "No vault files found on the mounted microSD.");
    return 0;
  }
  if (argc == COMMAND_ARGS && strcmp(action, "status") == 0)
    return status();
  bool is_create = strcmp(action, "create") == 0;
  if (is_create || strcmp(action, "unlock") == 0) {
    if (argc != (is_create ? CONFIRM_ARGS : VALUE_ARGS) ||
        (is_create && strcmp(argv[3], "--confirm") != 0))
      return failed(ESP_ERR_INVALID_ARG);
    size_t size = strnlen(argv[2], AUTH_VAULT_PASSWORD_MAX + 1);
    if (size < AUTH_VAULT_PASSWORD_MIN || size > AUTH_VAULT_PASSWORD_MAX)
      return failed(ESP_ERR_INVALID_ARG);
    if (auth_service_ticket() != 0)
      return failed(ESP_ERR_INVALID_STATE);
    uint32_t ticket = 0;
    esp_err_t result = auth_service_open(AUTH_SERVICE_CONSOLE, argv[2], is_create, &ticket);
    if (result != ESP_OK)
      return failed(result);
    s_ticket = ticket;
    printf("Accepted ticket=%" PRIu32 ". Opening, not yet unlocked. Poll auth status within 30s.\n",
           ticket);
    return 0;
  }
  if (argc == COMMAND_ARGS && strcmp(action, "lock") == 0) {
    auth_service_snapshot_t state;
    if (s_ticket == 0 && auth_service_ticket() == 0) {
      puts("Vault already locked.");
      return 0;
    }
    esp_err_t result = owned(&state);
    if (result == ESP_OK)
      result = auth_service_close(s_ticket);
    if (result != ESP_OK)
      return failed(result);
    puts("Lock requested. Poll auth status until locked; cleanup may still be pending.");
    return 0;
  }
  auth_service_op_t operation = 0;
  uint32_t id = 0;
  const char *text = NULL;
  if (strcmp(action, "next") == 0 || strcmp(action, "previous") == 0) {
    if (argc != COMMAND_ARGS && (argc != VALUE_ARGS || !parse_id(argv[2], &id)))
      return failed(ESP_ERR_INVALID_ARG);
    operation = strcmp(action, "next") == 0 ? AUTH_SERVICE_NEXT : AUTH_SERVICE_PREVIOUS;
  } else if (strcmp(action, "add") == 0 && argc == VALUE_ARGS) {
    operation = AUTH_SERVICE_ADD;
    text = argv[2];
  } else if (strcmp(action, "password") == 0 && argc == CONFIRM_ARGS &&
             strcmp(argv[3], "--confirm") == 0) {
    operation = AUTH_SERVICE_PASSWORD;
    text = argv[2];
  } else if (strcmp(action, "backup") == 0 && argc == VALUE_ARGS) {
    operation = AUTH_SERVICE_BACKUP;
    text = argv[2];
  } else if (strcmp(action, "erase") == 0 && argc == VALUE_ARGS &&
             strcmp(argv[2], "--confirm") == 0) {
    operation = AUTH_SERVICE_ERASE;
  } else if (strcmp(action, "passkey") == 0 && argc == VALUE_ARGS) {
    if (strcmp(argv[2], "start") == 0) {
      if (host_link_is_usb_transport()) {
        puts("USB Companion owns this port. Use native UI, BLE or WebUI for passkeys.");
        return failed(ESP_ERR_NOT_SUPPORTED);
      }
      operation = AUTH_SERVICE_PASSKEY_START;
    } else if (strcmp(argv[2], "stop") == 0)
      operation = AUTH_SERVICE_PASSKEY_STOP;
  } else if (strcmp(action, "code") == 0 || strcmp(action, "hotp") == 0 ||
             strcmp(action, "delete") == 0) {
    bool is_delete = strcmp(action, "delete") == 0;
    if (argc != (is_delete ? CONFIRM_ARGS : VALUE_ARGS) || !parse_id(argv[2], &id) || id == 0 ||
        (is_delete && strcmp(argv[3], "--confirm") != 0))
      return failed(ESP_ERR_INVALID_ARG);
    operation = is_delete                     ? AUTH_SERVICE_DELETE
                : strcmp(action, "hotp") == 0 ? AUTH_SERVICE_HOTP
                                              : AUTH_SERVICE_CODE;
  }
  if (operation == 0) {
    usage();
    return failed(ESP_ERR_INVALID_ARG);
  }
  auth_service_snapshot_t state;
  esp_err_t result = owned(&state);
  if (result == ESP_OK)
    result = auth_service_submit(s_ticket, operation, id, text);
  if (result != ESP_OK)
    return failed(result);
  puts("Accepted; not yet completed. Poll auth status. Do not resend after a lost reply.");
  return 0;
}

void register_auth_commands(void) {
  const esp_console_cmd_t auth = {.command = "auth",
                                  .help = "Vault, OTP accounts and USB passkey status/control",
                                  .hint = NULL,
                                  .func = command};
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_console_cmd_register(&auth));
}
