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

#include "nfc_bankcard_ui.h"
#include "nfc_emv_service.h"

#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"

#include "emv.h"
#include "nfc_emv.h"
#include "nfc_archive.h"
#include "keyboard_ui.h"
#include "iso_dep.h"
#include "nfc_ui_common.h"
#include "poller.h"
#include "ui_chrome.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"

#define EMV_UI_REFRESH_MS 50

static screen_id_t s_return = SCREEN_NFC_MENU;

static const char *TAG = "NFC_EMV_UI";

static lv_obj_t *s_screen;
static lv_obj_t *s_status;
static lv_obj_t *s_uid;
static lv_obj_t *s_link;
static lv_obj_t *s_app;
static lv_obj_t *s_aid;
static lv_obj_t *s_sw;
static lv_obj_t *s_footer;
static lv_timer_t *s_timer;

static const uint8_t OWNER;
static bool s_waiting;
static nfc_emv_service_result_t s_result;
static size_t s_selected_app;
static size_t s_page;
EXT_RAM_BSS_ATTR static nfc_emv_card_t s_card;
static char s_load_path[NFC_ARCHIVE_PATH_SIZE];
static void start_scan(void);

static const char *scheme_for_aid(const emv_app_t *app) {
  static const struct {
    uint8_t rid[5];
    const char *name;
  } schemes[] = {
      {{0xA0, 0x00, 0x00, 0x00, 0x03}, "Visa"},
      {{0xA0, 0x00, 0x00, 0x00, 0x04}, "Mastercard"},
      {{0xA0, 0x00, 0x00, 0x00, 0x25}, "American Express"},
      {{0xA0, 0x00, 0x00, 0x00, 0x65}, "JCB"},
      {{0xA0, 0x00, 0x00, 0x01, 0x52}, "Discover"},
      {{0xA0, 0x00, 0x00, 0x03, 0x33}, "UnionPay"},
      {{0xA0, 0x00, 0x05, 0x06, 0x00}, "Elo"},
  };
  if (app == NULL || app->aid_len < 5)
    return "EMV application";
  for (size_t i = 0; i < sizeof(schemes) / sizeof(schemes[0]); i++) {
    if (memcmp(app->aid, schemes[i].rid, 5) == 0)
      return schemes[i].name;
  }
  return "EMV application";
}

static void bytes_to_hex(const uint8_t *data, size_t len, char *out, size_t out_size) {
  size_t pos = 0;
  if (out_size == 0)
    return;
  for (size_t i = 0; i < len && pos + 2 < out_size; i++)
    pos += (size_t)snprintf(out + pos, out_size - pos, "%02X", data[i]);
  out[pos] = '\0';
}

static void
field_text(const emv_profile_t *profile, emv_field_t field, char *out, size_t capacity) {
  if (!profile->length[field]) {
    strlcpy(out, "unavailable", capacity);
    return;
  }
  bytes_to_hex(profile->value[field], profile->length[field], out, capacity);
  if (field == EMV_FIELD_PAN) {
    size_t length = strlen(out);
    if (length && out[length - 1] == 'F')
      out[length - 1] = 0;
  }
}

