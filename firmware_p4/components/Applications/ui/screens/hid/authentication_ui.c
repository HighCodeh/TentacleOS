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
#include "ui_semantic.h"
#include "ui_metrics.h"

#define AUTH_ICON           "/assets/icons/usb.bin"
#define REFRESH_MS          200U
#define CODE_REFRESH_US     INT64_C(1000000)
#define CARD_PADDING        10
#define CARD_GAP            6
#define ACCOUNT_BUTTON_SIZE 24
#define ACCOUNT_WIDE_GAP    3
#define USB_ICON_SIZE       48
#define USB_STATUS_UNKNOWN  UINT8_MAX
#define PRESENCE_GUARD_US   INT64_C(400000)

typedef enum {
  PAGE_LOCKED,
  PAGE_MAIN,
  PAGE_ACCOUNTS,
  PAGE_PASSKEYS,
  PAGE_PRESENCE,
  PAGE_DELETE,
  PAGE_CREATE,
  PAGE_VAULT,
  PAGE_ERASE,
  PAGE_WAIT,
  PAGE_COUNT
} auth_ui_page_t;
typedef enum {
  EDIT_NONE,
  EDIT_UNLOCK,
  EDIT_CREATE,
  EDIT_CONFIRM,
  EDIT_ACCOUNT,
  EDIT_PASSWORD,
  EDIT_PASSWORD_CONFIRM,
  EDIT_BACKUP,
  EDIT_COUNT
} auth_ui_edit_t;

static const char *TAG = "AUTHENTICATION_UI";
static lv_obj_t *s_screen;
static lv_timer_t *s_timer;
static EXT_RAM_BSS_ATTR menu_component_t s_menu;
static EXT_RAM_BSS_ATTR auth_service_snapshot_t s_state;
static EXT_RAM_BSS_ATTR char s_password[AUTH_VAULT_PASSWORD_MAX + 1];
static char s_backup_name[AUTH_VAULT_BACKUP_NAME_MAX + 1];
static lv_obj_t *s_title;
static lv_obj_t *s_value;
static lv_obj_t *s_detail;
static lv_obj_t *s_progress;
static lv_obj_t *s_previous_account;
static lv_obj_t *s_next_account;
static lv_obj_t *s_usb_toggle;
static lv_obj_t *s_usb_connection;
static lv_obj_t *s_usb_icon;
static uint8_t s_usb_status;
static bool s_usb_stop_requested;
static auth_service_op_t s_pending_navigation;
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
static void move_account(auth_service_op_t operation);
static void update_passkey(void);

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
  if (s_ticket != 0 && auth_service_peek(s_ticket, &s_state) == ESP_OK)
    s_is_owner = s_state.owner == AUTH_SERVICE_NATIVE;
  build(s_ticket == 0 ? PAGE_LOCKED : PAGE_WAIT);
}

