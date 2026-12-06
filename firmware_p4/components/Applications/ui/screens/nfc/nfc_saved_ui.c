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

#include "nfc_saved_ui.h"

#include <stdio.h>
#include <string.h>

#include "nfc_protocol_service.h"

#include "lvgl.h"
#include "esp_log.h"

#include "st7789.h"

#include "assets_manager.h"
#include "capture_result_ui.h"
#include "msgbox_ui.h"
#include "nfc_sim.h"
#include "nfc_emulate_ui.h"
#include "nfc_ui_common.h"
#include "notify_ui.h"
#include "led_control.h"
#include "ui_list.h"
#include "ui_scroll.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"

static const char *TAG = "NFC_SAVED_UI";

#define SAVED_ICON        "/assets/icons/bookmarks.bin"
#define CARD_ICON         "/assets/icons/nfc.bin"
#define UID_VAL_LEN       40
#define DELETE_REFRESH_MS 100

enum { DT_NONE, DT_VIEW };

static lv_obj_t *s_screen = NULL;
static lv_obj_t *s_cont = NULL;
static lv_obj_t *s_cards[NFC_SIM_MAX_SAVED];
static int s_count = 0;
static int s_sel = 0;
static bool s_empty = false;

static lv_obj_t *s_ov = NULL;
static lv_obj_t *s_ov_footer = NULL;
static capture_result_t s_cr = {0};
static nfc_sim_card_t s_view_card;
static int s_detail = DT_NONE;
static int s_sel_idx = -1;
static lv_timer_t *s_delete_timer;
static bool s_is_deleting;
static bool s_exit_after_delete;

static void present_choices(void);

static void rebuild_async(void *p) {
  (void)p;
  ui_nfc_saved_open();
}

static void build_empty(void) {
  if (ui_list_empty_create(s_screen, "No saved cards", "Read a tag first", FILE_ICON_NFC) == NULL)
    notify(NOTIFY_WARNING, "Empty state unavailable");
}

static void relayout(void) {
  for (int i = 0; i < s_count; i++)
    ui_list_row_focus(s_cards[i], i == s_sel);
  if (s_sel >= 0 && s_sel < s_count)
    ui_scroll_reveal(s_cards[s_sel]);
}

static void overlay_close(void) {
  if (s_ov) {
    lv_obj_del(s_ov);
    s_ov = NULL;
  }
  s_cr = (capture_result_t){0};
  s_ov_footer = NULL;
  s_detail = DT_NONE;
}

