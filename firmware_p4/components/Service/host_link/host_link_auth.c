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

#include "host_link_auth.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_log.h"

#include "auth_crypto.h"
#include "auth_service.h"
#include "host_link.h"
#include "spi_protocol.h"

#define STATUS_SIZE         436U
#define CONTROL_HEADER_SIZE 9U
#define BYTE_BITS           8U
#define FLAG_BUSY           1U
#define FLAG_PASSKEY        2U
#define FLAG_CONNECTED      4U
#define FLAG_PRESENCE       8U
#define FLAG_RESET          16U
#define FLAG_USB_CONFLICT   32U
#define FLAG_TIME_SYNCED    64U

static const char *TAG = "HOST_AUTH";
static atomic_uint_least32_t s_ticket;

static uint32_t read_u32(const uint8_t *data);
static void write_u32(uint8_t *data, uint32_t value);
static uint8_t status(uint8_t *out, uint16_t capacity, uint16_t *out_length);

bool host_auth_is_active(void) {
  uint32_t ticket = atomic_load(&s_ticket);
  return ticket != 0 && auth_service_ticket() == ticket;
}

void host_auth_stop(void) {
  auth_service_disconnect();
}

uint8_t host_auth_handle(uint16_t command,
                         const uint8_t *payload,
                         uint16_t length,
                         uint8_t *out,
                         uint16_t capacity,
                         uint16_t *out_length) {
  if (out == NULL || out_length == NULL || (length != 0 && payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command == SPI_ID_AUTH_OPEN) {
    if (length < AUTH_VAULT_PASSWORD_MIN + 1 || length > AUTH_VAULT_PASSWORD_MAX + 1 ||
        payload[0] > 1 || memchr(payload + 1, 0, length - 1) != NULL || capacity < sizeof(uint32_t))
      return SPI_STATUS_INVALID_ARG;
    if (host_auth_is_active())
      return SPI_STATUS_BUSY;
    char password[AUTH_VAULT_PASSWORD_MAX + 1] = {0};
    memcpy(password, payload + 1, length - 1);
    uint32_t ticket = 0;
    esp_err_t result =
        auth_service_open(AUTH_SERVICE_COMPANION, password, payload[0] != 0, &ticket);
    auth_crypto_wipe(password, sizeof(password));
    if (result != ESP_OK) {
      ESP_LOGW(TAG, "Authenticator admission failed: %s", esp_err_to_name(result));
      return result == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
    }
    atomic_store(&s_ticket, ticket);
    write_u32(out, ticket);
    *out_length = sizeof(ticket);
    return SPI_STATUS_OK;
  }
  if (capacity < STATUS_SIZE)
    return SPI_STATUS_INVALID_ARG;
  uint32_t ticket = atomic_load(&s_ticket);
  if (command == SPI_ID_AUTH_CLOSE && length == 0) {
    if (ticket != 0)
      (void)auth_service_close(ticket);
    return status(out, capacity, out_length);
  }
  if (length < sizeof(uint32_t) || ticket == 0 || read_u32(payload) != ticket)
    return SPI_STATUS_INVALID_ARG;
  if (command == SPI_ID_AUTH_STATUS && length == sizeof(uint32_t))
    return status(out, capacity, out_length);
  if (command == SPI_ID_AUTH_CLOSE && length == sizeof(uint32_t)) {
    if (auth_service_close(ticket) != ESP_OK)
      return SPI_STATUS_ERROR;
    return status(out, capacity, out_length);
  }
  if (command != SPI_ID_AUTH_CONTROL)
    return SPI_STATUS_UNSUPPORTED;
  if (length < CONTROL_HEADER_SIZE || length > CONTROL_HEADER_SIZE + AUTH_SERVICE_TEXT_MAX ||
      payload[4] == 0 || payload[4] >= AUTH_SERVICE_OP_COUNT ||
      (payload[4] != AUTH_SERVICE_ADD && payload[4] != AUTH_SERVICE_PASSWORD &&
       payload[4] != AUTH_SERVICE_BACKUP && length != CONTROL_HEADER_SIZE) ||
      memchr(payload + CONTROL_HEADER_SIZE, 0, length - CONTROL_HEADER_SIZE) != NULL)
    return SPI_STATUS_INVALID_ARG;
  if (payload[4] == AUTH_SERVICE_PASSKEY_START && host_link_is_usb_transport())
    return SPI_STATUS_UNSUPPORTED;
  // The worker owns this text after admission, including replacement passwords.
  char text[AUTH_SERVICE_TEXT_MAX + 1];
  memcpy(text, payload + CONTROL_HEADER_SIZE, length - CONTROL_HEADER_SIZE);
  text[length - CONTROL_HEADER_SIZE] = '\0';
  esp_err_t result = auth_service_submit(ticket, payload[4], read_u32(payload + 5), text);
  auth_crypto_wipe(text, sizeof(text));
  if (result != ESP_OK)
    return result == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
  return status(out, capacity, out_length);
}

static uint32_t read_u32(const uint8_t *data) {
  uint32_t value = 0;
  for (size_t i = 0; i < sizeof(value); ++i)
    value |= (uint32_t)data[i] << (BYTE_BITS * i);
  return value;
}
static void write_u32(uint8_t *data, uint32_t value) {
  for (size_t i = 0; i < sizeof(value); ++i)
    data[i] = (uint8_t)(value >> (BYTE_BITS * i));
}
static uint8_t status(uint8_t *out, uint16_t capacity, uint16_t *out_length) {
  if (capacity < STATUS_SIZE)
    return SPI_STATUS_ERROR;
  uint32_t ticket = atomic_load(&s_ticket);
  auth_service_snapshot_t snapshot = {0};
  if (ticket != 0 && auth_service_snapshot(ticket, &snapshot) != ESP_OK)
    return SPI_STATUS_ERROR;
  memset(out, 0, STATUS_SIZE);
  out[0] = 1;
  out[1] = snapshot.phase;
  out[2] = snapshot.owner;
  out[3] = snapshot.operation;
  out[4] = (snapshot.is_busy ? FLAG_BUSY : 0) | (snapshot.is_passkey ? FLAG_PASSKEY : 0) |
           (snapshot.is_connected ? FLAG_CONNECTED : 0) |
           (snapshot.is_presence ? FLAG_PRESENCE : 0) | (snapshot.is_reset ? FLAG_RESET : 0) |
           (snapshot.is_time_synced ? FLAG_TIME_SYNCED : 0) |
           (host_link_is_usb_transport() ? FLAG_USB_CONFLICT : 0);
  write_u32(out + 8, snapshot.ticket);
  write_u32(out + 12, snapshot.revision);
  write_u32(out + 16, (uint32_t)snapshot.error);
  write_u32(out + 20, snapshot.presence_ticket);
  write_u32(out + 24, snapshot.remaining_seconds);
  write_u32(out + 28, snapshot.stack_min_bytes);
  write_u32(out + 32, snapshot.entry.id);
  write_u32(out + 36, snapshot.entry.period);
  out[40] = snapshot.entry.type;
  out[41] = snapshot.entry.digits;
  memcpy(out + 42, snapshot.entry.label, sizeof(snapshot.entry.label));
  memcpy(out + 107, snapshot.entry.issuer, sizeof(snapshot.entry.issuer));
  memcpy(out + 172, snapshot.code, sizeof(snapshot.code));
  memcpy(out + 181, snapshot.relying_party, sizeof(snapshot.relying_party));
  *out_length = STATUS_SIZE;
  return SPI_STATUS_OK;
}