void authentication_ui_close(void) {
  s_is_ready = false;
  s_pending_navigation = 0;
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
  s_pending_navigation = 0;
  s_previous_account = NULL;
  s_next_account = NULL;
  s_usb_toggle = NULL;
  s_usb_connection = NULL;
  s_usb_status = USB_STATUS_UNKNOWN;
  s_usb_stop_requested = false;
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
      if (s_state.operation == AUTH_SERVICE_ERASE && s_state.error == ESP_OK)
        lv_label_set_text(s_detail, "Vault deleted. Exported backups remain unchanged.");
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
                 action("Manage vault") && action("Lock vault");
      break;
    case PAGE_VAULT:
      lv_label_set_text(s_title, "Vault maintenance");
      lv_label_set_text(s_value, "Your backup");
      lv_label_set_text(
          s_detail,
          "Export an encrypted copy to microSD, then copy it to your computer. Keep its password.");
      complete =
          action("Change password") && action("Export backup") && action("Delete entire vault...");
      break;
    case PAGE_ERASE:
      lv_label_set_text(s_title, "Delete entire vault?");
      lv_label_set_text(s_value, "Erase all");
      lv_label_set_text(s_detail,
                        "Removes all OTP accounts, passkeys and the FIDO PIN from this card. "
                        "Export a backup first.");
      complete = action("Cancel") && action("Erase entire vault");
      break;
    case PAGE_ACCOUNTS: {
      if (ui_screen_w() > ui_screen_h()) {
        lv_obj_set_style_pad_all(card, CARD_GAP, 0);
        lv_obj_set_style_pad_row(card, ACCOUNT_WIDE_GAP, 0);
        lv_obj_set_style_text_font(s_detail, &lv_font_montserrat_12, 0);
      }
      lv_obj_t *navigation = lv_obj_create(card);
      if (navigation == NULL)
        goto failure;
      lv_obj_remove_style_all(navigation);
      lv_obj_remove_flag(navigation, LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_set_size(navigation, LV_PCT(100), ACCOUNT_BUTTON_SIZE);
      lv_obj_move_to_index(navigation, 0);
      lv_obj_set_flex_flow(navigation, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(
          navigation, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_obj_set_style_pad_column(navigation, CARD_GAP, 0);
      const char *names[] = {LV_SYMBOL_LEFT, LV_SYMBOL_RIGHT};
      lv_obj_t **buttons[] = {&s_previous_account, &s_next_account};
      for (size_t index = 0; index < sizeof(buttons) / sizeof(buttons[0]); ++index) {
        *buttons[index] = lv_button_create(navigation);
        if (*buttons[index] == NULL)
          goto failure;
        lv_obj_remove_style_all(*buttons[index]);
        lv_obj_set_size(*buttons[index], ACCOUNT_BUTTON_SIZE, ACCOUNT_BUTTON_SIZE);
        control_skin_surface_init(*buttons[index], ACCOUNT_BUTTON_SIZE);
        lv_obj_t *arrow = label(*buttons[index], names[index], &lv_font_montserrat_14);
        if (arrow == NULL || lv_obj_add_event_cb(*buttons[index],
                                                 clicked,
                                                 LV_EVENT_SHORT_CLICKED,
                                                 (void *)(uintptr_t)s_generation) == NULL)
          goto failure;
        lv_obj_set_style_text_align(arrow, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(arrow);
      }
      lv_obj_set_parent(s_title, navigation);
      lv_obj_move_to_index(s_title, 1);
      lv_obj_set_width(s_title, 0);
      lv_obj_set_height(s_title, lv_font_get_line_height(&lv_font_montserrat_14));
      lv_obj_set_flex_grow(s_title, 1);
      lv_label_set_long_mode(s_title, LV_LABEL_LONG_SCROLL_CIRCULAR);
      lv_obj_set_style_text_align(s_title, LV_TEXT_ALIGN_CENTER, 0);
    }
      s_progress = lv_bar_create(card);
      if (s_progress == NULL)
        goto failure;
      lv_obj_set_size(s_progress, LV_PCT(100), CARD_GAP);
      lv_obj_set_style_bg_color(s_progress, current_theme.bg_secondary, LV_PART_MAIN);
      lv_obj_set_style_bg_color(s_progress, current_theme.border_accent, LV_PART_INDICATOR);
      complete = action("Generate HOTP code") && action("Delete account...") &&
                 action("Date & time settings");
      break;
    case PAGE_PASSKEYS:
      lv_obj_update_layout(s_menu.items_cont);
      lv_obj_set_height(card, lv_obj_get_content_height(s_menu.items_cont));
      lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_label_set_text(s_title, "FIDO2 / WebAuthn");
      lv_obj_set_style_text_align(s_title, LV_TEXT_ALIGN_CENTER, 0);
      {
        lv_obj_t *hero = lv_obj_create(card);
        if (hero == NULL)
          goto failure;
        lv_obj_remove_style_all(hero);
        lv_obj_remove_flag(hero, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(hero, LV_PCT(100), USB_ICON_SIZE);
        lv_obj_set_flex_flow(hero, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(hero, CARD_PADDING, 0);
        lv_obj_move_to_index(hero, 1);
        s_usb_toggle = lv_button_create(hero);
        if (s_usb_toggle == NULL)
          goto failure;
        lv_obj_remove_style_all(s_usb_toggle);
        lv_obj_set_size(s_usb_toggle, USB_ICON_SIZE, USB_ICON_SIZE);
        control_skin_surface_init(s_usb_toggle, USB_ICON_SIZE);
        lv_obj_set_style_radius(s_usb_toggle, LV_RADIUS_CIRCLE, 0);
        s_usb_icon = label(s_usb_toggle, LV_SYMBOL_USB, value_font);
        if (s_usb_icon == NULL || lv_obj_add_event_cb(s_usb_toggle,
                                                      clicked,
                                                      LV_EVENT_SHORT_CLICKED,
                                                      (void *)(uintptr_t)s_generation) == NULL)
          goto failure;
        lv_obj_set_style_text_align(s_usb_icon, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(s_usb_icon);
        lv_obj_t *status = lv_obj_create(hero);
        if (status == NULL)
          goto failure;
        lv_obj_remove_style_all(status);
        lv_obj_remove_flag(status, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(status, 0, LV_PCT(100));
        lv_obj_set_flex_grow(status, 1);
        lv_obj_set_flex_flow(status, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(
            status, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_parent(s_value, status);
        s_usb_connection = label(status, "USB disconnected", &lv_font_montserrat_12);
        if (s_usb_connection == NULL)
          goto failure;
        lv_obj_set_style_text_color(s_usb_connection, current_theme.text_secondary, 0);
      }
      lv_obj_set_style_text_font(s_detail, &lv_font_montserrat_12, 0);
      lv_obj_set_style_text_align(s_detail, LV_TEXT_ALIGN_CENTER, 0);
      complete = true;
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
  menu_component_set_hint(
      &s_menu, page == PAGE_ACCOUNTS ? "L/R Codes   OK Select   BACK" : "OK Select   BACK");
  if (page == PAGE_PASSKEYS)
    update_passkey();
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
    lv_label_set_text(s_value, s_state.owner == AUTH_SERVICE_CONSOLE ? "Terminal" : "Companion");
    lv_label_set_text(s_detail,
                      "Vault controlled externally. Confirm USB passkey requests on this device.");
    return;
  }
  if (s_page == PAGE_WAIT || s_page == PAGE_LOCKED) {
    build(PAGE_MAIN);
    return;
  }
  if (s_page == PAGE_PASSKEYS) {
    if (s_usb_stop_requested && !s_state.is_busy) {
      s_usb_stop_requested = false;
      if (s_state.is_passkey || s_state.error != ESP_OK)
        activate(0);
    }
    update_passkey();
  }
  if (s_page == PAGE_VAULT && s_state.operation >= AUTH_SERVICE_PASSWORD) {
    lv_label_set_text(s_value,
                      s_state.is_busy           ? "Working..."
                      : s_state.error != ESP_OK ? "Not confirmed"
                                                : "Completed");
    if (s_state.is_busy)
      lv_label_set_text(s_detail, "Writing and verifying the vault. Keep the microSD inserted.");
    else if (s_state.error != ESP_OK)
      lv_label_set_text(s_detail,
                        "Operation failed. Lock and reopen before retrying. After a password "
                        "change, try the new password first.");
    else if (s_state.operation == AUTH_SERVICE_BACKUP) {
      char message[sizeof(AUTH_VAULT_BACKUP_DIRECTORY) + AUTH_VAULT_BACKUP_NAME_MAX + 48];
      snprintf(message,
               sizeof(message),
               "Copy to your computer:\n%s/%s.bin",
               AUTH_VAULT_BACKUP_DIRECTORY,
               s_backup_name);
      lv_label_set_text(s_detail, message);
    } else if (s_state.operation == AUTH_SERVICE_ERASE)
      lv_label_set_text(s_detail, "Vault deleted. Waiting for cleanup to release the card.");
    else
      lv_label_set_text(s_detail,
                        "Password changed. Older backups still use their original password.");
  }
  if (s_page != PAGE_ACCOUNTS)
    return;
  if (s_state.revision != s_seen_revision) {
    s_seen_revision = s_state.revision;
    if ((s_state.operation == AUTH_SERVICE_NEXT || s_state.operation == AUTH_SERVICE_PREVIOUS) &&
        s_state.error == ESP_ERR_NOT_FOUND && s_after_id != 0) {
      s_after_id = 0;
      (void)submit(s_state.operation, 0, NULL);
      return;
    }
  }
  if (s_pending_navigation != 0 && !s_state.is_busy && !s_state.is_passkey) {
    auth_service_op_t operation = s_pending_navigation;
    s_pending_navigation = 0;
    s_after_id = s_state.entry.id;
    s_next_code = 0;
    (void)submit(operation, s_after_id, NULL);
    return;
  }
  lv_obj_set_state(s_menu.items[0],
                   LV_STATE_DISABLED,
                   s_state.is_busy || s_state.entry.id == 0 || s_state.entry.type != AUTH_OTP_HOTP);
  lv_obj_set_state(s_menu.items[1], LV_STATE_DISABLED, s_state.is_busy || s_state.entry.id == 0);
  if (s_state.entry.id == 0) {
    bool is_invalid_uri = !s_state.is_busy && s_state.operation == AUTH_SERVICE_ADD &&
                          s_state.error == ESP_ERR_INVALID_ARG;
    s_selected_id = 0;
    lv_label_set_text(s_title, is_invalid_uri ? "Account import" : "One-time accounts");
    lv_label_set_text(s_value,
                      s_state.is_busy  ? "Loading..."
                      : is_invalid_uri ? "Invalid URI"
                      : s_state.error != ESP_OK && s_state.error != ESP_ERR_NOT_FOUND
                          ? "Failed"
                          : "No accounts");
    lv_label_set_text(s_detail,
                      is_invalid_uri ? "Check Base32 secret\nand OTP parameters."
                                     : "Add an otpauth URI from your provider.");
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

static void move_account(auth_service_op_t operation) {
  if (s_page != PAGE_ACCOUNTS || !s_is_owner || s_is_leaving)
    return;
  s_pending_navigation = operation;
  refresh(s_timer);
}

static void update_passkey(void) {
  bool is_failed = s_state.error != ESP_OK && (s_state.operation == AUTH_SERVICE_PASSKEY_START ||
                                               s_state.operation == AUTH_SERVICE_PASSKEY_STOP);
  uint8_t status = (s_state.is_passkey ? 1 : 0) | (s_state.is_busy ? 2 : 0) |
                   (s_state.is_connected ? 4 : 0) | (is_failed ? 8 : 0);
  if (s_usb_status == status)
    return;
  s_usb_status = status;
  lv_color_t color = ui_semantic_on_surface(s_state.is_busy                    ? UI_COL_WARNING
                                            : !is_failed && s_state.is_passkey ? UI_COL_SUCCESS
                                                                               : UI_COL_DANGER,
                                            current_theme.bg_item_top);
  lv_obj_set_style_text_color(s_value, color, 0);
  lv_obj_set_style_text_color(s_usb_icon, color, 0);
  lv_obj_set_style_border_color(s_usb_toggle, color, 0);
  lv_obj_set_state(s_usb_toggle, LV_STATE_DISABLED, s_state.is_busy);
  lv_label_set_text(
      s_value,
      s_state.is_busy ? (s_state.operation == AUTH_SERVICE_PASSKEY_START ? "Starting" : "Stopping")
      : is_failed     ? "USB error"
      : s_state.is_passkey ? "Active"
                           : "Stopped");
  lv_label_set_text(s_usb_connection,
                    is_failed ? "Stop to recover"
                    : s_state.is_passkey
                        ? (s_state.is_connected ? "USB connected" : "Waiting for USB")
                        : "USB inactive");
  lv_label_set_text(s_detail,
                    s_state.is_busy ? "Waiting for USB to finish."
                    : is_failed     ? "USB action failed. Try Stop to release the connection."
                    : s_state.is_passkey
                        ? (s_state.is_connected ? "Ready for sign-in. Confirm requests on Highboy."
                                                : "Connect Highboy to your computer's USB port.")
                        : "Press OK to use Highboy as a USB security key.");
  menu_component_set_hint(&s_menu,
                          s_state.is_busy                   ? "OK Wait   BACK"
                          : s_state.is_passkey || is_failed ? "OK Stop   BACK"
                                                            : "OK Start   BACK");
}

static void edit(auth_ui_edit_t mode) {
  s_edit = mode;
  keyboard_config_t config = {
      .title = mode == EDIT_ACCOUNT  ? "otpauth URI"
               : mode == EDIT_BACKUP ? "Backup name (letters, digits, - _)"
               : mode == EDIT_CONFIRM || mode == EDIT_PASSWORD_CONFIRM ? "Repeat vault password"
               : mode == EDIT_CREATE || mode == EDIT_PASSWORD          ? "New vault password"
                                                                       : "Unlock vault",
      .max_chars = mode == EDIT_ACCOUNT  ? AUTH_SERVICE_TEXT_MAX
                   : mode == EDIT_BACKUP ? AUTH_VAULT_BACKUP_NAME_MAX
                                         : AUTH_VAULT_PASSWORD_MAX,
      .min_chars = mode == EDIT_ACCOUNT || mode == EDIT_BACKUP ? 1 : AUTH_VAULT_PASSWORD_MIN,
      .mode = mode == EDIT_ACCOUNT || mode == EDIT_BACKUP ? KEYBOARD_TEXT : KEYBOARD_PASSWORD};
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
  if (mode <= EDIT_NONE || mode >= EDIT_COUNT || text == NULL) {
    auth_crypto_wipe(s_password, sizeof(s_password));
    return;
  }
  if (mode == EDIT_ACCOUNT) {
    if (submit(AUTH_SERVICE_ADD, 0, text) == ESP_OK)
      build(PAGE_ACCOUNTS);
    return;
  }
  if (mode == EDIT_BACKUP) {
    size_t size = strnlen(text, sizeof(s_backup_name));
    if (size == 0 || size >= sizeof(s_backup_name)) {
      report(ESP_ERR_INVALID_ARG);
      return;
    }
    if (submit(AUTH_SERVICE_BACKUP, 0, text) == ESP_OK) {
      memcpy(s_backup_name, text, size + 1);
      build(PAGE_VAULT);
    }
    return;
  }
  size_t length = strnlen(text, AUTH_VAULT_PASSWORD_MAX + 1);
  if (length < AUTH_VAULT_PASSWORD_MIN || length > AUTH_VAULT_PASSWORD_MAX) {
    auth_crypto_wipe(s_password, sizeof(s_password));
    report(ESP_ERR_INVALID_ARG);
    return;
  }
  if (mode == EDIT_CREATE || mode == EDIT_PASSWORD) {
    memcpy(s_password, text, length + 1);
    edit(mode == EDIT_CREATE ? EDIT_CONFIRM : EDIT_PASSWORD_CONFIRM);
    return;
  }
  if ((mode == EDIT_CONFIRM || mode == EDIT_PASSWORD_CONFIRM) && strcmp(s_password, text) != 0) {
    auth_crypto_wipe(s_password, sizeof(s_password));
    notify(NOTIFY_WARNING, "Passwords do not match");
    return;
  }
  if (mode == EDIT_PASSWORD_CONFIRM) {
    esp_err_t result = submit(AUTH_SERVICE_PASSWORD, 0, text);
    auth_crypto_wipe(s_password, sizeof(s_password));
    if (result == ESP_OK)
      build(PAGE_VAULT);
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
      else if (selection == 4)
        build(PAGE_VAULT);
      else
        leave(selection == 3 ? SCREEN_TIME : SCREEN_HID_MENU);
    } else if (s_page == PAGE_VAULT) {
      if (selection == 0)
        edit(EDIT_PASSWORD);
      else if (selection == 1)
        edit(EDIT_BACKUP);
      else
        build(PAGE_ERASE);
    } else if (s_page == PAGE_ERASE) {
      if (selection == 1)
        (void)submit(AUTH_SERVICE_ERASE, 0, NULL);
      build(PAGE_VAULT);
    } else if (s_page == PAGE_ACCOUNTS) {
      if (selection == 0 && s_state.entry.type == AUTH_OTP_HOTP && s_selected_id != 0)
        (void)submit(AUTH_SERVICE_HOTP, s_selected_id, NULL);
      else if (selection == 1 && s_selected_id != 0)
        build(PAGE_DELETE);
      else if (selection == 2)
        leave(SCREEN_TIME);
    } else if (s_page == PAGE_DELETE) {
      if (selection == 1)
        (void)submit(AUTH_SERVICE_DELETE, s_selected_id, NULL);
      build(PAGE_ACCOUNTS);
    } else if (s_page == PAGE_PASSKEYS) {
      bool is_failed =
          s_state.error != ESP_OK && (s_state.operation == AUTH_SERVICE_PASSKEY_START ||
                                      s_state.operation == AUTH_SERVICE_PASSKEY_STOP);
      auth_service_op_t operation =
          s_state.is_passkey || is_failed ? AUTH_SERVICE_PASSKEY_STOP : AUTH_SERVICE_PASSKEY_START;
      if (submit(operation, 0, NULL) == ESP_OK) {
        s_state.is_busy = true;
        s_state.operation = operation;
        update_passkey();
      }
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
    else if (s_page == PAGE_ERASE)
      build(PAGE_VAULT);
    else if (!s_is_ready || s_page == PAGE_LOCKED || s_page == PAGE_MAIN || !s_is_owner)
      leave(SCREEN_HID_MENU);
    else if (s_page == PAGE_PASSKEYS && s_state.is_busy)
      s_usb_stop_requested = true;
    else if (s_page == PAGE_PASSKEYS && s_state.is_passkey)
      activate(0);
    else
      build(PAGE_MAIN);
    return;
  }
  if (!s_is_ready || s_screen != lv_screen_active())
    return;
  if (press && event->button == INPUT_BTN_OK)
    activate(menu_component_get_selected(&s_menu));
  else if (press && (event->button == INPUT_BTN_LEFT || event->button == INPUT_BTN_RIGHT))
    move_account(event->button == INPUT_BTN_LEFT ? AUTH_SERVICE_PREVIOUS : AUTH_SERVICE_NEXT);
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
  if (lv_event_get_target(event) == s_usb_toggle) {
    activate(0);
    return;
  }
  if (lv_event_get_target(event) == s_previous_account ||
      lv_event_get_target(event) == s_next_account) {
    move_account(lv_event_get_target(event) == s_previous_account ? AUTH_SERVICE_PREVIOUS
                                                                  : AUTH_SERVICE_NEXT);
    return;
  }
  for (int index = 0; index < s_menu.item_count; ++index) {
    if (lv_event_get_target(event) == s_menu.items[index]) {
      menu_component_select(&s_menu, index);
      activate(index);
      return;
    }
  }
}
