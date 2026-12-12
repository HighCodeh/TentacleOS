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

#include "host_link_ethernet.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_log.h"

#include "companion_session.h"
#include "ethernet_share.h"
#include "host_link.h"
#include "led_control.h"
#include "spi_protocol.h"

#define STATUS_VERSION 1U
#define SSID_BYTES     33U

static const char *TAG = "HOST_ETHERNET";
typedef struct __attribute__((packed)) {
  uint8_t version, running, state, stage;
  uint32_t ticket;
  int32_t error;
  uint32_t ip, received, transmitted;
  char ssid[SSID_BYTES];
  char power_detail[ETHERNET_SHARE_POWER_DETAIL_SIZE];
} host_ethernet_status_t;

static atomic_bool s_owned;
static bool s_stopping;
static uint32_t s_ticket;

bool host_ethernet_is_active(void) {
  return atomic_load(&s_owned);
}

void host_ethernet_tick(void) {
  if (s_stopping && !ethernet_share_is_running()) {
    s_stopping = false;
    atomic_store(&s_owned, false);
  }
}

void host_ethernet_stop(void) {
  if (!atomic_load(&s_owned))
    return;
  s_stopping = true;
  ethernet_share_stop();
  host_ethernet_tick();
}

uint8_t host_ethernet_handle(uint16_t command,
                             const uint8_t *payload,
                             uint16_t length,
                             uint8_t *out,
                             uint16_t capacity,
                             uint16_t *out_length) {
  if (out_length == NULL)
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (out == NULL)
    return SPI_STATUS_INVALID_ARG;
  host_ethernet_tick();
  if (command == SPI_ID_HOST_ETHERNET_START) {
    if (length != 0 || capacity < sizeof(s_ticket))
      return SPI_STATUS_INVALID_ARG;
    companion_session_snapshot_t session;
    companion_session_get(&session);
    if (!session.is_exclusive || session.transport != COMPANION_TRANSPORT_WEB ||
        session.state != COMPANION_SESSION_CONNECTED || atomic_load(&s_owned) ||
        !host_link_peripherals_are_idle())
      return SPI_STATUS_BUSY;
    esp_err_t error = ethernet_share_start_companion();
    if (error != ESP_OK) {
      ESP_LOGW(TAG, "Ethernet start rejected: %s", esp_err_to_name(error));
      led_signal_warning();
      return SPI_STATUS_BUSY;
    }
    if (++s_ticket == 0)
      ++s_ticket;
    s_stopping = false;
    atomic_store(&s_owned, true);
    memcpy(out, &s_ticket, sizeof(s_ticket));
    *out_length = sizeof(s_ticket);
    ESP_LOGI(TAG, "Ethernet sharing requested");
    led_signal_info();
    return SPI_STATUS_OK;
  }
  if (command != SPI_ID_HOST_ETHERNET_STATUS && command != SPI_ID_HOST_ETHERNET_STOP)
    return SPI_STATUS_NOT_FOUND;
  if (length != sizeof(s_ticket) || payload == NULL)
    return SPI_STATUS_INVALID_ARG;
  uint32_t ticket;
  memcpy(&ticket, payload, sizeof(ticket));
  if (ticket == 0 || ticket != s_ticket)
    return SPI_STATUS_NOT_FOUND;
  if (command == SPI_ID_HOST_ETHERNET_STOP) {
    host_ethernet_stop();
    return SPI_STATUS_OK;
  }
  if (capacity < sizeof(host_ethernet_status_t))
    return SPI_STATUS_INVALID_ARG;
  ethernet_share_snapshot_t snapshot;
  ethernet_share_get(&snapshot);
  host_ethernet_status_t response = {
      .version = STATUS_VERSION,
      .running = atomic_load(&s_owned),
      .state = snapshot.state,
      .stage = snapshot.stage,
      .ticket = s_ticket,
      .error = snapshot.error,
      .ip = snapshot.ip,
      .received = snapshot.received,
      .transmitted = snapshot.transmitted,
  };
  memcpy(response.ssid, snapshot.ssid, sizeof(response.ssid));
  memcpy(response.power_detail, snapshot.power_detail, sizeof(response.power_detail));
  memcpy(out, &response, sizeof(response));
  *out_length = sizeof(response);
  return SPI_STATUS_OK;
}
