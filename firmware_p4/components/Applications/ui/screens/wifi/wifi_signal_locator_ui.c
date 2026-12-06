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

#include "wifi_signal_locator_ui.h"

#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"

#include "audio_i2s.h"
#include "led_control.h"
#include "mac_vendor.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_rssi_font.h"
#include "ui_theme.h"
#include "wifi_ap_inspect.h"
#include "wifi_live_scan.h"

#define LOCATOR_REFRESH_MS         200
#define LOCATOR_TICK_MS            50
#define LOCATOR_STALE_MS           3000
#define LOCATOR_US_PER_MS          1000
#define LOCATOR_MS_PER_S           1000
#define LOCATOR_MARGIN             12
#define LOCATOR_GAP                6
#define LOCATOR_LINE_H             16
#define LOCATOR_TITLE_H            22
#define LOCATOR_LIST_Y             44
#define LOCATOR_ROW_H              48
#define LOCATOR_MAX_ROWS           5
#define LOCATOR_ROW_RADIUS         8
#define LOCATOR_ROW_INSET          9
#define LOCATOR_VALUE_W            50
#define LOCATOR_MAC_TEXT_SIZE      18
#define LOCATOR_TEXT_SIZE          96
#define LOCATOR_2G_LAST_CHANNEL    14
#define LOCATOR_READING_Y          48
#define LOCATOR_READING_W          146
#define LOCATOR_READING_H          58
#define LOCATOR_VALUE_NATIVE_W     110
#define LOCATOR_VALUE_NATIVE_H     48
#define LOCATOR_UNIT_X             114
#define LOCATOR_UNIT_Y             26
#define LOCATOR_GRAPH_Y            132
#define LOCATOR_GRAPH_H            52
#define LOCATOR_GRAPH_WIDE_X       154
#define LOCATOR_GRAPH_WIDE_Y       52
#define LOCATOR_GRAPH_WIDE_H       52
#define LOCATOR_STATS_Y            114
#define LOCATOR_STATS_WIDE_Y       114
#define LOCATOR_STATUS_Y           198
#define LOCATOR_STATUS_WIDE_Y      137
#define LOCATOR_IDENTITY_Y         222
#define LOCATOR_RSSI_MIN           (-100)
#define LOCATOR_RSSI_MAX           10
#define LOCATOR_GRAPH_LINE_W       2
#define LOCATOR_GRAPH_GRID_DIVISOR 2
#define LOCATOR_GRAPH_END_DOT      4
#define LOCATOR_CUE_FAST_MS        120
#define LOCATOR_CUE_SLOW_MS        1000
#define LOCATOR_CUE_TONE_MS        40
#define LOCATOR_CUE_TTL_MS         500
#define LOCATOR_HEADER_ICON        "/assets/icons/wifi_find.bin"

typedef enum {
  WIFI_SIGNAL_LOCATOR_AP_PICK,
  WIFI_SIGNAL_LOCATOR_AP_SIGNAL,
  WIFI_SIGNAL_LOCATOR_CLIENT_PICK,
  WIFI_SIGNAL_LOCATOR_CLIENT_SIGNAL,
  WIFI_SIGNAL_LOCATOR_VIEW_COUNT
} wifi_signal_locator_view_t;

typedef struct {
  int32_t x;
  int32_t y;
  int32_t width;
  int32_t height;
} wifi_signal_locator_bounds_t;

static const char *TAG = "WIFI_SIGNAL_LOCATOR";
static lv_obj_t *s_screen, *s_body, *s_footer, *s_title, *s_subtitle;
static lv_obj_t *s_value, *s_unit, *s_status, *s_stats, *s_identity, *s_graph, *s_empty;
static lv_obj_t *s_rows[LOCATOR_MAX_ROWS], *s_row_names[LOCATOR_MAX_ROWS];
static lv_obj_t *s_row_meta[LOCATOR_MAX_ROWS], *s_row_values[LOCATOR_MAX_ROWS];
static lv_timer_t *s_timer;
static wifi_signal_locator_view_t s_view;
EXT_RAM_BSS_ATTR static wifi_ap_record_t s_records[WIFI_LIVE_SCAN_MAX_APS];
EXT_RAM_BSS_ATTR static wifi_ap_inspect_snapshot_t s_inspect;
static wifi_ap_record_t s_target;
static wifi_live_scan_status_t s_scan_status;
static uint16_t s_ap_count, s_selected_ap, s_first_row, s_visible_rows;
static uint16_t s_selected_client;
static uint8_t s_ap_mac[WIFI_AP_INSPECT_MAC_SIZE], s_client_mac[WIFI_AP_INSPECT_MAC_SIZE];
static bool s_has_ap_identity, s_has_client_identity, s_has_signal;
static bool s_owns_scan, s_owns_inspect, s_is_paused, s_pending_scan, s_scan_started;
static bool s_graph_is_stale, s_sound_enabled, s_scan_release_pending;
static uint32_t s_last_cue_ms, s_last_render_ms, s_read_at_ms;
static wifi_signal_reading_t s_reading;
static bool s_reference_enabled, s_held_valid, s_cue_active;
static int16_t s_reference_dbm, s_held_dbm;
static int8_t s_reference_direction;
static esp_err_t s_error;

