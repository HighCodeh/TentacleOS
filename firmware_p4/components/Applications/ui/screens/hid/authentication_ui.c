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

#include "authentication_ui.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"

#include "auth_crypto.h"
#include "auth_service.h"
#include "control_skin_ui.h"
#include "keyboard_ui.h"
#include "input_manager.h"
#include "led_control.h"
#include "menu_component_ui.h"
#include "notify_ui.h"
#include "sys_time.h"
#include "time_settings_ui.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_theme.h"

#define AUTH_ICON         "/assets/icons/usb.bin"
#define REFRESH_MS        200U
#define CODE_REFRESH_US   INT64_C(1000000)
#define CARD_PADDING      10
#define CARD_GAP          6
#define PRESENCE_GUARD_US INT64_C(400000)

typedef enum {
  PAGE_LOCKED,
  PAGE_MAIN,
  PAGE_ACCOUNTS,
  PAGE_PASSKEYS,
  PAGE_PRESENCE,
  PAGE_DELETE,
  PAGE_CREATE,
  PAGE_WAIT,
  PAGE_COUNT
} auth_ui_page_t;
typedef enum {
  EDIT_NONE,
  EDIT_UNLOCK,
  EDIT_CREATE,
  EDIT_CONFIRM,
  EDIT_ACCOUNT,
  EDIT_COUNT
} auth_ui_edit_t;

static const char *TAG = "AUTHENTICATION_UI";
static lv_obj_t *s_screen;
static lv_timer_t *s_timer;
static EXT_RAM_BSS_ATTR menu_component_t s_menu;
static EXT_RAM_BSS_ATTR auth_service_snapshot_t s_state;
static EXT_RAM_BSS_ATTR char s_password[AUTH_VAULT_PASSWORD_MAX + 1];
static lv_obj_t *s_title;
static lv_obj_t *s_value;
static lv_obj_t *s_detail;
static lv_obj_t *s_progress;
static uint32_t s_generation;
static uint32_t s_ticket;
static uint32_t s_presence_ticket;
static uint32_t s_physical_press;
static uint32_t s_selected_id;
static uint32_t s_after_id;
static uint32_t s_seen_revision;
static bool s_is_owner;
static bool s_is_ready;
static bool s_is_leaving;
static screen_id_t s_destination;
static auth_ui_page_t s_page;
static auth_ui_edit_t s_edit;
static int64_t s_next_code;
static int64_t s_presence_at;

static void build(auth_ui_page_t page);
static void refresh(lv_timer_t *timer);
static void input(const input_event_t *event, void *context);
static void clicked(lv_event_t *event);
static void activate(int selection);
static void edited(const char *text, void *context);
static void edit(auth_ui_edit_t mode);
static void leave(screen_id_t destination);
static esp_err_t submit(auth_service_op_t operation, uint32_t id, const char *text);
static void report(esp_err_t result);

void authentication_ui_open(void) {
  s_ticket = auth_service_ticket();
  s_is_owner = false;
  s_is_leaving = false;
  s_edit = EDIT_NONE;
  s_selected_id = 0;
  s_seen_revision = 0;
  s_after_id = 0;
  s_next_code = 0;
  s_state = (auth_service_snapshot_t){0};
  if (s_ticket != 0 && auth_service_snapshot(s_ticket, &s_state) == ESP_OK)
    s_is_owner = s_state.owner == AUTH_SERVICE_NATIVE;
  build(s_ticket == 0 ? PAGE_LOCKED : PAGE_WAIT);
}

