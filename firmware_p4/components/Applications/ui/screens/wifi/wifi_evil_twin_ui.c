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

#include "wifi_evil_twin_ui.h"

#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"

#include "evil_twin.h"
#include "keyboard_ui.h"
#include "led_control.h"
#include "menu_component_ui.h"
#include "spi_protocol.h"
#include "sys_prio.h"
#include "tos_path.h"
#include "tos_storage_paths.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_scroll.h"
#include "ui_theme.h"
#include "waves_ui.h"
#include "wifi_live_scan_ui.h"

static const char *TAG = "WIFI_EVIL_TWIN_UI";
static const char *ET_ICON = "/assets/icons/wifi_tethering.bin";
static const char *HTML_ICON = "/assets/icons/description.bin";

#define ET_TMPL_PAGE_SIZE EVIL_TWIN_MAX_TEMPLATES
#define ET_SSID_LEN       33
#define ET_PW_LEN         64
#define ET_STATUS_LEN     48
#define ET_RESULT_LEN     96
#define ET_TITLE_LEN      36
#define ET_HINT_LEN       48
#define ET_PATH_MAX       256
#define ET_POLL_MS        500
#define TASK_STACK_SIZE   8192
#define TASK_PRIORITY     SYS_PRIO_SERVICE_LO
#define ET_MODE_DEFAULT   0
#define ET_MODE_CUSTOM    1
#define ET_THANKS_DEFAULT 0

#define ET_WAVES_Y_OFS      4
#define ET_CAPTION_Y_OFS    64
#define ET_CAPTION_COMPACT  50
#define ET_COMPACT_HEIGHT   260
#define ET_PREVIEW_LEN      224U
#define ET_DASHBOARD_MARGIN 6
#define ET_DASHBOARD_GAP    6

typedef enum {
  ET_SCANNING,
  ET_ENTER_SSID,
  ET_PICK_MODE,
  ET_LOADING_TEMPLATES,
  ET_PICK_INDEX,
  ET_PICK_THANKS,
  ET_ATTACK,
} et_state_t;

static lv_obj_t *s_screen = NULL;
EXT_RAM_BSS_ATTR static menu_component_t s_menu;

static lv_obj_t *s_dashboard_body = NULL;
static lv_obj_t *s_status_label = NULL;
static lv_obj_t *s_status_dot = NULL;
static lv_obj_t *s_ssid_label = NULL;
static lv_obj_t *s_mac_label = NULL;
static lv_obj_t *s_clients_label = NULL;
static lv_obj_t *s_clients_caption_label = NULL;
static lv_obj_t *s_submission_label = NULL;
static lv_obj_t *s_result_label = NULL;

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

static et_state_t s_state = ET_SCANNING;
static bool s_is_scanning = false;
static bool s_is_common_portal = false;

static evil_twin_template_catalog_t s_catalog;
static evil_twin_template_catalog_t s_pending_catalog;
static esp_err_t s_pending_err = ESP_OK;
static uint32_t s_pending_gen = 0;
static uint32_t s_tmpl_scan_gen = 0;
static bool s_is_tmpl_scanning = false;
static esp_err_t s_template_list_err = ESP_OK;
static size_t s_index_page = 0;
static int s_thanks_initial_sel = ET_THANKS_DEFAULT;
static bool s_use_custom = false;
static bool s_has_custom_thanks = false;
static char s_selected_index_name[EVIL_TWIN_TMPL_NAME_MAX];
static bool s_selected_template_has_thanks = false;

static char s_target_ssid[ET_SSID_LEN];
static uint8_t s_target_bssid[SPI_WIFI_EVIL_TWIN_BSSID_LEN];
static uint8_t s_target_channel = 0;
static bool s_has_pending_target = false;
static char s_status_text[ET_STATUS_LEN];
static char s_result_text[ET_RESULT_LEN];
static volatile bool s_is_attacking = false;
static volatile bool s_is_stop_requested = false;
static volatile uint32_t s_attack_gen = 0;
static size_t s_saved_submission_count = 0;
static bool s_is_captured = false;
static bool s_is_error = false;
static bool s_is_saved = false;
static volatile bool s_hotspot_active = false;
static bool s_has_hotspot_mac = false;
static bool s_has_hotspot_client_count = false;
static uint8_t s_hotspot_mac[6] = {0};
static uint8_t s_hotspot_client_count = 0;
static char s_preview_text[ET_PREVIEW_LEN] = "No submissions yet.";

static void wifi_evil_twin_input(const input_event_t *ev, void *ctx);
static void evil_twin_ap_selected(const wifi_ap_record_t *ap, void *ctx);
static void evil_twin_scan_closed(void *ctx);
static void evil_twin_open_selected_mode(void *ctx);
static void evil_twin_scan_open_failed(void *ctx);
static void common_portal_ssid_submitted(const char *text, void *user_data);
static esp_err_t custom_template_path(const char *template_name,
                                      const char *file_name,
                                      char *out_path,
                                      size_t out_path_len);

static bool portal_screen_is_active(void) {
  screen_id_t screen = ui_current_screen();
  return screen == SCREEN_WIFI_EVIL_TWIN || screen == SCREEN_WIFI_COMMON_PORTAL;
}

static bool template_scan_cancelled(void *context) {
  uint32_t generation = (uint32_t)(uintptr_t)context;
  bool is_cancelled;
  portENTER_CRITICAL(&s_lock);
  is_cancelled = generation != s_tmpl_scan_gen;
  portEXIT_CRITICAL(&s_lock);
  return is_cancelled;
}

