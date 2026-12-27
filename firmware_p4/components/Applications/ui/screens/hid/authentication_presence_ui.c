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

#include "authentication_presence_ui.h"

#include <stdint.h>

#include "esp_log.h"
#include "esp_timer.h"

#include "auth_service.h"
#include "input_manager.h"
#include "keyboard_ui.h"
#include "msgbox_ui.h"
#include "ui_manager.h"

#define PRESENCE_GUARD_US INT64_C(400000)

static const char *TAG = "AUTH_PRESENCE_UI";
static uint32_t s_ticket;
static uint32_t s_presence;
static uint32_t s_physical;
static int64_t s_opened;
static bool s_is_visible;

static void decide(bool is_confirm);

void authentication_presence_ui_poll(void) {
  auth_service_snapshot_t snapshot;
  uint32_t ticket = auth_service_ticket();
  bool is_pending =
      ticket != 0 && auth_service_peek(ticket, &snapshot) == ESP_OK &&
      (snapshot.owner == AUTH_SERVICE_COMPANION || snapshot.owner == AUTH_SERVICE_CONSOLE) &&
      snapshot.is_presence && snapshot.phase == AUTH_SERVICE_READY;
  if (s_is_visible &&
      (!is_pending || ticket != s_ticket || snapshot.presence_ticket != s_presence)) {
    s_is_visible = false;
    if (msgbox_is_owned(decide))
      msgbox_close();
  }
  if (!is_pending || s_is_visible || ui_current_screen() == SCREEN_AUTHENTICATION ||
      msgbox_is_open() || keyboard_is_open() ||
      (ticket == s_ticket && snapshot.presence_ticket == s_presence))
    return;
  s_ticket = ticket;
  s_presence = snapshot.presence_ticket;
  s_physical = input_physical_press_generation(INPUT_BTN_OK);
  s_opened = esp_timer_get_time();
  msgbox_open_ex(NULL,
                 snapshot.is_reset ? "Erase all passkeys and the FIDO PIN?\nOTP accounts "
                                     "remain.\nPress physical OK to confirm."
                                   : "USB passkey request.\nReview the website on your "
                                     "computer.\nSelect Approve, press physical OK.",
                 "Approve",
                 "Reject",
                 decide,
                 false);
  s_is_visible = msgbox_is_owned(decide);
  if (!s_is_visible) {
    ESP_LOGE(TAG, "Cannot show passkey confirmation");
    (void)auth_service_confirm(s_ticket, s_presence, false);
  }
}

static void decide(bool is_confirm) {
  if (!s_is_visible)
    return;
  s_is_visible = false;
  bool is_physical = input_physical_press_generation(INPUT_BTN_OK) != s_physical &&
                     esp_timer_get_time() - s_opened >= PRESENCE_GUARD_US;
  (void)auth_service_confirm(s_ticket, s_presence, is_confirm && is_physical);
}