static void show_selected_app(void) {
  if (!s_result.app_count || s_selected_app >= s_result.app_count)
    return;
  if (nfc_emv_service_card(&OWNER, s_selected_app, &s_card) != ESP_OK)
    return;
  const emv_profile_t *profile = &s_card.profile;
  const emv_app_t *app = &profile->app;
  s_page %= 3U + profile->log_count;
  char first[64], second[64], third[64];
  lv_label_set_text_fmt(s_status,
                        "APP %u/%u  %s",
                        (unsigned)s_selected_app + 1,
                        (unsigned)s_result.app_count,
                        profile->is_complete ? "read" : "partial / failed");
  lv_obj_set_style_text_color(
      s_status, profile->is_complete ? current_theme.border_accent : current_theme.text_main, 0);
  lv_label_set_text_fmt(s_uid,
                        "%s  [%u/%u]",
                        app->label[0] ? app->label : scheme_for_aid(app),
                        (unsigned)s_page + 1,
                        3U + profile->log_count);
  if (s_page == 0) {
    field_text(profile, EMV_FIELD_PAN, first, sizeof(first));
    field_text(profile, EMV_FIELD_EXPIRY, second, sizeof(second));
    lv_label_set_text_fmt(s_link, "PAN %s", first);
    lv_label_set_text_fmt(s_app,
                          "Holder: %s",
                          profile->length[EMV_FIELD_HOLDER]
                              ? (char *)profile->value[EMV_FIELD_HOLDER]
                              : "unavailable");
    lv_label_set_text_fmt(s_aid,
                          "Name: %s",
                          profile->length[EMV_FIELD_NAME] ? (char *)profile->value[EMV_FIELD_NAME]
                                                          : "unavailable");
    lv_label_set_text_fmt(s_sw, "Expiry YYMMDD: %s", second);
  } else if (s_page == 1) {
    bytes_to_hex(app->aid, app->aid_len, first, sizeof(first));
    lv_label_set_text_fmt(s_link, "AID %s", first);
    field_text(profile, EMV_FIELD_AIP, first, sizeof(first));
    lv_label_set_text_fmt(s_app, "AIP %s", first);
    field_text(profile, EMV_FIELD_COUNTRY, first, sizeof(first));
    field_text(profile, EMV_FIELD_CURRENCY, second, sizeof(second));
    lv_label_set_text_fmt(s_aid, "Country %s / Currency %s", first, second);
    field_text(profile, EMV_FIELD_EFFECTIVE, first, sizeof(first));
    lv_label_set_text_fmt(s_sw, "Effective YYMMDD: %s", first);
  } else if (s_page == 2) {
    field_text(profile, EMV_FIELD_ATC, first, sizeof(first));
    field_text(profile, EMV_FIELD_LAST_ATC, second, sizeof(second));
    lv_label_set_text_fmt(s_link, "ATC %s / Last online %s", first, second);
    if (profile->length[EMV_FIELD_PIN_TRIES])
      lv_label_set_text_fmt(
          s_app, "PIN tries remaining: %u", profile->value[EMV_FIELD_PIN_TRIES][0]);
    else
      lv_label_set_text(s_app, "PIN tries: unavailable");
    lv_label_set_text_fmt(s_aid,
                          "Records %u Logs %u SW %04X Err %X",
                          profile->records_read,
                          profile->log_count,
                          profile->status,
                          (unsigned)s_result.app_error[s_selected_app]);
    lv_label_set_text(s_sw, s_result.saved[s_selected_app]);
  } else {
    const emv_log_t *log = &profile->logs[s_page - 3];
    bytes_to_hex(log->value[0], log->length[0], first, sizeof(first));
    bytes_to_hex(log->value[1], log->length[1], second, sizeof(second));
    lv_label_set_text_fmt(s_link,
                          "ATC %s / Amount (BCD) %s",
                          *first ? first : "unavailable",
                          *second ? second : "unavailable");
    bytes_to_hex(log->value[2], log->length[2], first, sizeof(first));
    bytes_to_hex(log->value[3], log->length[3], second, sizeof(second));
    lv_label_set_text_fmt(s_app, "Country %s / Currency %s", first, second);
    bytes_to_hex(log->value[4], log->length[4], third, sizeof(third));
    lv_label_set_text_fmt(s_aid, "Date YYMMDD %s", *third ? third : "unavailable");
    bytes_to_hex(log->value[5], log->length[5], third, sizeof(third));
    lv_label_set_text_fmt(s_sw, "Time HHMMSS %s", *third ? third : "unavailable");
  }
}

static void show_result(void) {
  lv_obj_set_style_text_color(s_status, current_theme.border_accent, 0);
  s_selected_app = 0;
  s_page = 0;
  show_selected_app();
  ui_chrome_footer_set_text(s_footer, "UP/DN page  LEFT app  RIGHT file  OK scan");
  nfc_ui_play_sound(NFC_SND_FOUND);
}