static lv_obj_t *
dashboard_card(lv_obj_t *parent, int32_t left, int32_t top, int32_t width, int32_t height) {
  lv_obj_t *card = lv_obj_create(parent);
  if (card == NULL)
    return NULL;
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_width(card, width);
  lv_obj_set_height(card, height);
  lv_obj_align(card, LV_ALIGN_TOP_LEFT, left, top);
  lv_obj_set_style_radius(card, 10, 0);
  lv_obj_set_style_bg_color(card, current_theme.bg_secondary, 0);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(card, 1, 0);
  lv_obj_set_style_border_color(card, current_theme.border_interface, 0);
  lv_obj_set_style_border_opa(card, LV_OPA_60, 0);
  lv_obj_set_style_pad_all(card, 8, 0);
  return card;
}

static lv_obj_t *
dashboard_label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color) {
  lv_obj_t *label = lv_label_create(parent);
  if (label == NULL)
    return NULL;
  lv_label_set_text(label, text);
  lv_obj_set_style_text_font(label, font, 0);
  lv_obj_set_style_text_color(label, color, 0);
  return label;
}

static void copy_preview(const char *json) {
  if (json == NULL || json[0] == '\0')
    return;
  size_t length = strlen(json);
  bool is_truncated = length >= ET_PREVIEW_LEN;
  size_t copy_length = is_truncated ? ET_PREVIEW_LEN - 4U : length;
  while (copy_length > 0 && ((uint8_t)json[copy_length] & 0xC0U) == 0x80U)
    copy_length--;
  memcpy(s_preview_text, json, copy_length);
  if (is_truncated) {
    memcpy(s_preview_text + copy_length, "...", 3);
    copy_length += 3;
  }
  s_preview_text[copy_length] = '\0';
}

static size_t template_page_count(void) {
  if (s_catalog.count == 0)
    return 1;
  return (s_catalog.count + ET_TMPL_PAGE_SIZE - 1U) / ET_TMPL_PAGE_SIZE;
}

static size_t page_item_count(size_t page) {
  size_t start = page * ET_TMPL_PAGE_SIZE;
  if (start >= s_catalog.count)
    return 0;
  size_t remaining = s_catalog.count - start;
  return (remaining > ET_TMPL_PAGE_SIZE) ? ET_TMPL_PAGE_SIZE : remaining;
}

static void screen_deleted_cb(lv_event_t *ev) {
  if (lv_event_get_target(ev) != s_screen)
    return;
  s_screen = NULL;
  s_dashboard_body = NULL;
  s_status_label = NULL;
  s_status_dot = NULL;
  s_ssid_label = NULL;
  s_mac_label = NULL;
  s_clients_label = NULL;
  s_clients_caption_label = NULL;
  s_submission_label = NULL;
  s_result_label = NULL;
}

static void refresh_attack_labels(void) {
  if (s_status_label != NULL) {
    const char *state = s_is_error ? "Error" : (s_hotspot_active ? "Active" : "Starting");
    lv_label_set_text(s_status_label, state);
    lv_obj_set_style_text_color(s_status_label, current_theme.text_main, 0);
  }
  if (s_status_dot != NULL)
    lv_obj_set_style_bg_color(
        s_status_dot, s_is_error ? current_theme.border_inactive : current_theme.border_accent, 0);
  if (s_ssid_label != NULL)
    lv_label_set_text_fmt(s_ssid_label, "SSID: %s", s_target_ssid[0] ? s_target_ssid : "-");
  if (s_mac_label != NULL) {
    if (s_has_hotspot_mac) {
      lv_label_set_text_fmt(s_mac_label,
                            "MAC: %02X:%02X:%02X:%02X:%02X:%02X",
                            s_hotspot_mac[0],
                            s_hotspot_mac[1],
                            s_hotspot_mac[2],
                            s_hotspot_mac[3],
                            s_hotspot_mac[4],
                            s_hotspot_mac[5]);
    } else {
      lv_label_set_text(s_mac_label, "MAC: --:--:--:--:--:--");
    }
  }
  if (s_clients_label != NULL) {
    if (s_has_hotspot_client_count)
      lv_label_set_text_fmt(s_clients_label, "%u", s_hotspot_client_count);
    else
      lv_label_set_text(s_clients_label, "--");
  }
  if (s_submission_label != NULL)
    lv_label_set_text_fmt(
        s_submission_label, "Submissions saved: %u", (unsigned)s_saved_submission_count);
  if (s_result_label != NULL) {
    lv_label_set_text(s_result_label, s_preview_text);
    lv_obj_set_style_text_color(
        s_result_label, s_is_captured ? current_theme.text_main : current_theme.text_secondary, 0);
  }
}

