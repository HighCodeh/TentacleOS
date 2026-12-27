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

#include "auth_service.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "auth_crypto.h"
#include "auth_fido.h"
#include "ctaphid.h"
#include "cbor.h"
#include "led_control.h"
#include "power_manager.h"
#include "resource_mgr.h"
#include "sys_prio.h"
#include "sys_time.h"
#include "tusb_desc.h"

#define WORKER_STACK_BYTES   16384U
#define POLL_MS              10U
#define CLIENT_LEASE_MS      30000U
#define PRESENCE_TIMEOUT_MS  30000U
#define KEEPALIVE_MS         100U
#define USB_WRITE_TIMEOUT_MS 1000U
#define US_PER_MS            1000U
#define CTAP_MAKE_CREDENTIAL 1U
#define CTAP_GET_ASSERTION   2U
#define CTAP_RESET           7U
#define INIT_NONCE_BYTES     8U
#define PRESENCE_ALLOW       1U
#define PRESENCE_DENY        2U

typedef struct {
  uint8_t operation;
  uint32_t id;
  char text[AUTH_SERVICE_TEXT_MAX + 1];
} auth_service_request_t;
typedef struct {
  auth_vault_t *vault;
  auth_fido_t *fido;
  ctaphid_state_t hid;
  uint8_t response[AUTH_FIDO_MESSAGE_MAX + 1];
  auth_service_request_t queued;
  auth_service_request_t working;
  uint32_t ticket;
  uint32_t last_poll;
  uint32_t keepalive;
  res_handle_t grant;
  esp_err_t transport_error;
  uint8_t decision;
  bool is_create;
  bool is_cancelled;
  bool has_request;
  bool has_power;
  bool has_usb;
  bool had_native_route;
  bool has_route;
  bool is_processing;
  bool is_resynced;
  bool has_connected;
} auth_service_context_t;

static const char *TAG = "AUTH_SERVICE";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static auth_service_context_t *s_context;
static bool s_is_starting;
static uint32_t s_next_ticket;
static auth_service_snapshot_t s_snapshot;

static void worker(void *argument);
static uint32_t now_ms(void *context);
static bool cancelled(auth_service_context_t *context);
static esp_err_t opening_checkpoint(void *argument);
static esp_err_t start_usb(auth_service_context_t *context);
static esp_err_t stop_usb(auth_service_context_t *context);
static void pump_usb(auth_service_context_t *context);
static void send_packet(const ctaphid_packet_t *packet, void *argument);
static void keepalive(void *argument, uint8_t status);
static auth_fido_presence_t presence(void *argument);
static void request_party(auth_service_context_t *context);
static void finish_operation(esp_err_t result);
static void revoked(void *argument);
static void clear_usb_state(auth_service_context_t *context);
static esp_err_t snapshot(uint32_t ticket, auth_service_snapshot_t *out_snapshot, bool is_poll);