static void overlay_open(const nfc_sim_card_t *c, int idx) {
  s_view_card = *c;

  s_ov = lv_obj_create(s_screen);
  lv_obj_set_size(s_ov, lv_pct(100), lv_pct(100));
  lv_obj_center(s_ov);
  lv_obj_remove_flag(s_ov, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(s_ov, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(s_ov, LV_OPA_90, 0);
  lv_obj_set_style_border_width(s_ov, 0, 0);
  lv_obj_set_style_pad_all(s_ov, 0, 0);

  // Transient card-detail overlay: snapshot header (no rebind) so closing it never
  // dangles the live saved-list's dynamic header underneath.
  ui_chrome_header_overlay(s_ov, "CARD", SAVED_ICON);
  s_ov_footer = ui_chrome_footer(s_ov, "OK  Options    BACK  Back");

  s_detail = DT_VIEW;
  s_sel_idx = idx;
  present_choices();
  ui_feedback(UI_FB_SELECT);
}

static void present_choices(void) {
  char uid[UID_VAL_LEN - sizeof("UID ")];
  static char valbuf[UID_VAL_LEN];
  nfc_sim_format_uid(&s_view_card, uid, sizeof(uid));
  snprintf(valbuf, sizeof(valbuf), "UID %s", uid);

  capture_result_cfg_t cfg = {
      .accent = current_theme.border_accent,
      .card_icon = CARD_ICON,
      .card_title = s_view_card.name[0] ? s_view_card.name : s_view_card.type,
      .card_sub = s_view_card.type,
      .card_value = valbuf,
      .primary_label = "Emulate",
  };
  const capture_result_action_cfg_t actions[] = {
      {.id = CAP_ACT_PRIMARY, .symbol = LV_SYMBOL_UPLOAD, .label = "Emulate"},
      {.id = CAP_ACT_DISCARD, .symbol = LV_SYMBOL_TRASH, .label = "Delete card + data"},
  };
  s_cr = capture_result_create_custom(s_ov, &cfg, actions, sizeof(actions) / sizeof(actions[0]));

  ui_chrome_footer_set_text(s_ov_footer, LV_SYMBOL_UP LV_SYMBOL_DOWN " Choose   OK Do   BACK Back");
}

static void delete_tick(lv_timer_t *timer) {
  nfc_protocol_status_t status;
  nfc_protocol_service_get_status(&status);
  if (status.running)
    return;
  lv_timer_delete(timer);
  s_delete_timer = NULL;
  s_is_deleting = false;
  if (status.state == NFC_PROTOCOL_STATE_DONE) {
    ESP_LOGI(TAG, "Deleted card and linked SD data");
    led_signal_info();
    ui_feedback(UI_FB_WRITE);
    notify(NOTIFY_INFO, "Card and dumps deleted");
    overlay_close();
    if (!s_exit_after_delete)
      ui_async_call(rebuild_async, NULL);
  } else {
    ESP_LOGW(TAG, "Card deletion incomplete: 0x%x", status.error);
    led_signal_warning();
    notify(NOTIFY_WARNING, "Not completed; check SD and retry");
    ui_chrome_footer_set_text(s_ov_footer, "Check SD, then retry delete   BACK");
  }
  if (s_exit_after_delete)
    ui_switch_screen(SCREEN_NFC_MENU);
}

static void on_del_confirm(bool confirm) {
  if (!confirm || s_is_deleting)
    return;
  s_delete_timer = lv_timer_create(delete_tick, DELETE_REFRESH_MS, NULL);
  if (s_delete_timer == NULL) {
    ESP_LOGE(TAG, "Cannot create deletion status timer");
    led_signal_error();
    notify(NOTIFY_WARNING, "Cannot start deletion; try again");
    return;
  }
  esp_err_t error =
      nfc_protocol_service_delete_saved(s_sel_idx, s_view_card.uid, s_view_card.uid_len);
  if (error == ESP_OK)
    error = nfc_protocol_service_start(NFC_PROTOCOL_OP_CARD_DELETE);
  if (error != ESP_OK) {
    lv_timer_delete(s_delete_timer);
    s_delete_timer = NULL;
    ESP_LOGW(TAG, "Cannot start card deletion: 0x%x", error);
    led_signal_warning();
    notify(NOTIFY_WARNING, "Card changed or NFC busy; reopen");
    return;
  }
  s_is_deleting = true;
  s_exit_after_delete = false;
  ui_chrome_footer_set_text(s_ov_footer, "Deleting card and linked data...");
}

static void nfc_saved_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  const bool nav = press || (ev->action == INPUT_ACTION_REPEAT);

  if (s_is_deleting) {
    if (press && ev->button == INPUT_BTN_BACK) {
      s_exit_after_delete = true;
      nfc_protocol_service_cancel();
      ui_chrome_footer_set_text(s_ov_footer, "Finishing storage operation...");
    }
    return;
  }

  if (s_detail == DT_VIEW) {
    if (ev->button == INPUT_BTN_BACK) {
      if (press)
        overlay_close();
      return;
    }
    switch (ev->button) {
      case INPUT_BTN_DOWN:
        if (nav) {
          capture_result_next(&s_cr);
          ui_feedback(UI_FB_NAV);
        }
        break;
      case INPUT_BTN_UP:
        if (nav) {
          capture_result_prev(&s_cr);
          ui_feedback(UI_FB_NAV);
        }
        break;
      case INPUT_BTN_OK:
        if (press) {
          if (capture_result_selected(&s_cr) == CAP_ACT_PRIMARY) {
            ui_feedback(UI_FB_EMULATE);
            if (strcmp(s_view_card.type, "Texkom") == 0) {
              if (nfc_protocol_service_select_texkom(s_sel_idx) == HB_NFC_OK)
                ui_switch_screen(SCREEN_NFC_TEXKOM_EMULATE);
              else
                msgbox_open(LV_SYMBOL_WARNING, "Cannot load Texkom card", "OK", NULL, NULL);
            } else if (strcmp(s_view_card.type, "SLIX / NFC-V") == 0 ||
                       strcmp(s_view_card.type, "ISO15693 / NFC-V") == 0) {
              if (nfc_protocol_service_select_v(s_sel_idx) == HB_NFC_OK)
                ui_switch_screen(SCREEN_NFC_V_EMULATE);
              else
                msgbox_open(LV_SYMBOL_WARNING, "Cannot load NFC-V card", "OK", NULL, NULL);
            } else if (strcmp(s_view_card.type, "ST25TB") == 0) {
              msgbox_open(LV_SYMBOL_WARNING, "Saved dump emulation unavailable", "OK", NULL, NULL);
            } else {
              ui_nfc_emulate_select_card(&s_view_card, SCREEN_NFC_SAVED);
              ui_switch_screen(SCREEN_NFC_EMULATE);
            }
          } else {
            msgbox_open(LV_SYMBOL_TRASH,
                        "Delete card and all its dumps?",
                        "Delete",
                        "Cancel",
                        on_del_confirm);
          }
        }
        break;
      default:
        break;
    }
    return;
  }

  switch (ev->button) {
    case INPUT_BTN_BACK:
    case INPUT_BTN_LEFT:
      if (press)
        ui_switch_screen(SCREEN_NFC_MENU);
      break;
    case INPUT_BTN_DOWN:
      if (nav && !s_empty && s_sel < s_count - 1) {
        s_sel++;
        relayout();
        ui_feedback(UI_FB_NAV);
      }
      break;
    case INPUT_BTN_UP:
      if (nav && !s_empty && s_sel > 0) {
        s_sel--;
        relayout();
        ui_feedback(UI_FB_NAV);
      }
      break;
    case INPUT_BTN_OK:
    case INPUT_BTN_RIGHT:
      if (press && !s_empty) {
        const nfc_sim_card_t *c = nfc_sim_saved_get(s_sel);
        if (c != NULL)
          overlay_open(c, s_sel);
      }
      break;
    default:
      break;
  }
}

static void screen_deleted(lv_event_t *event) {
  if (lv_event_get_target(event) == s_screen)
    ui_nfc_saved_stop();
}

void ui_nfc_saved_open(void) {
  ui_nfc_saved_stop();
  s_exit_after_delete = false;
  nfc_sim_init();
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }
  s_ov = NULL;
  s_ov_footer = NULL;
  s_cr = (capture_result_t){0};

  s_detail = DT_NONE;
  s_sel_idx = -1;

  s_screen = lv_obj_create(NULL);
  lv_obj_add_event_cb(s_screen, screen_deleted, LV_EVENT_DELETE, NULL);
  lv_obj_set_style_bg_color(s_screen, current_theme.screen_base, 0);
  lv_obj_set_style_bg_opa(s_screen, LV_OPA_COVER, 0);
  lv_obj_remove_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);

  ui_chrome_header(s_screen, "SAVED", SAVED_ICON);

  s_count = nfc_sim_saved_count();
  if (s_count > NFC_SIM_MAX_SAVED)
    s_count = NFC_SIM_MAX_SAVED;
  s_empty = (s_count == 0);
  if (s_sel >= s_count)
    s_sel = s_count > 0 ? s_count - 1 : 0;

  if (s_empty) {
    build_empty();
    ui_chrome_footer(s_screen, "BACK  Back");
  } else {
    s_cont = ui_list_create(s_screen);
    if (s_cont != NULL) {
      for (int i = 0; i < s_count; i++) {
        const nfc_sim_card_t *card = nfc_sim_saved_get(i);
        s_cards[i] = nfc_ui_file_row(s_cont, card, NULL).root;
      }
      lv_obj_update_layout(s_screen);
      relayout();
    }

    ui_chrome_footer(s_screen, LV_SYMBOL_UP LV_SYMBOL_DOWN " Browse   OK Open   BACK Exit");
  }

  ui_input_set_screen_handler(nfc_saved_input, NULL);
  ui_screen_load_owned(&s_screen, s_screen);
}

void ui_nfc_saved_stop(void) {
  if (s_delete_timer != NULL) {
    lv_timer_delete(s_delete_timer);
    s_delete_timer = NULL;
  }
  if (s_is_deleting)
    nfc_protocol_service_stop();
  s_is_deleting = false;
}