static void build_attack_dashboard(void) {
  ui_chrome_header(s_screen, s_is_common_portal ? "COMMON PORTAL" : "EVIL TWIN", ET_ICON);

  const int32_t body_height = ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H;
  lv_obj_t *body = lv_obj_create(s_screen);
  lv_obj_remove_style_all(body);
  lv_obj_set_size(body, ui_screen_w() - 2 * ET_DASHBOARD_MARGIN, body_height);
  lv_obj_align(body, LV_ALIGN_TOP_MID, 0, UI_CHROME_HEADER_H);
  lv_obj_set_style_bg_color(body, current_theme.screen_base, 0);
  lv_obj_set_style_bg_opa(body, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(body, 2, 0);
  lv_obj_set_style_border_color(body, current_theme.border_accent, 0);
  lv_obj_set_style_border_opa(body, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(body, 14, 0);
  lv_obj_set_style_pad_all(body, 8, 0);
  ui_scroll_vertical(body);
  lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_ON);
  s_dashboard_body = body;

  const int32_t width = ui_screen_w() - 2 * ET_DASHBOARD_MARGIN - 16;
  const int32_t column_gap = ET_DASHBOARD_GAP;
  const int32_t column_width = (width - column_gap) / 2;
  const int32_t status_height = 92;
  const int32_t network_height = 88;
  const int32_t preview_height = 142;
  const int32_t status_top = 0;
  const int32_t network_top = status_top + status_height + column_gap;
  const int32_t preview_top = network_top + network_height + column_gap;
  const int32_t content_height = preview_top + preview_height + 8;
  lv_obj_t *content_size = lv_obj_create(body);
  lv_obj_remove_style_all(content_size);
  lv_obj_set_size(content_size, width, content_height);
  lv_obj_align(content_size, LV_ALIGN_TOP_LEFT, 0, 0);
  lv_obj_clear_flag(content_size, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *status_card = dashboard_card(content_size, 0, status_top, column_width, status_height);
  lv_obj_t *clients_card = dashboard_card(
      content_size, column_width + column_gap, status_top, column_width, status_height);
  lv_obj_t *network_card = dashboard_card(content_size, 0, network_top, width, network_height);
  lv_obj_t *preview_card = dashboard_card(content_size, 0, preview_top, width, preview_height);
  if (status_card == NULL || network_card == NULL || clients_card == NULL || preview_card == NULL) {
    ESP_LOGE(TAG, "Failed to allocate hotspot dashboard cards");
    led_signal_error();
    return;
  }

  lv_obj_t *status_title = dashboard_label(
      status_card, "HOTSPOT STATUS", &lv_font_montserrat_12, current_theme.text_secondary);
  if (status_title != NULL) {
    lv_obj_set_width(status_title, LV_PCT(100));
    lv_obj_set_height(status_title, 28);
    lv_label_set_long_mode(status_title, LV_LABEL_LONG_WRAP);
    lv_obj_align(status_title, LV_ALIGN_TOP_LEFT, 0, 0);
  }
  s_status_dot = lv_obj_create(status_card);
  if (s_status_dot != NULL) {
    lv_obj_remove_style_all(s_status_dot);
    lv_obj_set_size(s_status_dot, 10, 10);
    lv_obj_set_style_radius(s_status_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_align(s_status_dot, LV_ALIGN_BOTTOM_LEFT, 0, -5);
  }
  s_status_label =
      dashboard_label(status_card, "STARTING", &lv_font_montserrat_14, current_theme.border_accent);
  if (s_status_label != NULL) {
    lv_obj_set_width(s_status_label, LV_PCT(75));
    lv_obj_set_height(s_status_label, 22);
    lv_label_set_long_mode(s_status_label, LV_LABEL_LONG_DOT);
    lv_obj_align(s_status_label, LV_ALIGN_BOTTOM_LEFT, 18, 0);
  }

  lv_obj_t *network_title = dashboard_label(
      network_card, "NETWORK", &lv_font_montserrat_12, current_theme.text_secondary);
  if (network_title != NULL)
    lv_obj_align(network_title, LV_ALIGN_TOP_LEFT, 0, 0);
  s_ssid_label =
      dashboard_label(network_card, "SSID: -", &lv_font_montserrat_12, current_theme.text_main);
  if (s_ssid_label != NULL) {
    lv_obj_set_width(s_ssid_label, LV_PCT(100));
    lv_obj_set_height(s_ssid_label, 18);
    lv_label_set_long_mode(s_ssid_label, LV_LABEL_LONG_DOT);
    lv_obj_align(s_ssid_label, LV_ALIGN_TOP_LEFT, 0, 18);
  }
  s_mac_label = dashboard_label(
      network_card, "MAC: --:--:--:--:--:--", &lv_font_montserrat_12, current_theme.text_main);
  if (s_mac_label != NULL) {
    lv_obj_set_height(s_mac_label, 18);
    lv_obj_align(s_mac_label, LV_ALIGN_TOP_LEFT, 0, 36);
  }

  lv_obj_t *clients_title = dashboard_label(
      clients_card, "DEVICES CONNECTED", &lv_font_montserrat_12, current_theme.text_secondary);
  if (clients_title != NULL) {
    lv_obj_set_width(clients_title, LV_PCT(100));
    lv_obj_set_height(clients_title, 28);
    lv_label_set_long_mode(clients_title, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(clients_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(clients_title, LV_ALIGN_TOP_MID, 0, 0);
  }
  s_clients_label =
      dashboard_label(clients_card, "--", &lv_font_montserrat_24, current_theme.text_main);
  if (s_clients_label != NULL) {
    lv_obj_set_width(s_clients_label, LV_PCT(100));
    lv_obj_set_height(s_clients_label, 34);
    lv_obj_set_style_text_align(s_clients_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_clients_label, LV_ALIGN_TOP_MID, 0, 30);
  }
  s_clients_caption_label = dashboard_label(
      clients_card, "connected now", &lv_font_montserrat_12, current_theme.text_secondary);
  if (s_clients_caption_label != NULL) {
    lv_obj_set_width(s_clients_caption_label, LV_PCT(100));
    lv_obj_set_style_text_align(s_clients_caption_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_clients_caption_label, LV_ALIGN_BOTTOM_MID, 0, 0);
  }

  lv_obj_t *preview_title = dashboard_label(
      preview_card, "SESSION PREVIEW", &lv_font_montserrat_12, current_theme.text_secondary);
  if (preview_title != NULL) {
    lv_obj_set_width(preview_title, LV_PCT(100));
    lv_obj_set_style_text_align(preview_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(preview_title, LV_ALIGN_TOP_MID, 0, 0);
  }
  s_submission_label = dashboard_label(
      preview_card, "Submissions saved: 0", &lv_font_montserrat_12, current_theme.border_accent);
  if (s_submission_label != NULL)
    lv_obj_align(s_submission_label, LV_ALIGN_TOP_LEFT, 0, 18);
  s_result_label = dashboard_label(
      preview_card, s_preview_text, &lv_font_montserrat_12, current_theme.text_secondary);
  if (s_result_label != NULL) {
    lv_obj_set_width(s_result_label, LV_PCT(100));
    lv_obj_set_height(s_result_label, 86);
    lv_label_set_long_mode(s_result_label, LV_LABEL_LONG_WRAP);
    lv_obj_align(s_result_label, LV_ALIGN_TOP_LEFT, 0, 36);
  }

  ui_chrome_footer(s_screen, "BACK: Stop");
  refresh_attack_labels();
}

static void build_screen(void) {
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }
  s_dashboard_body = NULL;
  s_status_label = NULL;
  s_status_dot = NULL;
  s_ssid_label = NULL;
  s_mac_label = NULL;
  s_clients_label = NULL;
  s_clients_caption_label = NULL;
  s_submission_label = NULL;
  s_result_label = NULL;

  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL) {
    ESP_LOGE(TAG, "Failed to allocate Evil Twin screen");
    led_signal_error();
    return;
  }
  lv_obj_add_event_cb(s_screen, screen_deleted_cb, LV_EVENT_DELETE, NULL);

  s_menu = (menu_component_t){0};

  int32_t caption_y = (lv_display_get_vertical_resolution(NULL) <= ET_COMPACT_HEIGHT)
                          ? ET_CAPTION_COMPACT
                          : ET_CAPTION_Y_OFS;

  if (s_state == ET_SCANNING) {
    ui_chrome_header(s_screen, "EVIL TWIN", ET_ICON);
    waves_create(s_screen, LV_ALIGN_CENTER, 0, ET_WAVES_Y_OFS, LV_SYMBOL_WIFI, ET_ICON);
    lv_obj_t *cap = lv_label_create(s_screen);
    lv_label_set_text(cap, "Scanning APs...");
    lv_obj_set_style_text_color(cap, current_theme.text_main, 0);
    lv_obj_set_style_text_font(cap, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_align(cap, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(cap, LV_ALIGN_CENTER, 0, caption_y);
    ui_chrome_footer(s_screen, LV_SYMBOL_LEFT "  Back");
  } else if (s_state == ET_ENTER_SSID) {
    s_menu = menu_component_create(s_screen, "COMMON PORTAL", ET_ICON);
    menu_component_add_selector(
        &s_menu, ET_ICON, "AP name", s_target_ssid[0] != '\0' ? s_target_ssid : "Enter name");
    menu_component_set_hint(&s_menu, "OK edit   BACK exit");
  } else if (s_state == ET_LOADING_TEMPLATES) {
    ui_chrome_header(s_screen, "LOGIN HTML", HTML_ICON);
    waves_create(s_screen, LV_ALIGN_CENTER, 0, ET_WAVES_Y_OFS, NULL, HTML_ICON);
    lv_obj_t *cap = lv_label_create(s_screen);
    lv_label_set_text(cap, "Loading templates...");
    lv_obj_set_style_text_color(cap, current_theme.text_main, 0);
    lv_obj_set_style_text_font(cap, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_align(cap, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(cap, LV_ALIGN_CENTER, 0, caption_y);
    ui_chrome_footer(s_screen, "BACK: Cancel");
  } else if (s_state == ET_PICK_MODE) {
    s_menu = menu_component_create(s_screen, "PORTAL HTML", HTML_ICON);
    menu_component_add_item(&s_menu, ET_ICON, "Default (C5 Flash)");
    menu_component_add_item(&s_menu, HTML_ICON, "Custom (microSD)");
    menu_component_select(&s_menu, s_use_custom ? ET_MODE_CUSTOM : ET_MODE_DEFAULT);
    menu_component_set_hint(&s_menu, "OK select   BACK networks");
  } else if (s_state == ET_PICK_INDEX) {
    size_t pages = template_page_count();
    if (s_index_page >= pages)
      s_index_page = 0;
    char title[ET_TITLE_LEN];
    if (pages > 1)
      snprintf(
          title, sizeof(title), "LOGIN HTML %u/%u", (unsigned)(s_index_page + 1), (unsigned)pages);
    else
      snprintf(title, sizeof(title), "LOGIN HTML");

    s_menu = menu_component_create(s_screen, title, HTML_ICON);
    if (s_template_list_err != ESP_OK) {
      const char *msg = (s_template_list_err == ESP_ERR_NOT_FOUND)       ? "Templates dir missing"
                        : (s_template_list_err == ESP_ERR_NO_MEM)        ? "Out of memory"
                        : (s_template_list_err == ESP_ERR_INVALID_STATE) ? "SD scan busy, retry"
                                                                         : "SD card unavailable";
      menu_component_add_item(&s_menu, HTML_ICON, msg);
      menu_component_set_hint(&s_menu, "BACK mode");
    } else if (s_catalog.count == 0) {
      const char *empty_msg = (s_catalog.skipped_template_count > 0) ? "No valid template folders"
                                                                     : "No template folders found";
      menu_component_add_item(&s_menu, HTML_ICON, empty_msg);
      char hint[ET_HINT_LEN];
      if (s_catalog.skipped_template_count > 0)
        snprintf(hint,
                 sizeof(hint),
                 "%u invalid skipped   BACK",
                 (unsigned)s_catalog.skipped_template_count);
      else
        snprintf(hint, sizeof(hint), "Add template folders in SD   BACK");
      menu_component_set_hint(&s_menu, hint);
    } else {
      size_t start = s_index_page * ET_TMPL_PAGE_SIZE;
      size_t items = page_item_count(s_index_page);
      for (size_t i = 0; i < items; ++i)
        menu_component_add_file(&s_menu, FILE_ICON_FILE, s_catalog.names[start + i], "Template");
      char hint[ET_HINT_LEN];
      if (pages > 1)
        snprintf(hint,
                 sizeof(hint),
                 "L/R page | OK next%s",
                 s_catalog.is_truncated ? " (catalog truncated)" : "");
      else if (s_catalog.skipped_template_count > 0)
        snprintf(hint,
                 sizeof(hint),
                 "OK next | %u invalid skipped",
                 (unsigned)s_catalog.skipped_template_count);
      else
        snprintf(hint, sizeof(hint), "OK next   BACK mode");
      menu_component_set_hint(&s_menu, hint);
    }
  } else if (s_state == ET_PICK_THANKS) {
    s_menu = menu_component_create(s_screen, "THANK-YOU HTML", HTML_ICON);
    menu_component_add_item(&s_menu, ET_ICON, "Default (C5 Flash)");
    if (s_selected_template_has_thanks)
      menu_component_add_file(&s_menu, FILE_ICON_FILE, "thank_you.html", "Custom");
    int sel = (s_selected_template_has_thanks && s_thanks_initial_sel == 1) ? 1 : 0;
    menu_component_select(&s_menu, sel);
    s_thanks_initial_sel = ET_THANKS_DEFAULT;
    menu_component_set_hint(&s_menu, "OK start   BACK template");
  } else {
    build_attack_dashboard();
  }

  ui_input_set_screen_handler(wifi_evil_twin_input, NULL);
  ui_screen_load_owned(&s_screen, s_screen);
}

static void evil_twin_ap_selected(const wifi_ap_record_t *ap, void *ctx) {
  (void)ctx;
  if (ap == NULL || ap->ssid[0] == '\0' || ui_current_screen() != SCREEN_WIFI_EVIL_TWIN) {
    ESP_LOGW(TAG, "Cannot select hidden or unavailable AP for Evil Twin");
    return;
  }
  strncpy(s_target_ssid, (const char *)ap->ssid, sizeof(s_target_ssid) - 1);
  s_target_ssid[sizeof(s_target_ssid) - 1] = '\0';
  memcpy(s_target_bssid, ap->bssid, sizeof(s_target_bssid));
  s_target_channel = ap->primary;
  s_has_pending_target = true;
  ui_feedback(UI_FB_SELECT);
  ui_async_call(evil_twin_open_selected_mode, NULL);
}

static void evil_twin_open_selected_mode(void *ctx) {
  (void)ctx;
  if (!s_has_pending_target || ui_current_screen() != SCREEN_WIFI_EVIL_TWIN)
    return;
  ui_switch_screen(SCREEN_WIFI_EVIL_TWIN);
}

static void evil_twin_scan_closed(void *ctx) {
  (void)ctx;
  s_is_scanning = false;
  if (ui_current_screen() == SCREEN_WIFI_EVIL_TWIN && !s_has_pending_target)
    ui_switch_screen(SCREEN_WIFI_MENU);
}

static void evil_twin_scan_open_failed(void *ctx) {
  (void)ctx;
  if (ui_current_screen() == SCREEN_WIFI_EVIL_TWIN) {
    led_signal_error();
    ui_switch_screen(SCREEN_WIFI_MENU);
  }
}

static void templates_loaded_cb(void *unused) {
  (void)unused;

  evil_twin_template_catalog_t loaded = {0};
  esp_err_t err = ESP_OK;
  uint32_t gen = 0;
  uint32_t current_gen = 0;

  portENTER_CRITICAL(&s_lock);
  loaded = s_pending_catalog;
  memset(&s_pending_catalog, 0, sizeof(s_pending_catalog));
  err = s_pending_err;
  gen = s_pending_gen;
  current_gen = s_tmpl_scan_gen;
  portEXIT_CRITICAL(&s_lock);

  if (!portal_screen_is_active() || s_state != ET_LOADING_TEMPLATES || gen != current_gen) {
    evil_twin_catalog_free(&loaded);
    return;
  }

  evil_twin_catalog_free(&s_catalog);
  s_catalog = loaded;
  s_template_list_err = err;
  s_index_page = 0;
  s_state = ET_PICK_INDEX;
  build_screen();
}

static void template_scan_task(void *arg) {
  uint32_t my_gen = (uint32_t)(uintptr_t)arg;
  evil_twin_template_catalog_t local = {0};
  evil_twin_template_catalog_t discarded = {0};
  evil_twin_catalog_options_t options = {
      .dir_path = NULL,
      .capacity = EVIL_TWIN_CATALOG_MAX,
      .is_cancelled = template_scan_cancelled,
      .cancel_context = (void *)(uintptr_t)my_gen,
  };

  esp_err_t err = evil_twin_catalog_load_with_options(&options, &local);

  portENTER_CRITICAL(&s_lock);
  bool still_valid = (my_gen == s_tmpl_scan_gen);
  if (still_valid) {
    discarded = s_pending_catalog;
    s_pending_catalog = local;
    memset(&local, 0, sizeof(local));
    s_pending_err = err;
    s_pending_gen = my_gen;
  }
  s_is_tmpl_scanning = false;
  portEXIT_CRITICAL(&s_lock);

  evil_twin_catalog_free(&discarded);
  evil_twin_catalog_free(&local);

  if (still_valid)
    ui_async_call(templates_loaded_cb, NULL);

  vTaskDelete(NULL);
}

static void cancel_template_scan(void) {
  evil_twin_template_catalog_t discarded = {0};
  portENTER_CRITICAL(&s_lock);
  s_tmpl_scan_gen++;
  discarded = s_pending_catalog;
  memset(&s_pending_catalog, 0, sizeof(s_pending_catalog));
  portEXIT_CRITICAL(&s_lock);
  evil_twin_catalog_free(&discarded);
}

static void open_custom_templates(void) {
  evil_twin_catalog_free(&s_catalog);
  s_index_page = 0;

  portENTER_CRITICAL(&s_lock);
  bool busy = s_is_tmpl_scanning;
  uint32_t gen = 0;
  if (!busy) {
    s_is_tmpl_scanning = true;
    gen = ++s_tmpl_scan_gen;
  }
  portEXIT_CRITICAL(&s_lock);

  if (busy) {
    s_template_list_err = ESP_ERR_INVALID_STATE;
    s_state = ET_PICK_INDEX;
    build_screen();
    return;
  }

  s_template_list_err = ESP_OK;
  s_state = ET_LOADING_TEMPLATES;
  build_screen();

  if (xTaskCreatePinnedToCore(template_scan_task,
                              "et_tmpl_scan",
                              TASK_STACK_SIZE,
                              (void *)(uintptr_t)gen,
                              TASK_PRIORITY,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    portENTER_CRITICAL(&s_lock);
    s_is_tmpl_scanning = false;
    portEXIT_CRITICAL(&s_lock);
    ESP_LOGE(TAG, "Failed to create template scan task");
    led_signal_error();
    s_template_list_err = ESP_ERR_NO_MEM;
    s_state = ET_PICK_INDEX;
    build_screen();
  }
}

static void attack_status_cb(void *unused) {
  (void)unused;
  if (!portal_screen_is_active() || s_state != ET_ATTACK)
    return;
  refresh_attack_labels();
}

static void submission_ready_cb(void *unused) {
  (void)unused;
  if (!portal_screen_is_active() || s_state != ET_ATTACK)
    return;
  refresh_attack_labels();
}

static void set_attack_state(const char *status, const char *result, bool is_error) {
  strncpy(s_status_text, status, sizeof(s_status_text) - 1);
  s_status_text[sizeof(s_status_text) - 1] = '\0';
  strncpy(s_result_text, result, sizeof(s_result_text) - 1);
  s_result_text[sizeof(s_result_text) - 1] = '\0';
  s_is_error = is_error;
}

static void refresh_hotspot_metrics(void) {
  s_hotspot_active = evil_twin_is_hotspot_active();

  if (!s_has_hotspot_mac) {
    uint8_t mac[6] = {0};
    if (evil_twin_get_hotspot_mac(mac) == ESP_OK) {
      memcpy(s_hotspot_mac, mac, sizeof(s_hotspot_mac));
      s_has_hotspot_mac = true;
    }
  }

  uint8_t client_count = 0;
  if (evil_twin_get_hotspot_client_count(&client_count) == ESP_OK) {
    s_hotspot_client_count = client_count;
    s_has_hotspot_client_count = true;
  } else {
    s_hotspot_client_count = 0;
    s_has_hotspot_client_count = false;
  }
}

static esp_err_t custom_template_path(const char *template_name,
                                      const char *file_name,
                                      char *out_path,
                                      size_t out_path_len) {
  if (template_name == NULL || file_name == NULL || out_path == NULL || out_path_len == 0)
    return ESP_ERR_INVALID_ARG;

  char template_dir[ET_PATH_MAX];
  esp_err_t err =
      tos_path_join(TOS_PATH_CAPTIVE_TMPL, template_name, template_dir, sizeof(template_dir));
  if (err != ESP_OK)
    return err;
  return tos_path_join(template_dir, file_name, out_path, out_path_len);
}

static void attack_task(void *arg) {
  (void)arg;
  const uint32_t gen = s_attack_gen;

  (void)evil_twin_clear_templates(SPI_WIFI_EVIL_TWIN_TMPL_ALL);

  if (s_use_custom) {
    char index_path[ET_PATH_MAX];
    if (custom_template_path(s_selected_index_name, "index.html", index_path, sizeof(index_path)) !=
            ESP_OK ||
        !evil_twin_upload_template_slot(index_path, SPI_WIFI_EVIL_TWIN_TMPL_INDEX)) {
      ESP_LOGE(TAG, "Failed to upload login template: %s/index.html", s_selected_index_name);
      led_signal_error();
      set_attack_state("Upload failed", "Could not load login HTML. BACK to retry.", true);
      ui_async_call(attack_status_cb, NULL);
      s_is_attacking = false;
      vTaskDelete(NULL);
      return;
    }

    if (s_has_custom_thanks) {
      char thanks_path[ET_PATH_MAX];
      if (custom_template_path(
              s_selected_index_name, "thank_you.html", thanks_path, sizeof(thanks_path)) !=
              ESP_OK ||
          !evil_twin_upload_template_slot(thanks_path, SPI_WIFI_EVIL_TWIN_TMPL_THANKS)) {
        ESP_LOGE(
            TAG, "Failed to upload thank-you template: %s/thank_you.html", s_selected_index_name);
        (void)evil_twin_clear_templates(SPI_WIFI_EVIL_TWIN_TMPL_ALL);
        led_signal_error();
        set_attack_state("Upload failed", "Could not load thanks HTML. BACK to retry.", true);
        ui_async_call(attack_status_cb, NULL);
        s_is_attacking = false;
        vTaskDelete(NULL);
        return;
      }
    }
  }

  if (s_is_stop_requested || s_attack_gen != gen) {
    (void)evil_twin_clear_templates(SPI_WIFI_EVIL_TWIN_TMPL_ALL);
    s_is_attacking = false;
    vTaskDelete(NULL);
    return;
  }

  evil_twin_reset_submissions();
  uint8_t target_channel = s_is_common_portal ? 0 : s_target_channel;
  evil_twin_start_attack_with_bssid_channel(
      s_target_ssid, s_is_common_portal ? NULL : s_target_bssid, target_channel);
  refresh_hotspot_metrics();

  set_attack_state("Broadcasting...",
                   s_use_custom ? "Custom HTML active. Waiting for submissions..."
                                : "Waiting for submissions...",
                   false);
  ui_async_call(attack_status_cb, NULL);

  bool submission_error_reported = false;
  while (!s_is_stop_requested && s_attack_gen == gen) {
    refresh_hotspot_metrics();
    if (!s_hotspot_active) {
      set_attack_state("Start failed", "The captive portal stopped before it became ready.", true);
      s_is_attacking = false;
      led_signal_error();
      ui_async_call(attack_status_cb, NULL);
      vTaskDelete(NULL);
      return;
    }
    ui_async_call(attack_status_cb, NULL);
    size_t submission_count = evil_twin_get_submission_count();
    while (s_saved_submission_count < submission_count) {
      char submission_json[EVIL_TWIN_SUBMISSION_JSON_MAX];
      esp_err_t fetch_err = evil_twin_get_submission(
          s_saved_submission_count, submission_json, sizeof(submission_json));
      if (fetch_err != ESP_OK) {
        ESP_LOGE(TAG,
                 "Failed to fetch submission %u: %s",
                 (unsigned)s_saved_submission_count,
                 esp_err_to_name(fetch_err));
        s_is_saved = false;
        set_attack_state("Submission error", "Could not fetch response. Retrying.", true);
        if (!submission_error_reported) {
          submission_error_reported = true;
          led_signal_error();
          ui_async_call(submission_ready_cb, NULL);
        }
        break;
      }
      s_is_saved = (evil_twin_save_submission(submission_json) == ESP_OK);
      if (!s_is_saved) {
        set_attack_state("Save failed", "Could not save response to SD. Retrying.", true);
        if (!submission_error_reported) {
          submission_error_reported = true;
          ui_async_call(submission_ready_cb, NULL);
        }
        break;
      }
      submission_error_reported = false;
      s_saved_submission_count++;
      s_is_captured = true;
      copy_preview(submission_json);
      snprintf(s_result_text,
               sizeof(s_result_text),
               "Submission %u saved to SD",
               (unsigned)s_saved_submission_count);
      strncpy(s_status_text, "Received!", sizeof(s_status_text) - 1);
      s_status_text[sizeof(s_status_text) - 1] = '\0';
      s_is_error = false;
      ui_async_call(submission_ready_cb, NULL);
    }
    vTaskDelay(pdMS_TO_TICKS(ET_POLL_MS));
  }

  evil_twin_stop_attack();
  s_hotspot_active = false;
  s_is_attacking = false;
  vTaskDelete(NULL);
}

static void start_attack(void) {
  s_is_captured = false;
  s_is_error = false;
  s_is_saved = false;
  s_saved_submission_count = 0;
  s_hotspot_active = false;
  s_has_hotspot_mac = false;
  s_has_hotspot_client_count = false;
  memset(s_hotspot_mac, 0, sizeof(s_hotspot_mac));
  s_hotspot_client_count = 0;
  strncpy(s_preview_text, "No submissions yet.", sizeof(s_preview_text) - 1);
  s_preview_text[sizeof(s_preview_text) - 1] = '\0';
  s_state = ET_ATTACK;

  if (s_is_attacking) {
    s_is_stop_requested = true;
    s_attack_gen++;
    set_attack_state("Busy", "Stopping previous session. Retry.", true);
    build_screen();
    return;
  }

  s_is_stop_requested = false;
  s_attack_gen++;
  if (s_use_custom) {
    set_attack_state("Uploading HTML...", s_selected_index_name, false);
  } else {
    set_attack_state("Starting...", "Default C5 HTML", false);
  }
  build_screen();

  s_is_attacking = true;
  if (xTaskCreatePinnedToCore(
          attack_task, "evil_twin", TASK_STACK_SIZE, NULL, TASK_PRIORITY, NULL, SYS_CORE_RADIO) !=
      pdPASS) {
    s_is_attacking = false;
    ESP_LOGE(TAG, "Failed to create Evil Twin task");
    led_signal_error();
    set_attack_state("Start failed", "Out of memory. BACK to exit.", true);
    refresh_attack_labels();
    return;
  }
  ui_feedback(UI_FB_SELECT);
}

static void common_portal_ssid_submitted(const char *text, void *user_data) {
  (void)user_data;
  if (ui_current_screen() != SCREEN_WIFI_COMMON_PORTAL || text == NULL || text[0] == '\0')
    return;
  strncpy(s_target_ssid, text, sizeof(s_target_ssid) - 1);
  s_target_ssid[sizeof(s_target_ssid) - 1] = '\0';
  s_state = ET_PICK_MODE;
  s_use_custom = false;
  s_has_custom_thanks = false;
  build_screen();
}

static void wifi_evil_twin_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  const bool nav = press || (ev->action == INPUT_ACTION_REPEAT);

  switch (ev->button) {
    case INPUT_BTN_DOWN:
      if (s_state == ET_ATTACK && nav) {
        ui_scroll_move(s_dashboard_body, press ? 64 : 24);
      } else if (nav && s_state != ET_SCANNING && s_state != ET_LOADING_TEMPLATES) {
        menu_component_next(&s_menu);
      }
      break;
    case INPUT_BTN_UP:
      if (s_state == ET_ATTACK && nav) {
        ui_scroll_move(s_dashboard_body, press ? -64 : -24);
      } else if (nav && s_state != ET_SCANNING && s_state != ET_LOADING_TEMPLATES) {
        menu_component_prev(&s_menu);
      }
      break;
    case INPUT_BTN_BACK:
      if (!press)
        break;
      if (s_state == ET_PICK_THANKS) {
        s_state = ET_PICK_INDEX;
        build_screen();
      } else if (s_state == ET_LOADING_TEMPLATES) {
        cancel_template_scan();
        s_state = ET_PICK_MODE;
        build_screen();
      } else if (s_state == ET_PICK_INDEX) {
        s_state = ET_PICK_MODE;
        build_screen();
      } else if (s_state == ET_PICK_MODE) {
        if (s_is_common_portal) {
          s_state = ET_ENTER_SSID;
          build_screen();
        } else {
          s_has_pending_target = false;
          ui_switch_screen(SCREEN_WIFI_EVIL_TWIN);
        }
      } else if (s_state == ET_ENTER_SSID) {
        ui_switch_screen(SCREEN_WIFI_MENU);
      } else {
        ui_wifi_evil_twin_stop();
        ESP_LOGI(TAG, "evil-twin screen closed");
        ui_switch_screen(SCREEN_WIFI_MENU);
      }
      break;
    case INPUT_BTN_LEFT:
    case INPUT_BTN_RIGHT:
      if (!press)
        break;
      if (s_state == ET_PICK_INDEX && s_template_list_err == ESP_OK && s_catalog.count > 0) {
        size_t pages = template_page_count();
        if (pages > 1) {
          if (ev->button == INPUT_BTN_RIGHT)
            s_index_page = (s_index_page + 1U) % pages;
          else
            s_index_page = (s_index_page == 0) ? (pages - 1U) : (s_index_page - 1U);
          build_screen();
        }
      }
      break;
    case INPUT_BTN_OK:
      if (!press)
        break;
      if (s_state == ET_ENTER_SSID) {
        keyboard_open_config(&(keyboard_config_t){.title = "Common Portal AP name",
                                                  .initial = s_target_ssid,
                                                  .max_chars = ET_SSID_LEN - 1,
                                                  .min_chars = 1,
                                                  .mode = KEYBOARD_TEXT},
                             common_portal_ssid_submitted,
                             NULL);
      } else if (s_state == ET_PICK_MODE) {
        int sel = menu_component_get_selected(&s_menu);
        if (sel == ET_MODE_DEFAULT) {
          s_use_custom = false;
          s_has_custom_thanks = false;
          start_attack();
        } else if (sel == ET_MODE_CUSTOM) {
          open_custom_templates();
        }
      } else if (s_state == ET_PICK_INDEX && s_template_list_err == ESP_OK && s_catalog.count > 0) {
        int sel = menu_component_get_selected(&s_menu);
        size_t idx = s_index_page * ET_TMPL_PAGE_SIZE + (size_t)sel;
        if (sel >= 0 && idx < s_catalog.count) {
          strncpy(s_selected_index_name, s_catalog.names[idx], EVIL_TWIN_TMPL_NAME_MAX - 1);
          s_selected_index_name[EVIL_TWIN_TMPL_NAME_MAX - 1] = '\0';
          s_selected_template_has_thanks = s_catalog.has_thanks[idx];
          s_thanks_initial_sel = s_selected_template_has_thanks ? 1 : ET_THANKS_DEFAULT;
          s_state = ET_PICK_THANKS;
          build_screen();
        }
      } else if (s_state == ET_PICK_THANKS) {
        int sel = menu_component_get_selected(&s_menu);
        s_use_custom = true;
        if (sel == ET_THANKS_DEFAULT) {
          s_has_custom_thanks = false;
        } else if (sel == 1 && s_selected_template_has_thanks) {
          s_has_custom_thanks = true;
        } else {
          break;
        }
        start_attack();
      }
      break;
    default:
      break;
  }
}

void ui_wifi_evil_twin_stop(void) {
  if (s_is_scanning) {
    s_is_scanning = false;
    wifi_live_scan_ui_close();
  }
  cancel_template_scan();
  evil_twin_catalog_free(&s_catalog);
  s_attack_gen++;
  if (s_is_attacking) {
    s_is_stop_requested = true;
  }
  s_hotspot_active = false;
}

static void open_portal(bool is_common_portal) {
  bool has_pending_target = !is_common_portal && s_has_pending_target;
  s_is_common_portal = is_common_portal;
  ui_wifi_evil_twin_stop();

  if (has_pending_target) {
    s_has_pending_target = false;
    s_state = ET_PICK_MODE;
    s_is_captured = false;
    s_is_error = false;
    s_is_saved = false;
    s_hotspot_active = false;
    s_has_hotspot_mac = false;
    s_has_hotspot_client_count = false;
    s_preview_text[0] = '\0';
    s_use_custom = false;
    s_has_custom_thanks = false;
    s_index_page = 0;
    s_thanks_initial_sel = ET_THANKS_DEFAULT;
    s_selected_template_has_thanks = false;
    s_template_list_err = ESP_OK;
    s_status_text[0] = '\0';
    s_result_text[0] = '\0';
    build_screen();
    return;
  }

  s_state = is_common_portal ? ET_ENTER_SSID : ET_SCANNING;
  s_target_ssid[0] = '\0';
  memset(s_target_bssid, 0, sizeof(s_target_bssid));
  s_target_channel = 0;
  s_has_pending_target = false;
  s_is_captured = false;
  s_is_error = false;
  s_is_saved = false;
  s_hotspot_active = false;
  s_has_hotspot_mac = false;
  s_has_hotspot_client_count = false;
  s_preview_text[0] = '\0';
  s_use_custom = false;
  s_has_custom_thanks = false;
  s_selected_index_name[0] = '\0';
  s_selected_template_has_thanks = false;
  s_index_page = 0;
  s_thanks_initial_sel = ET_THANKS_DEFAULT;
  s_template_list_err = ESP_OK;
  s_status_text[0] = '\0';
  s_result_text[0] = '\0';
  build_screen();

  if (is_common_portal)
    return;

  s_is_scanning = true;
  if (wifi_live_scan_ui_open(SPI_WIFI_BAND_DUAL, evil_twin_scan_closed, NULL) != ESP_OK) {
    s_is_scanning = false;
    ui_async_call(evil_twin_scan_open_failed, NULL);
    return;
  }
  wifi_live_scan_ui_set_connect_action(evil_twin_ap_selected, NULL);
}

void ui_wifi_evil_twin_open(void) {
  open_portal(false);
}

void ui_wifi_common_portal_open(void) {
  open_portal(true);
}