static void on_input(const input_event_t *event, void *ctx);
static void refresh(lv_timer_t *timer);
static bool render_view(void);
static void render_list(void);
static void render_signal(void);
static void draw_history(lv_event_t *event);
static void on_delete(lv_event_t *event);
static void start_scan(bool resume);
static void start_observer(void);
static void select_ap(void);
static void collect_aps(void);
static void format_mac(const uint8_t *mac, char *out_text, size_t size);
static void view_error(void);
static void signal_cue(void);
static void cancel_cue(void);
static void reset_reference(void);
static uint32_t now_ms(void);

void ui_wifi_signal_locator_stop(void) {
  cancel_cue();
  if (s_timer != NULL) {
    lv_timer_delete(s_timer);
    s_timer = NULL;
  }
  if (s_owns_scan) {
    wifi_live_scan_stop();
    s_scan_release_pending = true;
  }
  if (s_owns_inspect)
    wifi_ap_inspect_stop();
  s_owns_scan = false;
  s_owns_inspect = false;
  s_pending_scan = false;
}

void ui_wifi_signal_locator_open(void) {
  ui_wifi_signal_locator_stop();
  ui_input_set_screen_handler(on_input, NULL);
  s_view = WIFI_SIGNAL_LOCATOR_AP_PICK;
  s_ap_count = s_selected_ap = s_selected_client = s_first_row = 0;
  s_has_ap_identity = s_has_client_identity = s_has_signal = false;
  s_is_paused = s_scan_started = s_sound_enabled = false;
  s_last_cue_ms = now_ms();
  s_last_render_ms = now_ms();
  s_reading = (wifi_signal_reading_t){0};
  reset_reference();
  s_scan_status = (wifi_live_scan_status_t){0};
  s_inspect = (wifi_ap_inspect_snapshot_t){0};
  s_error = ESP_OK;
  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL) {
    ESP_LOGE(TAG, "Cannot allocate locator screen");
    led_signal_error();
    return;
  }
  lv_obj_add_event_cb(s_screen, on_delete, LV_EVENT_DELETE, NULL);
  ui_chrome_header(s_screen, "SIGNAL LOCATOR", LOCATOR_HEADER_ICON);
  s_footer = ui_chrome_footer(s_screen, "BACK exit | OK target | RIGHT pause");
  s_body = lv_obj_create(s_screen);
  if (s_body == NULL || s_footer == NULL)
    goto cleanup;
  lv_obj_remove_style_all(s_body);
  lv_obj_set_pos(s_body, LOCATOR_MARGIN, UI_CHROME_HEADER_H + LOCATOR_GAP);
  lv_obj_set_size(s_body,
                  ui_screen_w() - LOCATOR_MARGIN * 2,
                  ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H - LOCATOR_GAP);
  lv_obj_remove_flag(s_body, LV_OBJ_FLAG_SCROLLABLE);
  if (!render_view())
    goto cleanup;
  s_timer = lv_timer_create(refresh, LOCATOR_TICK_MS, NULL);
  ui_input_set_screen_handler(on_input, NULL);
  ui_screen_load_owned(&s_screen, s_screen);
  if (s_timer == NULL) {
    s_error = ESP_ERR_NO_MEM;
    ESP_LOGE(TAG, "Cannot allocate locator timer");
    led_signal_error();
    view_error();
    return;
  }
  wifi_live_scan_status_t scan;
  wifi_live_scan_get_status(&scan);
  if (wifi_ap_inspect_is_busy() || (s_scan_release_pending && scan.is_running))
    s_pending_scan = true;
  else
    start_scan(false);
  refresh(NULL);
  return;

cleanup:
  ESP_LOGE(TAG, "Cannot allocate locator content");
  led_signal_error();
  view_error();
  ui_input_set_screen_handler(on_input, NULL);
  ui_screen_load_owned(&s_screen, s_screen);
}

static void on_delete(lv_event_t *event) {
  if (lv_event_get_target(event) != s_screen)
    return;
  ui_wifi_signal_locator_stop();
  s_screen = s_body = s_footer = NULL;
}

static lv_obj_t *make_panel(lv_obj_t *parent, wifi_signal_locator_bounds_t bounds) {
  lv_obj_t *obj = lv_obj_create(parent);
  if (obj == NULL)
    return NULL;
  lv_obj_remove_style_all(obj);
  lv_obj_set_pos(obj, bounds.x, bounds.y);
  lv_obj_set_size(obj, bounds.width, bounds.height);
  lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  return obj;
}

static lv_obj_t *make_label(lv_obj_t *parent,
                            wifi_signal_locator_bounds_t bounds,
                            const lv_font_t *font,
                            bool secondary) {
  lv_obj_t *obj = lv_label_create(parent);
  if (obj == NULL)
    return NULL;
  lv_obj_set_pos(obj, bounds.x, bounds.y);
  lv_obj_set_size(obj, bounds.width, bounds.height);
  lv_obj_set_style_text_font(obj, font, 0);
  lv_obj_set_style_text_color(
      obj, secondary ? current_theme.text_secondary : current_theme.text_main, 0);
  lv_label_set_long_mode(obj, LV_LABEL_LONG_DOT);
  lv_label_set_text(obj, "");
  return obj;
}