esp_err_t auth_service_open(auth_service_owner_t owner,
                            const char *password,
                            bool is_create,
                            uint32_t *out_ticket) {
  if (out_ticket == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_ticket = 0;
  if (owner >= AUTH_SERVICE_OWNER_COUNT || password == NULL)
    return ESP_ERR_INVALID_ARG;
  size_t length = strnlen(password, AUTH_VAULT_PASSWORD_MAX + 1);
  if (length < AUTH_VAULT_PASSWORD_MIN || length > AUTH_VAULT_PASSWORD_MAX)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  bool available = !s_is_starting && s_context == NULL && s_next_ticket != UINT32_MAX;
  if (available)
    s_is_starting = true;
  portEXIT_CRITICAL(&s_lock);
  if (!available)
    return ESP_ERR_INVALID_STATE;
  auth_service_context_t *context =
      heap_caps_calloc(1, sizeof(*context), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (context == NULL) {
    ESP_LOGE(TAG, "Cannot allocate authenticator worker state");
    led_signal_error();
    portENTER_CRITICAL(&s_lock);
    s_is_starting = false;
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_NO_MEM;
  }
  memcpy(context->working.text, password, length + 1);
  context->is_create = is_create;
  context->last_poll = now_ms(NULL);
  portENTER_CRITICAL(&s_lock);
  context->ticket = ++s_next_ticket;
  s_snapshot = (auth_service_snapshot_t){
      .ticket = context->ticket, .owner = owner, .phase = AUTH_SERVICE_OPENING, .is_busy = true};
  s_context = context;
  s_is_starting = false;
  portEXIT_CRITICAL(&s_lock);
  uint32_t ticket = context->ticket;
  if (xTaskCreatePinnedToCore(worker,
                              "authenticator",
                              WORKER_STACK_BYTES,
                              context,
                              SYS_PRIO_BACKGROUND_LO,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    portENTER_CRITICAL(&s_lock);
    s_context = NULL;
    s_snapshot.phase = AUTH_SERVICE_LOCKED;
    s_snapshot.is_busy = false;
    s_snapshot.error = ESP_ERR_NO_MEM;
    portEXIT_CRITICAL(&s_lock);
    auth_crypto_wipe(context, sizeof(*context));
    free(context);
    ESP_LOGE(TAG, "Cannot create authenticator worker");
    led_signal_error();
    return ESP_ERR_NO_MEM;
  }
  *out_ticket = ticket;
  return ESP_OK;
}

esp_err_t
auth_service_submit(uint32_t ticket, auth_service_op_t operation, uint32_t id, const char *text) {
  if (operation == 0 || operation >= AUTH_SERVICE_OP_COUNT || id > AUTH_VAULT_RECORD_COUNT ||
      ((operation == AUTH_SERVICE_ADD || operation == AUTH_SERVICE_PASSWORD ||
        operation == AUTH_SERVICE_BACKUP) &&
       text == NULL))
    return ESP_ERR_INVALID_ARG;
  size_t size = text == NULL ? 0 : strnlen(text, AUTH_SERVICE_TEXT_MAX + 1);
  if (size > AUTH_SERVICE_TEXT_MAX)
    return ESP_ERR_INVALID_SIZE;
  if ((operation == AUTH_SERVICE_PASSWORD &&
       (size < AUTH_VAULT_PASSWORD_MIN || size > AUTH_VAULT_PASSWORD_MAX)) ||
      (operation == AUTH_SERVICE_BACKUP && (size == 0 || size > AUTH_VAULT_BACKUP_NAME_MAX)) ||
      (operation >= AUTH_SERVICE_PASSWORD && id != 0) ||
      (operation != AUTH_SERVICE_ADD && operation != AUTH_SERVICE_PASSWORD &&
       operation != AUTH_SERVICE_BACKUP && size != 0))
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  esp_err_t result = ESP_ERR_INVALID_STATE;
  auth_service_context_t *context = s_context;
  if (context != NULL && context->ticket == ticket && !context->is_cancelled &&
      s_snapshot.phase == AUTH_SERVICE_READY && !s_snapshot.is_busy &&
      (!s_snapshot.is_passkey || operation == AUTH_SERVICE_PASSKEY_STOP)) {
    context->queued.operation = operation;
    context->queued.id = id;
    if (size != 0)
      memcpy(context->queued.text, text, size);
    context->queued.text[size] = '\0';
    context->has_request = true;
    context->last_poll = now_ms(NULL);
    s_snapshot.is_busy = true;
    s_snapshot.operation = operation;
    s_snapshot.error = ESP_OK;
    memset(s_snapshot.code, 0, sizeof(s_snapshot.code));
    result = ESP_OK;
  }
  portEXIT_CRITICAL(&s_lock);
  return result;
}

esp_err_t auth_service_snapshot(uint32_t ticket, auth_service_snapshot_t *out_snapshot) {
  return snapshot(ticket, out_snapshot, true);
}

esp_err_t auth_service_peek(uint32_t ticket, auth_service_snapshot_t *out_snapshot) {
  return snapshot(ticket, out_snapshot, false);
}

static esp_err_t snapshot(uint32_t ticket, auth_service_snapshot_t *out_snapshot, bool is_poll) {
  if (out_snapshot == NULL || ticket == 0)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  esp_err_t result = ticket == s_snapshot.ticket ? ESP_OK : ESP_ERR_INVALID_STATE;
  if (result == ESP_OK) {
    *out_snapshot = s_snapshot;
    if (is_poll && s_context != NULL)
      s_context->last_poll = now_ms(NULL);
  } else
    memset(out_snapshot, 0, sizeof(*out_snapshot));
  portEXIT_CRITICAL(&s_lock);
  if (result == ESP_OK)
    out_snapshot->is_time_synced = sys_time_state() == SYS_TIME_STATE_SYNCED;
  return result;
}

uint32_t auth_service_ticket(void) {
  portENTER_CRITICAL(&s_lock);
  uint32_t ticket = s_context == NULL ? 0 : s_context->ticket;
  portEXIT_CRITICAL(&s_lock);
  return ticket;
}

esp_err_t auth_service_close(uint32_t ticket) {
  portENTER_CRITICAL(&s_lock);
  esp_err_t result = ticket != 0 && ticket == s_snapshot.ticket ? ESP_OK : ESP_ERR_INVALID_STATE;
  if (result == ESP_OK && s_context != NULL) {
    s_context->is_cancelled = true;
    s_snapshot.phase = AUTH_SERVICE_CLOSING;
    s_snapshot.is_busy = true;
    s_snapshot.is_presence = false;
    memset(s_snapshot.code, 0, sizeof(s_snapshot.code));
  }
  portEXIT_CRITICAL(&s_lock);
  return result;
}

void auth_service_disconnect(void) {
  portENTER_CRITICAL(&s_lock);
  if (s_context != NULL && s_snapshot.owner == AUTH_SERVICE_COMPANION)
    s_context->is_cancelled = true;
  portEXIT_CRITICAL(&s_lock);
}

esp_err_t auth_service_confirm(uint32_t ticket, uint32_t presence_ticket, bool is_allow) {
  portENTER_CRITICAL(&s_lock);
  esp_err_t result = ESP_ERR_INVALID_STATE;
  if (s_context != NULL && s_context->ticket == ticket && !s_context->is_cancelled &&
      s_snapshot.is_presence && s_snapshot.presence_ticket == presence_ticket &&
      s_context->decision == 0) {
    s_context->decision = is_allow ? PRESENCE_ALLOW : PRESENCE_DENY;
    result = ESP_OK;
  }
  portEXIT_CRITICAL(&s_lock);
  return result;
}

static uint32_t now_ms(void *context) {
  (void)context;
  return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}
static bool cancelled(auth_service_context_t *context) {
  portENTER_CRITICAL(&s_lock);
  if ((uint32_t)(now_ms(NULL) - context->last_poll) >= CLIENT_LEASE_MS)
    context->is_cancelled = true;
  bool value = context->is_cancelled;
  portEXIT_CRITICAL(&s_lock);
  return value;
}
static void revoked(void *argument) {
  uint32_t ticket = (uint32_t)(uintptr_t)argument;
  portENTER_CRITICAL(&s_lock);
  if (s_context != NULL && s_context->ticket == ticket)
    s_context->is_cancelled = true;
  portEXIT_CRITICAL(&s_lock);
}
static void finish_operation(esp_err_t result) {
  portENTER_CRITICAL(&s_lock);
  s_snapshot.error = result;
  s_snapshot.is_busy = false;
  ++s_snapshot.revision;
  portEXIT_CRITICAL(&s_lock);
  if (result != ESP_OK && result != ESP_ERR_NOT_FOUND) {
    ESP_LOGW(TAG, "Authenticator operation: %s", esp_err_to_name(result));
    led_signal_warning();
  }
}
static esp_err_t opening_checkpoint(void *argument) {
  auth_service_context_t *context = argument;
  if (cancelled(context))
    return ESP_ERR_INVALID_STATE;
  vTaskDelay(1);
  return cancelled(context) ? ESP_ERR_INVALID_STATE : ESP_OK;
}
static void worker(void *argument) {
  auth_service_context_t *context = argument;
  const auth_crypto_progress_t progress = {.checkpoint = opening_checkpoint, .context = context};
  esp_err_t result = power_manager_no_sleep_acquire();
  context->has_power = result == ESP_OK;
  if (result == ESP_OK && psa_crypto_init() != PSA_SUCCESS)
    result = ESP_FAIL;
  if (result == ESP_OK && !cancelled(context))
    result = auth_vault_open_with_progress(
        context->working.text, context->is_create, &progress, &context->vault);
  auth_crypto_wipe(&context->working, sizeof(context->working));
  if (result != ESP_OK || context->vault == NULL)
    goto cleanup;
  portENTER_CRITICAL(&s_lock);
  bool is_cancelled = context->is_cancelled;
  if (!is_cancelled)
    s_snapshot.phase = AUTH_SERVICE_READY;
  portEXIT_CRITICAL(&s_lock);
  if (is_cancelled)
    goto cleanup;
  finish_operation(ESP_OK);
  ESP_LOGI(TAG, "Authenticator vault ready");
  led_signal_info();
  while (!cancelled(context)) {
    portENTER_CRITICAL(&s_lock);
    bool requested = context->has_request;
    if (requested) {
      context->working = context->queued;
      auth_crypto_wipe(&context->queued, sizeof(context->queued));
      context->has_request = false;
    }
    portEXIT_CRITICAL(&s_lock);
    if (requested) {
      auth_accounts_entry_t entry = {0};
      char code[AUTH_OTP_CODE_SIZE] = {0};
      uint32_t remaining = 0, id = context->working.id;
      switch (context->working.operation) {
        case AUTH_SERVICE_NEXT:
          result = auth_accounts_next(context->vault, id, &entry);
          break;
        case AUTH_SERVICE_PREVIOUS:
          result = auth_accounts_previous(context->vault, id, &entry);
          break;
        case AUTH_SERVICE_ADD:
          result = auth_accounts_add(context->vault, context->working.text, &id);
          if (result == ESP_OK)
            result = auth_accounts_next(context->vault, id - 1, &entry);
          break;
        case AUTH_SERVICE_CODE:
        case AUTH_SERVICE_HOTP:
          result = auth_accounts_next(
              context->vault, id == 0 ? AUTH_VAULT_RECORD_COUNT : id - 1, &entry);
          if (result == ESP_OK && entry.id != id)
            result = ESP_ERR_NOT_FOUND;
          if (result == ESP_OK)
            result = auth_accounts_code(context->vault,
                                        id,
                                        (uint64_t)sys_time_now(),
                                        sys_time_state() == SYS_TIME_STATE_SYNCED,
                                        context->working.operation == AUTH_SERVICE_HOTP,
                                        code,
                                        &remaining);
          break;
        case AUTH_SERVICE_DELETE:
          result = auth_accounts_delete(context->vault, id);
          break;
        case AUTH_SERVICE_PASSKEY_START:
          result = start_usb(context);
          break;
        case AUTH_SERVICE_PASSKEY_STOP:
          result = stop_usb(context);
          break;
        case AUTH_SERVICE_PASSWORD:
          result = auth_vault_change_password(context->vault, context->working.text, &progress);
          break;
        case AUTH_SERVICE_BACKUP:
          result = auth_vault_backup(context->vault, context->working.text);
          break;
        case AUTH_SERVICE_ERASE:
          result = auth_vault_erase(context->vault);
          break;
        default:
          result = ESP_ERR_INVALID_ARG;
          break;
      }
      portENTER_CRITICAL(&s_lock);
      s_snapshot.entry = entry;
      memcpy(s_snapshot.code, code, sizeof(code));
      s_snapshot.remaining_seconds = remaining;
      portEXIT_CRITICAL(&s_lock);
      uint8_t operation = context->working.operation;
      auth_crypto_wipe(&context->working, sizeof(context->working));
      auth_crypto_wipe(code, sizeof(code));
      finish_operation(result);
      if (result == ESP_OK && operation >= AUTH_SERVICE_PASSWORD) {
        ESP_LOGI(TAG, "Vault maintenance completed: %u", operation);
        led_signal_info();
      }
      if (operation == AUTH_SERVICE_ERASE && result == ESP_OK)
        goto cleanup;
    }
    if (context->has_usb) {
      pump_usb(context);
      bool connected = false;
      esp_err_t connection = busb_auth_connection(&connected);
      if (connection != ESP_OK) {
        result = connection;
        break;
      }
      portENTER_CRITICAL(&s_lock);
      s_snapshot.is_connected = connected;
      portEXIT_CRITICAL(&s_lock);
      if (context->has_connected && !connected) {
        result = ESP_ERR_INVALID_STATE;
        break;
      }
      context->has_connected |= connected;
      if (context->transport_error != ESP_OK) {
        result = context->transport_error;
        break;
      }
    }
    uint32_t stack_min_bytes = uxTaskGetStackHighWaterMark(NULL);
    portENTER_CRITICAL(&s_lock);
    s_snapshot.stack_min_bytes = stack_min_bytes;
    portEXIT_CRITICAL(&s_lock);
    vTaskDelay(pdMS_TO_TICKS(POLL_MS));
  }
cleanup:
  portENTER_CRITICAL(&s_lock);
  s_snapshot.phase = AUTH_SERVICE_CLOSING;
  s_snapshot.is_busy = true;
  s_snapshot.is_presence = false;
  memset(s_snapshot.code, 0, sizeof(s_snapshot.code));
  portEXIT_CRITICAL(&s_lock);
  for (;;) {
    esp_err_t stopped = stop_usb(context);
    if (stopped == ESP_OK)
      break;
    portENTER_CRITICAL(&s_lock);
    s_snapshot.error = stopped;
    portEXIT_CRITICAL(&s_lock);
    vTaskDelay(pdMS_TO_TICKS(KEEPALIVE_MS));
  }
  auth_vault_close(context->vault);
  context->vault = NULL;
  while (context->has_power) {
    esp_err_t released = power_manager_no_sleep_release();
    if (released == ESP_OK)
      context->has_power = false;
    else {
      portENTER_CRITICAL(&s_lock);
      s_snapshot.error = released;
      portEXIT_CRITICAL(&s_lock);
      vTaskDelay(pdMS_TO_TICKS(KEEPALIVE_MS));
    }
  }
  portENTER_CRITICAL(&s_lock);
  s_snapshot.phase = AUTH_SERVICE_LOCKED;
  s_snapshot.is_busy = false;
  s_snapshot.error = result;
  s_snapshot.is_passkey = false;
  memset(&s_snapshot.entry, 0, sizeof(s_snapshot.entry));
  memset(s_snapshot.relying_party, 0, sizeof(s_snapshot.relying_party));
  s_context = NULL;
  portEXIT_CRITICAL(&s_lock);
  auth_crypto_wipe(context, sizeof(*context));
  free(context);
  if (result != ESP_OK) {
    ESP_LOGW(TAG, "Authenticator closed: %s", esp_err_to_name(result));
    led_signal_warning();
  } else {
    ESP_LOGI(TAG, "Authenticator closed");
    led_signal_info();
  }
  vTaskDelete(NULL);
}

static esp_err_t start_usb(auth_service_context_t *context) {
  if (context->has_usb || context->fido != NULL)
    return ESP_ERR_INVALID_STATE;
  const res_request_t request = {.id = RES_HID_USB,
                                 .lane = RES_LANE_MAIN,
                                 .owner_kind = RES_OWNER_SYSTEM,
                                 .on_revoke = revoked,
                                 .user = (void *)(uintptr_t)context->ticket};
  esp_err_t result = resource_acquire(&request, &context->grant);
  if (result != ESP_OK)
    return result;
  auth_fido_hooks_t hooks = {
      .context = context, .presence = presence, .keepalive = keepalive, .now = now_ms};
  result = auth_fido_open(context->vault, &hooks, &context->fido);
  if (result != ESP_OK)
    goto cleanup;
  ctaphid_init(&context->hid);
  context->transport_error = ESP_OK;
  context->had_native_route = usb_mux_is_native();
  result = busb_auth_open();
  if (result != ESP_OK)
    goto cleanup;
  context->has_usb = true;
  context->has_route = true;
  result = usb_mux_set_native(true);
  if (result != ESP_OK || cancelled(context))
    goto cleanup;
  portENTER_CRITICAL(&s_lock);
  s_snapshot.is_passkey = true;
  portEXIT_CRITICAL(&s_lock);
  return ESP_OK;
cleanup:
  if (result == ESP_OK)
    result = ESP_ERR_INVALID_STATE;
  esp_err_t stopped = stop_usb(context);
  if (stopped != ESP_OK) {
    portENTER_CRITICAL(&s_lock);
    context->is_cancelled = true;
    portEXIT_CRITICAL(&s_lock);
  }
  return result;
}
static void clear_usb_state(auth_service_context_t *context) {
  auth_crypto_wipe(&context->hid, sizeof(context->hid));
  auth_crypto_wipe(context->response, sizeof(context->response));
  context->transport_error = ESP_OK;
  context->has_connected = false;
  portENTER_CRITICAL(&s_lock);
  s_snapshot.is_passkey = false;
  s_snapshot.is_connected = false;
  s_snapshot.is_presence = false;
  portEXIT_CRITICAL(&s_lock);
}
static esp_err_t stop_usb(auth_service_context_t *context) {
  if (context->has_usb) {
    esp_err_t result = busb_auth_close();
    if (result != ESP_OK)
      return result;
    context->has_usb = false;
  }
  if (context->has_route) {
    esp_err_t result = usb_mux_set_native(context->had_native_route);
    if (result != ESP_OK)
      return result;
    context->has_route = false;
  }
  auth_fido_close(context->fido);
  context->fido = NULL;
  if (context->grant != RES_HANDLE_NONE) {
    esp_err_t result = resource_release(context->grant);
    if (result != ESP_OK)
      return result;
    context->grant = RES_HANDLE_NONE;
  }
  clear_usb_state(context);
  return ESP_OK;
}
static void send_packet(const ctaphid_packet_t *packet, void *argument) {
  auth_service_context_t *context = argument;
  if (context->transport_error != ESP_OK)
    return;
  uint32_t start = now_ms(NULL);
  esp_err_t result;
  do {
    result = busb_auth_send((const uint8_t *)packet);
    if (result != ESP_ERR_TIMEOUT)
      break;
    vTaskDelay(pdMS_TO_TICKS(POLL_MS));
  } while ((uint32_t)(now_ms(NULL) - start) < USB_WRITE_TIMEOUT_MS && !cancelled(context));
  if (result != ESP_OK)
    context->transport_error = result;
}
static void keepalive(void *argument, uint8_t status) {
  auth_service_context_t *context = argument;
  uint32_t now = now_ms(NULL);
  if ((uint32_t)(now - context->keepalive) < KEEPALIVE_MS)
    return;
  context->keepalive = now;
  ctaphid_packet_t packet;
  ctaphid_create_init_packet(&packet, context->hid.buffer.cid, CTAPHID_KEEPALIVE, 1);
  packet.pkt.init.payload[0] = status;
  send_packet(&packet, context);
}
static auth_fido_presence_t presence(void *argument) {
  auth_service_context_t *context = argument;
  portENTER_CRITICAL(&s_lock);
  context->decision = 0;
  ++s_snapshot.presence_ticket;
  s_snapshot.is_presence = true;
  portEXIT_CRITICAL(&s_lock);
  uint32_t start = now_ms(NULL);
  auth_fido_presence_t result = AUTH_FIDO_TIMEOUT;
  while ((uint32_t)(now_ms(NULL) - start) < PRESENCE_TIMEOUT_MS) {
    pump_usb(context);
    if (cancelled(context) || context->hid.buffer.cancel || context->is_resynced ||
        context->transport_error != ESP_OK) {
      result = AUTH_FIDO_CANCEL;
      break;
    }
    portENTER_CRITICAL(&s_lock);
    uint8_t decision = context->decision;
    portEXIT_CRITICAL(&s_lock);
    if (decision != 0) {
      result = decision == PRESENCE_ALLOW ? AUTH_FIDO_ALLOW : AUTH_FIDO_DENY;
      break;
    }
    keepalive(context, 2);
    vTaskDelay(pdMS_TO_TICKS(POLL_MS));
  }
  portENTER_CRITICAL(&s_lock);
  s_snapshot.is_presence = false;
  context->decision = 0;
  portEXIT_CRITICAL(&s_lock);
  return result;
}
static void request_party(auth_service_context_t *context) {
  char party[AUTH_SERVICE_RP_MAX + 1] = {0};
  uint8_t *data = context->hid.buffer.payload;
  size_t size = context->hid.buffer.payload_length;
  if (size > 1 && (data[0] == CTAP_MAKE_CREDENTIAL || data[0] == CTAP_GET_ASSERTION)) {
    CborParser parser;
    CborValue root, map;
    if (cbor_parser_init(data + 1, size - 1, 0, &parser, &root) == CborNoError &&
        cbor_value_is_map(&root) && cbor_value_enter_container(&root, &map) == CborNoError) {
      while (!cbor_value_at_end(&map)) {
        int key = 0;
        if (!cbor_value_is_integer(&map) || cbor_value_get_int_checked(&map, &key) != CborNoError ||
            cbor_value_advance(&map) != CborNoError)
          break;
        int target = data[0] == CTAP_MAKE_CREDENTIAL ? 2 : 1;
        if (key == target) {
          CborValue value = map;
          if (data[0] == CTAP_MAKE_CREDENTIAL &&
              cbor_value_map_find_value(&map, "id", &value) != CborNoError)
            break;
          size_t length = sizeof(party) - 1;
          if (!cbor_value_is_text_string(&value) ||
              cbor_value_copy_text_string(&value, party, &length, NULL) != CborNoError)
            party[0] = '\0';
          break;
        }
        if (cbor_value_advance(&map) != CborNoError)
          break;
      }
    }
  }
  portENTER_CRITICAL(&s_lock);
  memcpy(s_snapshot.relying_party, party, sizeof(party));
  s_snapshot.is_reset = size != 0 && data[0] == CTAP_RESET;
  portEXIT_CRITICAL(&s_lock);
}
static void pump_usb(auth_service_context_t *context) {
  ctaphid_packet_t packet, reply;
  esp_err_t received = busb_auth_receive((uint8_t *)&packet);
  if (received == ESP_ERR_NOT_FOUND) {
    if (!context->is_processing &&
        ctaphid_has_incomplete_message_timeout(&context->hid, now_ms(NULL))) {
      ctaphid_create_error_packet(&reply, context->hid.buffer.cid, CTAP1_ERR_TIMEOUT);
      send_packet(&reply, context);
      ctaphid_reset_to_idle(&context->hid);
    }
    return;
  }
  if (received != ESP_OK) {
    context->transport_error = received;
    return;
  }
  uint8_t error = 0;
  ctaphid_process_packet_result_t result =
      ctaphid_process_packet(&context->hid, &packet, now_ms(NULL), &error);
  if (result == CTAPHID_RESULT_ERROR) {
    ctaphid_create_error_packet(&reply, packet.cid, error);
    send_packet(&reply, context);
  } else if (result == CTAPHID_RESULT_ALLOCATE_CHANNEL ||
             result == CTAPHID_RESULT_DISCARD_INCOMPLETE_MESSAGE) {
    uint32_t channel = result == CTAPHID_RESULT_ALLOCATE_CHANNEL
                           ? ctaphid_allocate_channel(&context->hid)
                           : packet.cid;
    if (channel == 0) {
      ctaphid_create_error_packet(&reply, packet.cid, CTAP1_ERR_CHANNEL_BUSY);
    } else {
      ctaphid_create_ctaphid_init_response_packet(&reply,
                                                  packet.pkt.init.payload,
                                                  packet.cid,
                                                  channel,
                                                  1,
                                                  0,
                                                  0,
                                                  CTAPHID_CAPABILITY_CBOR |
                                                      CTAPHID_CAPABILITY_NMSG);
      if (context->is_processing && packet.cid == context->hid.buffer.cid)
        context->is_resynced = true;
    }
    send_packet(&reply, context);
  } else if (result == CTAPHID_RESULT_MESSAGE && !context->is_processing) {
    context->is_processing = true;
    context->is_resynced = false;
    uint32_t channel = context->hid.buffer.cid;
    uint8_t command = context->hid.buffer.cmd;
    size_t size = context->hid.buffer.payload_length;
    if (command == CTAPHID_PING) {
      ctaphid_message_to_packets(
          channel, command, size, context->hid.buffer.payload, send_packet, context);
    } else if (command == CTAPHID_CBOR && size != 0 && size <= AUTH_FIDO_MESSAGE_MAX) {
      request_party(context);
      size_t output = 0;
      esp_err_t handled = auth_fido_request(context->fido,
                                            context->hid.buffer.payload,
                                            size,
                                            context->response,
                                            sizeof(context->response),
                                            &output);
      if (handled != ESP_OK)
        context->transport_error = handled;
      else if (!context->is_resynced)
        ctaphid_message_to_packets(
            channel, command, output, context->response, send_packet, context);
    } else {
      ctaphid_create_error_packet(&reply,
                                  channel,
                                  command == CTAPHID_CBOR ? CTAP1_ERR_INVALID_LENGTH
                                                          : CTAP1_ERR_INVALID_COMMAND);
      send_packet(&reply, context);
    }
    auth_crypto_wipe(context->response, sizeof(context->response));
    auth_crypto_wipe(context->hid.buffer.payload, sizeof(context->hid.buffer.payload));
    ctaphid_reset_to_idle(&context->hid);
    context->is_processing = false;
  }
}