static void show_error(void) {
  const char *message = "EMV read failed";
  switch (s_result.failed_stage) {
    case NFC_EMV_STAGE_SEARCH:
      message = "No contactless card found";
      break;
    case NFC_EMV_STAGE_ACTIVATE:
      message = "Card is not ISO-DEP / EMV";
      break;
    case NFC_EMV_STAGE_PPSE:
      message = s_result.ppse_sw != 0 ? "PPSE not supported" : "PPSE response failed";
      break;
    case NFC_EMV_STAGE_INIT:
      message = "NFC hardware unavailable";
      break;
    default:
      break;
  }
  lv_label_set_text(s_status, message);
  lv_obj_set_style_text_color(s_status, current_theme.text_main, 0);
  lv_label_set_text(s_uid, "This inspector does not run a payment");
  lv_label_set_text(s_link, "Application data could not be read");
  lv_label_set_text(s_app, "");
  lv_label_set_text(s_aid, "");
  lv_label_set_text_fmt(s_sw, "Status %04X", s_result.ppse_sw);
  ui_chrome_footer_set_text(s_footer, "OK Retry   BACK Exit");
}

static void start_scan(void) {
  if (s_timer == NULL)
    return;
  if (nfc_emv_service_is_active(&OWNER)) {
    s_waiting = true;
    lv_label_set_text(s_status, "Previous inspection is stopping...");
    ui_chrome_footer_set_text(s_footer, "BACK Exit");
    return;
  }
  s_waiting = true;
  memset(&s_result, 0, sizeof(s_result));

  s_selected_app = 0;
  s_page = 0;
  lv_obj_set_style_text_color(s_status, current_theme.text_main, 0);
  lv_label_set_text(s_status, "Starting NFC field...");
  lv_label_set_text(s_uid, "Place an EMV contactless card on High Boy");
  lv_label_set_text(s_link, "Read-only protocol inspection");
  lv_label_set_text(s_app, "");
  lv_label_set_text(s_aid, "");
  lv_label_set_text(s_sw, "Reading application metadata and available records");
  ui_chrome_footer_set_text(s_footer, "Keep card still   BACK Cancel");

  const char *filename = s_load_path[0] ? strrchr(s_load_path, '/') + 1 : NULL;
  esp_err_t error = nfc_emv_service_start(&OWNER, filename);
  if (error != ESP_OK) {
    s_waiting = false;
    s_result.err = error;
    s_result.failed_stage = NFC_EMV_STAGE_INIT;
    ESP_LOGE(TAG, "Cannot start card inspection: %s", esp_err_to_name(error));
    show_error();
  }
}

static void refresh_cb(lv_timer_t *timer) {
  (void)timer;
  if (s_screen == NULL || s_status == NULL)
    return;

  nfc_emv_service_status_t snapshot;
  if (nfc_emv_service_status(&OWNER, &snapshot) != ESP_OK)
    return;
  if (s_waiting && !snapshot.running) {
    s_waiting = false;
    s_result = snapshot.result;
    if (snapshot.cancelled) {
      memset(&s_result, 0, sizeof(s_result));
      lv_label_set_text(s_status, "Inspection stopped");
      ui_chrome_footer_set_text(s_footer, "OK Retry   BACK Exit");
    } else if (s_result.err == HB_NFC_OK ||
               (s_result.app_count && s_result.failed_stage == NFC_EMV_STAGE_DONE))
      show_result();
    else
      show_error();
    return;
  }
  if (!snapshot.running)
    return;
  if (snapshot.cancelled) {
    lv_label_set_text(s_status, "Stopping NFC field...");
    ui_chrome_footer_set_text(s_footer, "BACK Exit");
    return;
  }
  nfc_emv_service_stage_t stage = snapshot.stage;
  switch (stage) {
    case NFC_EMV_STAGE_SEARCH:
      lv_label_set_text(s_status, "Searching for ISO14443-A card...");
      break;
    case NFC_EMV_STAGE_ACTIVATE:
      lv_label_set_text(s_status, "Activating ISO-DEP / ATS...");
      break;
    case NFC_EMV_STAGE_PPSE:
      lv_label_set_text(s_status, "Selecting EMV PPSE...");
      break;
    case NFC_EMV_STAGE_SELECT:
      lv_label_set_text(s_status, "Reading GPO, records and metadata...");
      break;
    default:
      break;
  }
}

static void load_submit(const char *text, void *context) {
  (void)context;
  if (!text || !*text || strchr(text, '/') || strchr(text, '\\') || strstr(text, "..") ||
      strpbrk(text, "\r\n") || nfc_emv_service_is_active(&OWNER))
    return;
  int count = snprintf(s_load_path, sizeof(s_load_path), NFC_ARCHIVE_DIRECTORY "/%s", text);
  if (count < 0 || (size_t)count >= sizeof(s_load_path)) {
    s_load_path[0] = 0;
    return;
  }
  start_scan();
}