static bool render_view(void) {
  lv_obj_clean(s_body);
  s_title = s_subtitle = s_value = s_unit = s_status = s_stats = s_identity = s_graph = s_empty =
      NULL;
  memset(s_rows, 0, sizeof(s_rows));
  memset(s_row_names, 0, sizeof(s_row_names));
  memset(s_row_meta, 0, sizeof(s_row_meta));
  memset(s_row_values, 0, sizeof(s_row_values));
  int32_t width = ui_screen_w() - LOCATOR_MARGIN * 2;
  int32_t height = ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H - LOCATOR_GAP;
  bool is_picker =
      s_view == WIFI_SIGNAL_LOCATOR_AP_PICK || s_view == WIFI_SIGNAL_LOCATOR_CLIENT_PICK;
  bool is_wide = ui_screen_w() > ui_screen_h();
  s_title = make_label(s_body,
                       (wifi_signal_locator_bounds_t){0, 0, width, LOCATOR_TITLE_H},
                       &lv_font_montserrat_16,
                       false);
  s_subtitle = make_label(s_body,
                          (wifi_signal_locator_bounds_t){0, LOCATOR_TITLE_H, width, LOCATOR_LINE_H},
                          &lv_font_montserrat_12,
                          true);
  if (s_title == NULL || s_subtitle == NULL)
    return false;
  if (is_picker) {
    s_visible_rows = LV_MIN(LOCATOR_MAX_ROWS, (height - LOCATOR_LIST_Y) / LOCATOR_ROW_H);
    for (uint16_t i = 0; i < s_visible_rows; ++i) {
      s_rows[i] = make_panel(
          s_body,
          (wifi_signal_locator_bounds_t){
              0, LOCATOR_LIST_Y + i * LOCATOR_ROW_H, width, LOCATOR_ROW_H - LOCATOR_GAP});
      if (s_rows[i] == NULL)
        return false;
      lv_obj_set_style_radius(s_rows[i], LOCATOR_ROW_RADIUS, 0);
      lv_obj_set_style_bg_opa(s_rows[i], LV_OPA_COVER, 0);
      s_row_names[i] =
          make_label(s_rows[i],
                     (wifi_signal_locator_bounds_t){LOCATOR_ROW_INSET,
                                                    1,
                                                    width - LOCATOR_ROW_INSET * 2 - LOCATOR_VALUE_W,
                                                    LOCATOR_LINE_H},
                     &lv_font_montserrat_14,
                     false);
      s_row_meta[i] = make_label(
          s_rows[i],
          (wifi_signal_locator_bounds_t){
              LOCATOR_ROW_INSET, LOCATOR_LINE_H + 1, width - LOCATOR_ROW_INSET * 2, LOCATOR_LINE_H},
          &lv_font_montserrat_12,
          true);
      s_row_values[i] = make_label(
          s_rows[i],
          (wifi_signal_locator_bounds_t){
              width - LOCATOR_VALUE_W - LOCATOR_ROW_INSET, 1, LOCATOR_VALUE_W, LOCATOR_LINE_H},
          &lv_font_montserrat_14,
          false);
      if (s_row_names[i] == NULL || s_row_meta[i] == NULL || s_row_values[i] == NULL)
        return false;
      lv_obj_set_style_text_align(s_row_values[i], LV_TEXT_ALIGN_RIGHT, 0);
    }
    s_empty = make_label(s_body,
                         (wifi_signal_locator_bounds_t){0, height / 2, width, LOCATOR_LINE_H * 3},
                         &lv_font_montserrat_14,
                         true);
    if (s_empty == NULL)
      return false;
    lv_obj_set_style_text_align(s_empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_empty, LV_LABEL_LONG_WRAP);
    render_list();
    return true;
  }
  lv_obj_t *reading = make_panel(
      s_body,
      (wifi_signal_locator_bounds_t){0, LOCATOR_READING_Y, LOCATOR_READING_W, LOCATOR_READING_H});
  if (reading == NULL)
    return false;
  s_value = make_label(
      reading,
      (wifi_signal_locator_bounds_t){0, 0, LOCATOR_VALUE_NATIVE_W, LOCATOR_VALUE_NATIVE_H},
      &ui_rssi_digits_48,
      false);
  s_unit = make_label(
      reading,
      (wifi_signal_locator_bounds_t){
          LOCATOR_UNIT_X, LOCATOR_UNIT_Y, LOCATOR_READING_W - LOCATOR_UNIT_X, LOCATOR_LINE_H},
      &lv_font_montserrat_12,
      true);
  if (s_value == NULL || s_unit == NULL)
    return false;
  lv_label_set_text(s_unit, "dBm");
  s_graph =
      make_panel(s_body,
                 (wifi_signal_locator_bounds_t){is_wide ? LOCATOR_GRAPH_WIDE_X : 0,
                                                is_wide ? LOCATOR_GRAPH_WIDE_Y : LOCATOR_GRAPH_Y,
                                                is_wide ? width - LOCATOR_GRAPH_WIDE_X : width,
                                                is_wide ? LOCATOR_GRAPH_WIDE_H : LOCATOR_GRAPH_H});
  if (s_graph == NULL)
    return false;
  lv_obj_add_event_cb(s_graph, draw_history, LV_EVENT_DRAW_MAIN, NULL);
  s_stats =
      make_label(s_body,
                 (wifi_signal_locator_bounds_t){
                     0, is_wide ? LOCATOR_STATS_WIDE_Y : LOCATOR_STATS_Y, width, LOCATOR_LINE_H},
                 &lv_font_montserrat_12,
                 true);
  s_status =
      make_label(s_body,
                 (wifi_signal_locator_bounds_t){
                     0, is_wide ? LOCATOR_STATUS_WIDE_Y : LOCATOR_STATUS_Y, width, LOCATOR_LINE_H},
                 &lv_font_montserrat_12,
                 false);
  s_identity =
      make_label(s_body,
                 (wifi_signal_locator_bounds_t){
                     0, is_wide ? LOCATOR_TITLE_H : LOCATOR_IDENTITY_Y, width, LOCATOR_LINE_H},
                 &lv_font_montserrat_12,
                 true);
  if (s_stats == NULL || s_status == NULL || s_identity == NULL)
    return false;
  render_signal();
  return true;
}