void authentication_ui_close(void) {
  s_is_ready = false;
  ++s_generation;
  if (s_timer != NULL) {
    lv_timer_delete(s_timer);
    s_timer = NULL;
  }
  if (s_edit != EDIT_NONE && keyboard_is_open())
    keyboard_close();
  s_edit = EDIT_NONE;
  auth_crypto_wipe(s_password, sizeof(s_password));
  if (s_is_owner && s_ticket != 0)
    (void)auth_service_close(s_ticket);
  auth_crypto_wipe(&s_state, sizeof(s_state));
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font) {
  lv_obj_t *object = lv_label_create(parent);
  if (object == NULL)
    return NULL;
  lv_obj_set_width(object, LV_PCT(100));
  lv_label_set_long_mode(object, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_font(object, font, 0);
  lv_obj_set_style_text_color(object, current_theme.text_main, 0);
  lv_label_set_text(object, text);
  return object;
}

static bool action(const char *text) {
  lv_obj_t *row = menu_component_add_item(&s_menu, NULL, text);
  return row != NULL &&
         lv_obj_add_event_cb(
             row, clicked, LV_EVENT_SHORT_CLICKED, (void *)(uintptr_t)s_generation) != NULL;
}

static void build(auth_ui_page_t page) {
  s_is_ready = false;
  ++s_generation;
  if (s_timer != NULL) {
    lv_timer_delete(s_timer);
    s_timer = NULL;
  }
  s_page = page;
  s_progress = NULL;
  s_edit = EDIT_NONE;
  ui_input_set_screen_handler(input, NULL);
  lv_obj_t *root = ui_chrome_screen_create();
  if (root == NULL)
    goto failure;
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  s_screen = root;
  s_menu = menu_component_create(root, "AUTHENTICATION", AUTH_ICON);
  if (s_menu.screen == NULL)
    goto failure;
  lv_obj_t *card = lv_obj_create(s_menu.items_cont);
  if (card == NULL)
    goto failure;
  lv_obj_set_width(card, LV_PCT(100));
  lv_obj_set_height(card, LV_SIZE_CONTENT);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
  control_skin_surface_init(card, 0);
  lv_obj_set_style_pad_all(card, CARD_PADDING, 0);
  lv_obj_set_style_pad_row(card, CARD_GAP, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  s_title = label(card, "Your accounts", &lv_font_montserrat_14);
#if LV_FONT_MONTSERRAT_24
  const lv_font_t *value_font = &lv_font_montserrat_24;
#else
  const lv_font_t *value_font = &lv_font_montserrat_16;
#endif
  s_value = label(card, "", value_font);
  s_detail = label(card, "", &lv_font_montserrat_14);
  if (s_title == NULL || s_value == NULL || s_detail == NULL)
    goto failure;
  lv_obj_set_style_text_color(s_value, current_theme.border_accent, 0);
  lv_obj_set_style_text_color(s_detail, current_theme.text_secondary, 0);
  bool complete = false;
  switch (page) {
    case PAGE_LOCKED:
      lv_label_set_text(s_title, "Encrypted microSD vault");
      lv_label_set_text(s_value, "Locked");
      lv_label_set_text(
          s_detail,
          s_state.error == ESP_OK
              ? "TOTP, HOTP and FIDO2 passkeys. Keep your card and vault password."
              : "Could not open the vault. Check the microSD, password and saved files.");
      complete = action("Unlock vault") && action("Create vault") && action("Date & time settings");
      break;
    case PAGE_CREATE:
      lv_label_set_text(s_title, "Create a new vault");
      lv_label_set_text(s_value, "microSD");
      lv_label_set_text(s_detail,
                        "Choose a strong password. Existing vaults are never overwritten. Firmware "
                        "updates preserve the card.");
      complete = action("Cancel") && action("Choose password");
      break;
    case PAGE_MAIN:
      lv_label_set_text(s_title, "Encrypted microSD vault");
      lv_label_set_text(s_value, "Unlocked");
      lv_label_set_text(s_detail, "One-time codes for 2FA / MFA, and USB passkeys.");
      complete = action("TOTP / HOTP accounts") && action("Add account") &&
                 action("FIDO2 / Passkeys") && action("Date & time settings") &&
                 action("Lock vault");
      break;
    case PAGE_ACCOUNTS:
      s_progress = lv_bar_create(card);
      if (s_progress == NULL)
        goto failure;
      lv_obj_set_size(s_progress, LV_PCT(100), CARD_GAP);
      lv_obj_set_style_bg_color(s_progress, current_theme.bg_secondary, LV_PART_MAIN);
      lv_obj_set_style_bg_color(s_progress, current_theme.border_accent, LV_PART_INDICATOR);
      complete = action("Next account") && action("Generate HOTP code") &&
                 action("Delete account...") && action("Date & time settings");
      break;
    case PAGE_PASSKEYS:
      lv_label_set_text(s_title, "FIDO2 / WebAuthn");
      lv_label_set_text(s_value, "Passkeys");
      lv_label_set_text(
          s_detail, "Connect Highboy to the computer's USB port. Confirm requests on this screen.");
      complete = action("Start USB authenticator") && action("Stop USB authenticator");
      break;
    case PAGE_PRESENCE:
      lv_label_set_text(s_title, s_state.is_reset ? "Reset authenticator?" : "Press physical OK");
      lv_label_set_text(s_value, s_state.is_reset ? "Erase passkeys" : "USB request");
      lv_label_set_text(
          s_detail,
          s_state.is_reset
              ? "This removes all passkeys and the FIDO PIN. TOTP / HOTP accounts remain."
          : s_state.relying_party[0] != '\0' ? s_state.relying_party
                                             : "Select Approve and press the physical OK button.");
      complete = action("Reject") && action("Approve");
      break;
    case PAGE_DELETE:
      lv_label_set_text(s_title, "Delete this account?");
      lv_label_set_text(s_value, "Remove code");
      lv_label_set_text(s_detail, s_state.entry.label);
      complete = action("Cancel") && action("Delete from vault");
      break;
    case PAGE_WAIT:
      lv_label_set_text(s_title, "Encrypted microSD vault");
      lv_label_set_text(s_value, "Please wait");
      lv_label_set_text(s_detail, "Opening or safely releasing the vault...");
      complete = action("Back");
      break;
    default:
      break;
  }
  if (!complete)
    goto failure;
  menu_component_set_hint(&s_menu, "OK Select   BACK");
  menu_component_select(&s_menu, 0);
  lv_obj_update_layout(root);
  lv_obj_scroll_to_y(s_menu.items_cont, 0, LV_ANIM_OFF);
  s_timer = lv_timer_create(refresh, REFRESH_MS, (void *)(uintptr_t)s_generation);
  if (s_timer == NULL)
    goto failure;
  s_is_ready = true;
  ui_screen_load_owned(&s_screen, root);
  return;

failure:
  ESP_LOGE(TAG, "Cannot allocate authenticator screen");
  led_signal_error();
  if (s_is_owner && s_ticket != 0)
    (void)auth_service_close(s_ticket);
  if (root != NULL) {
    lv_obj_clean(root);
    lv_obj_t *message =
        label(root, "Unable to open Authentication.\nBACK to HID", &lv_font_montserrat_14);
    if (message != NULL)
      lv_obj_center(message);
    ui_screen_load_owned(&s_screen, root);
  }
}

static void refresh(lv_timer_t *timer) {
  if (!s_is_ready || (uintptr_t)lv_timer_get_user_data(timer) != s_generation ||
      ui_current_screen() != SCREEN_AUTHENTICATION)
    return;
  if (s_edit != EDIT_NONE && !keyboard_is_open()) {
    s_edit = EDIT_NONE;
    auth_crypto_wipe(s_password, sizeof(s_password));
  }
  if (s_ticket == 0) {
    uint32_t ticket = auth_service_ticket();
    if (ticket == 0)
      return;
    s_ticket = ticket;
    s_is_owner = false;
  }
  esp_err_t result = s_is_owner ? auth_service_snapshot(s_ticket, &s_state)
                                : auth_service_peek(s_ticket, &s_state);
  if (result != ESP_OK) {
    s_ticket = 0;
    s_is_owner = false;
    build(PAGE_LOCKED);
    return;
  }
  if (keyboard_is_open())
    return;
  if (s_edit != EDIT_NONE) {
    s_edit = EDIT_NONE;
    auth_crypto_wipe(s_password, sizeof(s_password));
  }
  if (s_state.phase == AUTH_SERVICE_LOCKED) {
    s_ticket = 0;
    s_is_owner = false;
    if (s_is_leaving) {
      if (s_destination == SCREEN_TIME)
        ui_time_set_return(SCREEN_AUTHENTICATION);
      ui_switch_screen(s_destination);
    } else {
      build(PAGE_LOCKED);
    }
    return;
  }
  if (s_state.phase != AUTH_SERVICE_READY) {
    if (s_page != PAGE_WAIT)
      build(PAGE_WAIT);
    lv_label_set_text(s_value, s_state.phase == AUTH_SERVICE_OPENING ? "Opening..." : "Locking...");
    lv_label_set_text(
        s_detail,
        s_state.error == ESP_OK
            ? "Waiting for confirmed completion."
            : "Cleanup needs to finish. BACK can return to HID; the worker keeps its resources.");
    return;
  }
  if (s_state.is_presence) {
    if (s_page != PAGE_PRESENCE || s_presence_ticket != s_state.presence_ticket) {
      s_presence_ticket = s_state.presence_ticket;
      s_presence_at = esp_timer_get_time();
      s_physical_press = input_physical_press_generation(INPUT_BTN_OK);
      build(PAGE_PRESENCE);
    }
    return;
  }
  if (s_page == PAGE_PRESENCE) {
    build(s_is_owner ? PAGE_PASSKEYS : PAGE_WAIT);
    return;
  }
  if (!s_is_owner) {
    if (s_page != PAGE_WAIT)
      build(PAGE_WAIT);
    lv_label_set_text(s_value, "Companion");
    lv_label_set_text(
        s_detail,
        "Vault controlled by Companion. Keep this screen open to confirm USB passkey requests.");
    return;
  }
  if (s_page == PAGE_WAIT || s_page == PAGE_LOCKED) {
    build(PAGE_MAIN);
    return;
  }
  if (s_page == PAGE_PASSKEYS) {
    lv_obj_set_state(s_menu.items[0], LV_STATE_DISABLED, s_state.is_passkey);
    lv_obj_set_state(s_menu.items[1], LV_STATE_DISABLED, !s_state.is_passkey);
    lv_label_set_text(s_detail,
                      s_state.is_busy ? "Updating USB connection..."
                      : s_state.is_passkey
                          ? (s_state.is_connected ? "USB connected. Waiting for a passkey request."
                                                  : "USB authenticator active. Connect a USB host.")
                      : s_state.error != ESP_OK
                          ? "USB request failed. Stop to release the connection."
                          : "Start explicitly, then connect the computer. PIN setup is managed by "
                            "its FIDO2 client.");
  }
  if (s_page != PAGE_ACCOUNTS)
    return;
  if (s_state.revision != s_seen_revision) {
    s_seen_revision = s_state.revision;
    if (s_state.operation == AUTH_SERVICE_NEXT && s_state.error == ESP_ERR_NOT_FOUND &&
        s_after_id != 0) {
      s_after_id = 0;
      (void)submit(AUTH_SERVICE_NEXT, 0, NULL);
      return;
    }
  }
  lv_obj_set_state(s_menu.items[1],
                   LV_STATE_DISABLED,
                   s_state.entry.id == 0 || s_state.entry.type != AUTH_OTP_HOTP);
  lv_obj_set_state(s_menu.items[2], LV_STATE_DISABLED, s_state.entry.id == 0);
  if (s_state.entry.id == 0) {
    s_selected_id = 0;
    lv_label_set_text(s_title, "One-time accounts");
    lv_label_set_text(s_value,
                      s_state.is_busy ? "Loading..."
                      : s_state.error != ESP_OK && s_state.error != ESP_ERR_NOT_FOUND
                          ? "Failed"
                          : "No accounts");
    lv_label_set_text(s_detail, "Add an otpauth URI from your provider.");
    lv_bar_set_value(s_progress, 0, LV_ANIM_OFF);
    return;
  }
  s_selected_id = s_state.entry.id;
  lv_label_set_text(s_title, s_state.entry.label);
  lv_label_set_text(s_value, s_state.code[0] != '\0' ? s_state.code : "------");
  char detail[AUTH_OTP_LABEL_MAX + 64];
  if (s_state.entry.type == AUTH_OTP_TOTP) {
    snprintf(detail,
             sizeof(detail),
             "%s\n%s",
             s_state.entry.issuer,
             sys_time_state() == SYS_TIME_STATE_SYNCED ? "Refreshes automatically"
                                                       : "Synchronize in Date & time settings");
    lv_bar_set_range(s_progress, 0, s_state.entry.period);
    lv_bar_set_value(s_progress, s_state.remaining_seconds, LV_ANIM_OFF);
    if (!s_state.is_busy && sys_time_state() == SYS_TIME_STATE_SYNCED &&
        esp_timer_get_time() >= s_next_code) {
      s_next_code = esp_timer_get_time() + CODE_REFRESH_US;
      (void)submit(AUTH_SERVICE_CODE, s_selected_id, NULL);
    }
  } else {
    snprintf(detail,
             sizeof(detail),
             "%s\nGenerate explicitly advances and saves the counter.",
             s_state.entry.issuer);
    lv_bar_set_value(s_progress, 0, LV_ANIM_OFF);
  }
  lv_label_set_text(s_detail,
                    s_state.error != ESP_OK && s_state.error != ESP_ERR_INVALID_STATE
                        ? "Account operation failed. The code was not issued."
                        : detail);
}

static void report(esp_err_t result) {
  if (result == ESP_OK)
    return;
  ESP_LOGW(TAG, "Authenticator input rejected: %s", esp_err_to_name(result));
  led_signal_warning();
  notify(NOTIFY_WARNING,
         result == ESP_ERR_INVALID_STATE ? "Authenticator busy" : "Authenticator request failed");
}

static esp_err_t submit(auth_service_op_t operation, uint32_t id, const char *text) {
  esp_err_t result = auth_service_submit(s_ticket, operation, id, text);
  report(result);
  return result;
}

static void edit(auth_ui_edit_t mode) {
  s_edit = mode;
  keyboard_config_t config = {.title = mode == EDIT_ACCOUNT   ? "otpauth URI"
                                       : mode == EDIT_CONFIRM ? "Repeat vault password"
                                       : mode == EDIT_CREATE  ? "New vault password"
                                                              : "Unlock vault",
                              .max_chars = mode == EDIT_ACCOUNT ? AUTH_SERVICE_TEXT_MAX
                                                                : AUTH_VAULT_PASSWORD_MAX,
                              .min_chars = mode == EDIT_ACCOUNT ? 1 : AUTH_VAULT_PASSWORD_MIN,
                              .mode = mode == EDIT_ACCOUNT ? KEYBOARD_TEXT : KEYBOARD_PASSWORD};
  keyboard_open_config(&config, edited, (void *)(uintptr_t)s_generation);
  if (!keyboard_is_open()) {
    s_edit = EDIT_NONE;
    auth_crypto_wipe(s_password, sizeof(s_password));
    report(ESP_ERR_NO_MEM);
  }
}

static void edited(const char *text, void *context) {
  if ((uintptr_t)context != s_generation || !s_is_ready ||
      ui_current_screen() != SCREEN_AUTHENTICATION)
    return;
  auth_ui_edit_t mode = s_edit;
  s_edit = EDIT_NONE;
  if (mode <= EDIT_NONE || mode >= EDIT_COUNT || text == NULL)
    return;
  if (mode == EDIT_ACCOUNT) {
    if (submit(AUTH_SERVICE_ADD, 0, text) == ESP_OK)
      build(PAGE_ACCOUNTS);
    return;
  }
  size_t length = strnlen(text, AUTH_VAULT_PASSWORD_MAX + 1);
  if (length < AUTH_VAULT_PASSWORD_MIN || length > AUTH_VAULT_PASSWORD_MAX) {
    report(ESP_ERR_INVALID_ARG);
    return;
  }
  if (mode == EDIT_CREATE) {
    memcpy(s_password, text, length + 1);
    edit(EDIT_CONFIRM);
    return;
  }
  if (mode == EDIT_CONFIRM && strcmp(s_password, text) != 0) {
    auth_crypto_wipe(s_password, sizeof(s_password));
    notify(NOTIFY_WARNING, "Passwords do not match");
    return;
  }
  esp_err_t result = auth_service_open(AUTH_SERVICE_NATIVE, text, mode == EDIT_CONFIRM, &s_ticket);
  auth_crypto_wipe(s_password, sizeof(s_password));
  report(result);
  if (result == ESP_OK) {
    s_is_owner = true;
    build(PAGE_WAIT);
  }
}

static void leave(screen_id_t destination) {
  if (s_is_owner && s_ticket != 0) {
    s_is_leaving = true;
    s_destination = destination;
    report(auth_service_close(s_ticket));
    build(PAGE_WAIT);
    return;
  }
  if (destination == SCREEN_TIME)
    ui_time_set_return(SCREEN_AUTHENTICATION);
  ui_switch_screen(destination);
}

static void activate(int selection) {
  if (s_page == PAGE_LOCKED) {
    if (selection == 0)
      edit(EDIT_UNLOCK);
    else if (selection == 1)
      build(PAGE_CREATE);
    else
      leave(SCREEN_TIME);
  } else if (s_page == PAGE_CREATE) {
    if (selection == 0)
      build(PAGE_LOCKED);
    else
      edit(EDIT_CREATE);
  } else if (s_page == PAGE_PRESENCE) {
    bool is_physical = input_physical_press_generation(INPUT_BTN_OK) != s_physical_press;
    if (selection == 0 ||
        (is_physical && esp_timer_get_time() - s_presence_at >= PRESENCE_GUARD_US))
      report(auth_service_confirm(s_ticket, s_presence_ticket, selection == 1));
  } else if (s_page == PAGE_WAIT) {
    leave(SCREEN_HID_MENU);
  } else if (s_is_owner && !s_state.is_busy) {
    if (s_page == PAGE_MAIN) {
      if (selection == 0) {
        s_after_id = 0;
        (void)submit(AUTH_SERVICE_NEXT, 0, NULL);
        build(PAGE_ACCOUNTS);
      } else if (selection == 1)
        edit(EDIT_ACCOUNT);
      else if (selection == 2)
        build(PAGE_PASSKEYS);
      else
        leave(selection == 3 ? SCREEN_TIME : SCREEN_HID_MENU);
    } else if (s_page == PAGE_ACCOUNTS) {
      if (selection == 0) {
        s_after_id = s_state.entry.id;
        (void)submit(AUTH_SERVICE_NEXT, s_after_id, NULL);
      } else if (selection == 1 && s_state.entry.type == AUTH_OTP_HOTP && s_selected_id != 0)
        (void)submit(AUTH_SERVICE_HOTP, s_selected_id, NULL);
      else if (selection == 2 && s_selected_id != 0)
        build(PAGE_DELETE);
      else if (selection == 3)
        leave(SCREEN_TIME);
    } else if (s_page == PAGE_DELETE) {
      if (selection == 1)
        (void)submit(AUTH_SERVICE_DELETE, s_selected_id, NULL);
      build(PAGE_ACCOUNTS);
    } else if (s_page == PAGE_PASSKEYS) {
      if ((selection == 0 && !s_state.is_passkey) || (selection == 1 && s_state.is_passkey))
        (void)submit(
            selection == 0 ? AUTH_SERVICE_PASSKEY_START : AUTH_SERVICE_PASSKEY_STOP, 0, NULL);
    }
  }
}

static void input(const input_event_t *event, void *context) {
  (void)context;
  if (event == NULL || ui_current_screen() != SCREEN_AUTHENTICATION || keyboard_is_open())
    return;
  bool press = event->action == INPUT_ACTION_PRESS;
  if (press && event->button == INPUT_BTN_BACK) {
    if (s_is_ready && s_page == PAGE_PRESENCE)
      report(auth_service_confirm(s_ticket, s_presence_ticket, false));
    else if (s_page == PAGE_WAIT) {
      if (s_is_leaving)
        ui_switch_screen(SCREEN_HID_MENU);
      else
        leave(SCREEN_HID_MENU);
    } else if (s_page == PAGE_CREATE)
      build(PAGE_LOCKED);
    else if (s_page == PAGE_DELETE)
      build(PAGE_ACCOUNTS);
    else if (!s_is_ready || s_page == PAGE_LOCKED || s_page == PAGE_MAIN || !s_is_owner)
      leave(SCREEN_HID_MENU);
    else if (s_page == PAGE_PASSKEYS && s_state.is_passkey)
      (void)submit(AUTH_SERVICE_PASSKEY_STOP, 0, NULL);
    else
      build(PAGE_MAIN);
    return;
  }
  if (!s_is_ready || s_screen != lv_screen_active())
    return;
  if (press && event->button == INPUT_BTN_OK)
    activate(menu_component_get_selected(&s_menu));
  else if (press || event->action == INPUT_ACTION_REPEAT) {
    if (event->button == INPUT_BTN_DOWN)
      menu_component_next(&s_menu);
    else if (event->button == INPUT_BTN_UP)
      menu_component_prev(&s_menu);
  }
}

static void clicked(lv_event_t *event) {
  if (!s_is_ready || (uintptr_t)lv_event_get_user_data(event) != s_generation ||
      s_screen != lv_screen_active() || ui_current_screen() != SCREEN_AUTHENTICATION ||
      keyboard_is_open())
    return;
  for (int index = 0; index < s_menu.item_count; ++index) {
    if (lv_event_get_target(event) == s_menu.items[index]) {
      menu_component_select(&s_menu, index);
      activate(index);
      return;
    }
  }
}