static void nfc_bankcard_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  if (keyboard_is_open() || ev->action != INPUT_ACTION_PRESS)
    return;

  switch (ev->button) {
    case INPUT_BTN_BACK:
      (void)nfc_emv_service_cancel(&OWNER);
      ui_switch_screen(s_return);
      break;
    case INPUT_BTN_LEFT:
      if (!nfc_emv_service_is_active(&OWNER) && s_result.app_count) {
        s_selected_app = (s_selected_app + 1) % s_result.app_count;
        s_page = 0;
        show_selected_app();
      }
      break;
    case INPUT_BTN_RIGHT:
      if (!nfc_emv_service_is_active(&OWNER))
        keyboard_open_config(&(keyboard_config_t){.title = "Saved card path",
                                                  .initial = NULL,
                                                  .max_chars = 255,
                                                  .min_chars = 1,
                                                  .mode = KEYBOARD_TEXT},
                             load_submit,
                             NULL);
      break;
    case INPUT_BTN_OK:
      if (!nfc_emv_service_is_active(&OWNER)) {
        s_load_path[0] = 0;
        start_scan();
      }
      break;
    case INPUT_BTN_UP:
      if (!nfc_emv_service_is_active(&OWNER) && s_result.app_count > 0) {
        s_page = (s_page + 2U + s_card.profile.log_count) % (3U + s_card.profile.log_count);
        show_selected_app();
      }
      break;
    case INPUT_BTN_DOWN:
      if (!nfc_emv_service_is_active(&OWNER) && s_result.app_count > 0) {
        s_page++;
        show_selected_app();
      }
      break;
    default:
      break;
  }
}

static lv_obj_t *make_line(lv_obj_t *parent, lv_color_t color) {
  lv_obj_t *label = lv_label_create(parent);
  lv_obj_set_width(label, lv_pct(100));
  lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_font(label, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(label, color, 0);
  return label;
}

void ui_nfc_bankcard_stop(void) {
  (void)nfc_emv_service_cancel(&OWNER);
  if (s_timer != NULL) {
    lv_timer_del(s_timer);
    s_timer = NULL;
  }
}

void ui_nfc_bankcard_open(void) {
  const screen_id_t from = ui_current_screen();
  if (from == SCREEN_NFC_READ || from == SCREEN_NFC_SAVED)
    s_return = from;
  else if (from == SCREEN_NFC_MENU || from == SCREEN_HOME || from == SCREEN_MENU)
    s_return = SCREEN_NFC_MENU;
  s_load_path[0] = 0;
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }

  s_screen = ui_chrome_screen_create();

  ui_chrome_header(s_screen, "EMV INSPECT", "/assets/icons/contactless.bin");

  lv_obj_t *body = lv_obj_create(s_screen);
  lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(body, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(
      body, ui_screen_w() - 16, ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H);
  lv_obj_align(body, LV_ALIGN_TOP_MID, 0, UI_CHROME_HEADER_H);
  lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(body, 0, 0);
  lv_obj_set_style_pad_all(body, 6, 0);
  lv_obj_set_style_pad_row(body, 7, 0);
  lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);

  s_status = make_line(body, current_theme.text_main);
  lv_obj_set_style_text_font(s_status, &lv_font_montserrat_14, 0);
  s_uid = make_line(body, current_theme.text_secondary);
  s_link = make_line(body, current_theme.text_secondary);
  s_app = make_line(body, current_theme.text_main);
  s_aid = make_line(body, current_theme.border_accent);
  s_sw = make_line(body, current_theme.text_secondary);

  s_footer = ui_chrome_footer(s_screen, "Keep card still   BACK Cancel");
  ui_input_set_screen_handler(nfc_bankcard_input, NULL);
  ui_screen_load_owned(&s_screen, s_screen);

  s_timer = lv_timer_create(refresh_cb, EMV_UI_REFRESH_MS, NULL);
  if (s_timer == NULL) {
    ESP_LOGE(TAG, "Cannot create EMV screen timer");
    lv_label_set_text(s_status, "Cannot start card inspection");
    ui_chrome_footer_set_text(s_footer, "BACK Exit");
    return;
  }
  start_scan();
}