static void view_error(void) {
  ui_wifi_signal_locator_stop();
  s_view = WIFI_SIGNAL_LOCATOR_AP_PICK;
  s_error = ESP_ERR_NO_MEM;
  if (s_body != NULL)
    lv_obj_clean(s_body);
  s_title = s_subtitle = s_value = s_unit = s_status = s_stats = s_identity = s_graph = s_empty =
      NULL;
  memset(s_rows, 0, sizeof(s_rows));
  memset(s_row_names, 0, sizeof(s_row_names));
  memset(s_row_meta, 0, sizeof(s_row_meta));
  memset(s_row_values, 0, sizeof(s_row_values));
  s_ap_count = s_visible_rows = 0;
  lv_obj_t *message =
      make_label(s_screen,
                 (wifi_signal_locator_bounds_t){LOCATOR_MARGIN,
                                                UI_CHROME_HEADER_H + LOCATOR_READING_Y,
                                                ui_screen_w() - LOCATOR_MARGIN * 2,
                                                LOCATOR_LINE_H * 3},
                 &lv_font_montserrat_14,
                 true);
  if (message != NULL) {
    lv_label_set_text(message, "Cannot open locator\nBACK to return");
    lv_label_set_long_mode(message, LV_LABEL_LONG_WRAP);
  }
  if (s_footer != NULL)
    ui_chrome_footer_set_text(s_footer, "BACK exit");
}

static void format_mac(const uint8_t *mac, char *out_text, size_t size) {
  snprintf(out_text,
           size,
           "%02X:%02X:%02X:%02X:%02X:%02X",
           mac[0],
           mac[1],
           mac[2],
           mac[3],
           mac[4],
           mac[5]);
}

static uint32_t now_ms(void) {
  return (uint32_t)(esp_timer_get_time() / LOCATOR_US_PER_MS);
}

static void show(lv_obj_t *obj, bool is_visible) {
  if (is_visible)
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
  else
    lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static void collect_aps(void) {
  uint16_t count = 0;
  for (uint16_t i = 0; i < s_scan_status.count && i < WIFI_LIVE_SCAN_MAX_APS; ++i) {
    if (wifi_live_scan_get_record(i, &s_records[count]) != ESP_OK)
      continue;
    if (s_has_ap_identity && memcmp(s_ap_mac, s_records[count].bssid, sizeof(s_ap_mac)) == 0)
      s_selected_ap = count;
    ++count;
  }
  s_ap_count = count;
  if (s_ap_count > 0) {
    s_selected_ap = LV_MIN(s_selected_ap, s_ap_count - 1);
    memcpy(s_ap_mac, s_records[s_selected_ap].bssid, sizeof(s_ap_mac));
    s_has_ap_identity = true;
  }
}

static void render_list(void) {
  bool is_clients = s_view == WIFI_SIGNAL_LOCATOR_CLIENT_PICK;
  uint16_t count = is_clients ? s_inspect.client_count : s_ap_count;
  count = LV_MIN(count, is_clients ? WIFI_AP_INSPECT_CLIENTS : WIFI_LIVE_SCAN_MAX_APS);
  if (is_clients && s_has_client_identity) {
    for (uint16_t i = 0; i < count; ++i) {
      if (memcmp(s_client_mac, s_inspect.clients[i].mac, sizeof(s_client_mac)) == 0) {
        s_selected_client = i;
        break;
      }
    }
  }
  uint16_t selected = is_clients ? s_selected_client : s_selected_ap;
  if (count > 0)
    selected = LV_MIN(selected, count - 1);
  if (is_clients)
    s_selected_client = selected;
  if (selected < s_first_row)
    s_first_row = selected;
  if (selected >= s_first_row + s_visible_rows)
    s_first_row = selected - s_visible_rows + 1;
  bool has_error =
      s_error != ESP_OK || (is_clients ? s_inspect.error != ESP_OK : s_scan_status.error != ESP_OK);
  lv_label_set_text(s_title, is_clients ? "Observed clients" : "Choose a network");
  if (is_clients) {
    lv_label_set_text_fmt(
        s_subtitle, "%u seen  /  CH %u  /  traffic only", count, s_target.primary);
    ui_chrome_footer_set_text(s_footer, "BACK AP | OK track");
  } else {
    const char *state = has_error                                     ? "Scan error"
                        : s_pending_scan || wifi_ap_inspect_is_busy() ? "Releasing radio"
                        : s_is_paused ? (s_scan_status.is_running ? "Pausing" : "Paused")
                        : s_scan_status.is_running ? "Scanning"
                                                   : "Scan stopped";
    lv_label_set_text_fmt(s_subtitle, "%s  /  %u networks", state, count);
    ui_chrome_footer_set_text(s_footer,
                              has_error     ? "BACK exit | OK target | RIGHT retry"
                              : s_is_paused ? "BACK exit | OK target | RIGHT scan"
                                            : "BACK exit | OK target | RIGHT pause");
  }
  show(s_empty, count == 0);
  if (count == 0) {
    lv_label_set_text(s_empty,
                      has_error    ? "Radio unavailable\nBACK to return"
                      : is_clients ? "Waiting for client traffic\nQuiet devices may be absent"
                                   : "Listening for networks...");
  }
  for (uint16_t i = 0; i < s_visible_rows; ++i) {
    uint16_t index = s_first_row + i;
    show(s_rows[i], index < count);
    if (index >= count)
      continue;
    bool is_selected = index == selected;
    lv_obj_set_style_bg_color(
        s_rows[i], is_selected ? current_theme.bg_item_top : current_theme.screen_base, 0);
    lv_obj_set_style_border_color(s_rows[i], current_theme.border_accent, 0);
    lv_obj_set_style_border_width(s_rows[i], is_selected ? 1 : 0, 0);
    lv_obj_set_style_text_color(s_row_names[i], current_theme.text_main, 0);
    if (is_clients) {
      const wifi_ap_inspect_client_t *client = &s_inspect.clients[index];
      char mac[LOCATOR_MAC_TEXT_SIZE];
      format_mac(client->mac, mac, sizeof(mac));
      const char *vendor = mac_vendor_get_name(client->mac);
      lv_label_set_text(s_row_names[i], vendor[0] != '\0' ? vendor : "Unknown vendor");
      lv_label_set_text(s_row_meta[i], mac);
      bool is_fresh = client->has_rssi && s_inspect.is_monitoring && !has_error &&
                      now_ms() - client->signal.last_seen_ms < LOCATOR_STALE_MS;
      if (is_fresh)
        lv_label_set_text_fmt(s_row_values[i], "%d", client->rssi);
      else
        lv_label_set_text(s_row_values[i], "--");
      if (is_selected) {
        memcpy(s_client_mac, client->mac, sizeof(s_client_mac));
        s_has_client_identity = true;
      }
    } else {
      const wifi_ap_record_t *ap = &s_records[index];
      lv_label_set_text(s_row_names[i],
                        ap->ssid[0] != '\0' ? (const char *)ap->ssid : "Hidden network");
      lv_label_set_text_fmt(s_row_meta[i],
                            "CH %u  /  %s GHz  /  %02X:%02X:%02X",
                            ap->primary,
                            ap->primary <= LOCATOR_2G_LAST_CHANNEL ? "2.4" : "5",
                            ap->bssid[3],
                            ap->bssid[4],
                            ap->bssid[5]);
      lv_label_set_text_fmt(s_row_values[i], "%d", ap->rssi);
    }
  }
}

static void render_signal(void) {
  bool is_client = s_view == WIFI_SIGNAL_LOCATOR_CLIENT_SIGNAL;
  const uint8_t *mac = is_client ? s_client_mac : s_target.bssid;
  (void)wifi_ap_inspect_signal_read(mac, &s_reading);
  s_read_at_ms = now_ms();
  s_has_signal = s_reading.sample_count > 0;
  int16_t rssi = s_reading.rssi;
  uint32_t age = s_reading.age_ms;
  bool has_error = s_error != ESP_OK || s_inspect.error != ESP_OK;
  s_graph_is_stale = !s_reading.valid || !s_inspect.is_monitoring || has_error;
  char mac_text[LOCATOR_MAC_TEXT_SIZE];
  format_mac(mac, mac_text, sizeof(mac_text));
  const char *vendor = mac_vendor_get_name(mac);
  bool is_wide = ui_screen_w() > ui_screen_h();
  lv_label_set_text(s_title,
                    is_client                  ? mac_text
                    : s_target.ssid[0] != '\0' ? (const char *)s_target.ssid
                                               : "Hidden network");
  lv_label_set_text_fmt(
      s_subtitle, "CH %u  /  %s  /  median", s_target.primary, is_client ? "Client TX" : "Beacons");
  show(s_subtitle, !is_wide);
  lv_label_set_text_fmt(s_identity,
                        "%s  /  %s",
                        is_client ? "Vendor hint" : mac_text,
                        vendor[0] != '\0' ? vendor : "Unknown vendor");
  if (!s_graph_is_stale)
    lv_label_set_text_fmt(s_value, "%d", rssi);
  else
    lv_label_set_text(s_value, "--");
  lv_obj_set_style_text_color(
      s_value, s_graph_is_stale ? current_theme.text_secondary : current_theme.text_main, 0);
  if (s_reference_enabled && !s_graph_is_stale) {
    lv_label_set_text_fmt(
        s_stats, "Ref %d dBm  /  %+d dB", s_reference_dbm, rssi - s_reference_dbm);
  } else if (s_has_signal) {
    lv_label_set_text_fmt(s_stats,
                          "Raw %d  /  age %lu %s",
                          s_reading.raw_rssi,
                          (unsigned long)(age < LOCATOR_MS_PER_S ? age : age / LOCATOR_MS_PER_S),
                          age < LOCATOR_MS_PER_S ? "ms" : "s");
  } else
    lv_label_set_text(s_stats, "No measured samples yet");
  if (has_error)
    lv_label_set_text(s_status, "Radio error  /  OK to retry");
  else if (s_inspect.is_busy && !s_inspect.is_monitoring)
    lv_label_set_text(s_status, "Starting passive observation...");
  else if (!s_inspect.is_monitoring)
    lv_label_set_text(s_status, "Observer stopped  /  OK to retry");
  else if (!s_has_signal)
    lv_label_set_text(s_status,
                      is_client ? "Waiting for this client's TX" : "Waiting for AP beacons");
  else if (s_graph_is_stale)
    lv_label_set_text_fmt(s_status, "No recent TX  /  last %d dBm", rssi);
  else if (s_reference_enabled) {
    int delta = rssi - s_reference_dbm;
    // A small deadband prevents the direction label from flickering on noise.
    if (delta >= 4)
      s_reference_direction = 1;
    else if (delta <= -4)
      s_reference_direction = -1;
    else if (delta >= -2 && delta <= 2)
      s_reference_direction = 0;
    lv_label_set_text(s_status,
                      s_reference_direction > 0   ? "Stronger  /  fine sound scale"
                      : s_reference_direction < 0 ? "Weaker  /  fine sound scale"
                                                  : "Stable  /  fine sound scale");
  } else
    lv_label_set_text(s_status,
                      s_reading.stable ? "LEFT set reference" : "Hold position for reference");
  const char *hint = has_error || !s_inspect.is_busy ? "BACK targets | OK retry"
                     : is_client       ? (s_sound_enabled ? "BACK clients | LEFT ref | RIGHT mute"
                                                          : "BACK clients | LEFT ref | RIGHT sound")
                     : s_sound_enabled ? "BACK APs | LEFT ref | OK clients | RIGHT mute"
                                       : "BACK APs | LEFT ref | OK clients | RIGHT sound";
  ui_chrome_footer_set_text(s_footer, hint);
  if (s_graph_is_stale)
    cancel_cue();
  lv_obj_invalidate(s_graph);
}

static int32_t graph_y(int8_t rssi, int32_t height) {
  int32_t bounded = LV_CLAMP(LOCATOR_RSSI_MIN, rssi, LOCATOR_RSSI_MAX);
  return (LOCATOR_RSSI_MAX - bounded) * (height - 1) / (LOCATOR_RSSI_MAX - LOCATOR_RSSI_MIN);
}

static void draw_history(lv_event_t *event) {
  lv_layer_t *layer = lv_event_get_layer(event);
  lv_area_t bounds;
  lv_obj_get_content_coords(lv_event_get_target(event), &bounds);
  int32_t width = lv_area_get_width(&bounds);
  int32_t height = lv_area_get_height(&bounds);
  if (width <= 1 || height <= 1)
    return;
  lv_draw_line_dsc_t line;
  lv_draw_line_dsc_init(&line);
  line.color = current_theme.border_inactive;
  line.width = 1;
  line.opa = LV_OPA_40;
  for (uint8_t i = 0; i <= LOCATOR_GRAPH_GRID_DIVISOR; ++i) {
    int32_t y = bounds.y1 + i * (height - 1) / LOCATOR_GRAPH_GRID_DIVISOR;
    line.p1 = (lv_point_precise_t){bounds.x1, y};
    line.p2 = (lv_point_precise_t){bounds.x2, y};
    lv_draw_line(layer, &line);
  }
  if (!s_has_signal)
    return;
  lv_point_precise_t points[WIFI_SIGNAL_HISTORY_COUNT];
  for (uint8_t i = 0; i < WIFI_SIGNAL_HISTORY_COUNT; ++i) {
    points[i].x = bounds.x1 + i * (width - 1) / (WIFI_SIGNAL_HISTORY_COUNT - 1);
    points[i].y = bounds.y1 + graph_y(s_reading.history[i], height);
  }
  lv_draw_triangle_dsc_t fill;
  lv_draw_triangle_dsc_init(&fill);
  fill.color = current_theme.border_accent;
  fill.opa = s_graph_is_stale ? LV_OPA_10 : LV_OPA_30;
  line.color = s_graph_is_stale ? current_theme.text_secondary : current_theme.border_accent;
  line.opa = s_graph_is_stale ? LV_OPA_50 : LV_OPA_COVER;
  line.width = LOCATOR_GRAPH_LINE_W;
  for (uint8_t i = 1; i < WIFI_SIGNAL_HISTORY_COUNT; ++i) {
    if (!s_reading.history_valid[i - 1] || !s_reading.history_valid[i])
      continue;
    fill.p[0] = points[i - 1];
    fill.p[1] = points[i];
    fill.p[2] = (lv_point_precise_t){points[i].x, bounds.y2};
    lv_draw_triangle(layer, &fill);
    fill.p[1] = fill.p[2];
    fill.p[2] = (lv_point_precise_t){points[i - 1].x, bounds.y2};
    lv_draw_triangle(layer, &fill);
    line.p1 = points[i - 1];
    line.p2 = points[i];
    lv_draw_line(layer, &line);
  }
  int last = WIFI_SIGNAL_HISTORY_COUNT - 1;
  while (last >= 0 && !s_reading.history_valid[last])
    --last;
  if (last < 0)
    return;
  int32_t dot_x = points[last].x, dot_y = points[last].y;
  lv_area_t dot = {LV_MAX(bounds.x1, dot_x - LOCATOR_GRAPH_END_DOT + 1),
                   LV_MAX(bounds.y1, dot_y - LOCATOR_GRAPH_END_DOT / 2),
                   dot_x,
                   LV_MIN(bounds.y2, dot_y + LOCATOR_GRAPH_END_DOT / 2)};
  lv_draw_rect_dsc_t marker;
  lv_draw_rect_dsc_init(&marker);
  marker.bg_color = line.color;
  marker.bg_opa = line.opa;
  marker.radius = LOCATOR_GRAPH_END_DOT;
  lv_draw_rect(layer, &marker, &dot);
}

static void cancel_cue(void) {
  audio_i2s_locator_cancel();
  s_cue_active = false;
}

static void reset_reference(void) {
  cancel_cue();
  s_reference_enabled = s_held_valid = false;
  s_reference_direction = 0;
}

static void signal_cue(void) {
  bool is_signal =
      s_view == WIFI_SIGNAL_LOCATOR_AP_SIGNAL || s_view == WIFI_SIGNAL_LOCATOR_CLIENT_SIGNAL;
  uint32_t elapsed = now_ms() - s_read_at_ms;
  bool fresh = s_reading.valid && elapsed < LOCATOR_STALE_MS &&
               s_reading.age_ms < LOCATOR_STALE_MS - elapsed;
  if (!is_signal || !s_sound_enabled || !fresh || s_graph_is_stale || !s_inspect.is_monitoring ||
      !s_owns_inspect) {
    if (s_cue_active)
      cancel_cue();
    return;
  }
  uint16_t level = wifi_signal_cue_level(
      &s_reading, s_reference_enabled, s_reference_dbm, &s_held_dbm, &s_held_valid);
  uint32_t interval = LOCATOR_CUE_SLOW_MS - level * (LOCATOR_CUE_SLOW_MS - LOCATOR_CUE_FAST_MS) /
                                                WIFI_SIGNAL_CUE_LEVEL_MAX;
  if (now_ms() - s_last_cue_ms < interval)
    return;
  uint16_t hz = 900 + level * 1500 / WIFI_SIGNAL_CUE_LEVEL_MAX;
  // A startup delay must not carry a cue past the actual sample's expiry.
  uint32_t remaining_ms = LOCATOR_STALE_MS - s_reading.age_ms - elapsed;
  uint32_t ttl_ms = LV_MIN(LOCATOR_CUE_TTL_MS, remaining_ms);
  if (audio_i2s_locator_cue(hz, LOCATOR_CUE_TONE_MS, ttl_ms)) {
    s_last_cue_ms = now_ms();
    s_cue_active = true;
  }
}

static void start_scan(bool resume) {
  if (s_timer == NULL || wifi_ap_inspect_is_busy())
    return;
  s_error = resume ? wifi_live_scan_resume() : wifi_live_scan_start(SPI_WIFI_BAND_DUAL);
  s_owns_scan = s_error == ESP_OK;
  if (s_owns_scan)
    s_scan_release_pending = false;
  s_scan_started = s_scan_started || s_owns_scan;
  s_is_paused = !s_owns_scan;
  if (s_error != ESP_OK) {
    ESP_LOGE(TAG, "Cannot start discovery: %s", esp_err_to_name(s_error));
    led_signal_error();
  }
}

static void start_observer(void) {
  reset_reference();
  s_reading = (wifi_signal_reading_t){0};
  if (s_timer == NULL || wifi_ap_inspect_is_busy())
    return;
  if (s_owns_scan)
    wifi_live_scan_stop();
  s_is_paused = true;
  s_error = wifi_ap_inspect_start(&s_target);
  s_owns_inspect = s_error == ESP_OK;
  s_inspect =
      (wifi_ap_inspect_snapshot_t){.ap = s_target, .error = s_error, .is_busy = s_owns_inspect};
  s_has_signal = false;
  if (s_error != ESP_OK) {
    ESP_LOGE(TAG, "Cannot start observer: %s", esp_err_to_name(s_error));
    led_signal_error();
  }
}

static void select_ap(void) {
  if (s_ap_count == 0 || s_selected_ap >= s_ap_count || wifi_ap_inspect_is_busy() ||
      s_timer == NULL)
    return;
  s_target = s_records[s_selected_ap];
  s_has_client_identity = false;
  s_selected_client = s_first_row = 0;
  start_observer();
  s_view = WIFI_SIGNAL_LOCATOR_AP_SIGNAL;
  if (!render_view())
    view_error();
  ui_feedback(UI_FB_SELECT);
}

static void refresh(lv_timer_t *timer) {
  if (s_screen == NULL || s_timer == NULL)
    return;
  if (timer != NULL && now_ms() - s_last_render_ms < LOCATOR_REFRESH_MS) {
    signal_cue();
    return;
  }
  s_last_render_ms = now_ms();
  if (s_view == WIFI_SIGNAL_LOCATOR_AP_PICK) {
    if (s_pending_scan) {
      wifi_live_scan_status_t draining;
      wifi_live_scan_get_status(&draining);
      if (!wifi_ap_inspect_is_busy() && !draining.is_running) {
        s_scan_release_pending = false;
        s_pending_scan = false;
        start_scan(false);
      }
    }
    if (s_scan_started) {
      wifi_live_scan_get_status(&s_scan_status);
      collect_aps();
    }
    render_list();
  } else {
    if (s_owns_inspect)
      wifi_ap_inspect_snapshot(&s_inspect);
    if (s_view == WIFI_SIGNAL_LOCATOR_CLIENT_PICK)
      render_list();
    else {
      render_signal();
      signal_cue();
    }
  }
}

static void on_input(const input_event_t *event, void *ctx) {
  (void)ctx;
  bool is_press = event->action == INPUT_ACTION_PRESS;
  bool is_navigation = is_press || event->action == INPUT_ACTION_REPEAT;
  if (!is_navigation)
    return;
  if (s_screen == NULL) {
    if (is_press && event->button == INPUT_BTN_BACK)
      ui_switch_screen(SCREEN_WIFI_MENU);
    return;
  }
  if (event->button == INPUT_BTN_BACK && is_press) {
    reset_reference();
    if (s_view == WIFI_SIGNAL_LOCATOR_AP_PICK) {
      ui_switch_screen(SCREEN_WIFI_MENU);
      return;
    }
    if (s_view == WIFI_SIGNAL_LOCATOR_AP_SIGNAL) {
      if (s_owns_inspect)
        wifi_ap_inspect_stop();
      s_owns_inspect = false;
      s_view = WIFI_SIGNAL_LOCATOR_AP_PICK;
    } else if (s_view == WIFI_SIGNAL_LOCATOR_CLIENT_SIGNAL)
      s_view = WIFI_SIGNAL_LOCATOR_CLIENT_PICK;
    else
      s_view = WIFI_SIGNAL_LOCATOR_AP_SIGNAL;
    s_first_row = 0;
    if (!render_view())
      view_error();
    return;
  }
  if (s_timer == NULL)
    return;
  bool is_picker =
      s_view == WIFI_SIGNAL_LOCATOR_AP_PICK || s_view == WIFI_SIGNAL_LOCATOR_CLIENT_PICK;
  if (is_picker && (event->button == INPUT_BTN_UP || event->button == INPUT_BTN_DOWN)) {
    uint16_t count = s_view == WIFI_SIGNAL_LOCATOR_AP_PICK
                         ? s_ap_count
                         : LV_MIN(s_inspect.client_count, WIFI_AP_INSPECT_CLIENTS);
    uint16_t *selected =
        s_view == WIFI_SIGNAL_LOCATOR_AP_PICK ? &s_selected_ap : &s_selected_client;
    if (count == 0)
      return;
    if (event->button == INPUT_BTN_DOWN && *selected + 1 < count)
      ++*selected;
    else if (event->button == INPUT_BTN_UP && *selected > 0)
      --*selected;
    if (s_view == WIFI_SIGNAL_LOCATOR_AP_PICK)
      memcpy(s_ap_mac, s_records[*selected].bssid, sizeof(s_ap_mac));
    else {
      memcpy(s_client_mac, s_inspect.clients[*selected].mac, sizeof(s_client_mac));
      s_has_client_identity = true;
    }
    render_list();
    return;
  }
  if (!is_press)
    return;
  if (event->button == INPUT_BTN_RIGHT && s_view == WIFI_SIGNAL_LOCATOR_AP_PICK) {
    if (wifi_ap_inspect_is_busy() || s_pending_scan || s_timer == NULL)
      return;
    if (s_scan_status.is_running) {
      if (s_owns_scan)
        wifi_live_scan_stop();
      s_is_paused = true;
    } else
      start_scan(s_scan_started);
    refresh(NULL);
  } else if (event->button == INPUT_BTN_LEFT && !is_picker) {
    render_signal();
    if (s_reference_enabled)
      reset_reference();
    else if (!s_graph_is_stale && s_reading.stable) {
      cancel_cue();
      s_reference_dbm = s_reading.rssi;
      s_reference_enabled = true;
      s_held_valid = false;
      s_reference_direction = 0;
    }
    render_signal();
  } else if (event->button == INPUT_BTN_RIGHT && !is_picker) {
    cancel_cue();
    s_sound_enabled = !s_sound_enabled;
    s_last_cue_ms = now_ms();
    render_signal();
  } else if (event->button == INPUT_BTN_OK) {
    if (s_view == WIFI_SIGNAL_LOCATOR_AP_PICK)
      select_ap();
    else if (s_view == WIFI_SIGNAL_LOCATOR_CLIENT_PICK) {
      if (s_inspect.client_count == 0 || !s_has_client_identity)
        return;
      reset_reference();
      s_view = WIFI_SIGNAL_LOCATOR_CLIENT_SIGNAL;
      if (!render_view())
        view_error();
    } else if (s_error != ESP_OK || s_inspect.error != ESP_OK || !s_inspect.is_busy) {
      start_observer();
      render_signal();
    } else if (s_view == WIFI_SIGNAL_LOCATOR_AP_SIGNAL) {
      reset_reference();
      s_view = WIFI_SIGNAL_LOCATOR_CLIENT_PICK;
      s_first_row = 0;
      if (!render_view())
        view_error();
    }
  }
}
