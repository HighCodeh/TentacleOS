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

#include "wifi_live_scan_ui.h"
#include "wifi_ap_inspect.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "ui_manager.h"
#include "ui_chrome.h"
#include "ui_theme.h"
#include "ui_metrics.h"
#include "control_skin_ui.h"
#include "ui_scroll.h"

#define LIVE_REFRESH_MS         200
#define LIVE_MAX_ROWS           5
#define LIVE_MARGIN             8
#define LIVE_SUMMARY_H          38
#define LIVE_ROW_H              43
#define LIVE_ROW_GAP            3
#define LIVE_US_PER_MS          1000
#define LIVE_MS_PER_S           1000
#define LIVE_RSSI_FLOOR         -100
#define LIVE_RSSI_CEILING       -40
#define LIVE_BAR_COUNT          4
#define LIVE_STALE_MS           60000
#define LIVE_FILTER_COUNT       5
#define LIVE_SORT_COUNT         3
#define LIVE_OPTION_COUNT       2
#define LIVE_2G_LAST_CHANNEL    14
#define LIVE_RADIUS             8
#define LIVE_SCROLL_MIN_H       12
#define LIVE_LINE_H             16
#define LIVE_RSSI_STRONG        -55
#define LIVE_RSSI_GOOD          -67
#define LIVE_RSSI_FAIR          -75
#define LIVE_LIGHT_THRESHOLD    384
#define LIVE_COLOR_STRONG       0x58DB94
#define LIVE_COLOR_GOOD         0x59CBE8
#define LIVE_COLOR_FAIR         0xFFC765
#define LIVE_COLOR_WEAK         0xFF7778
#define LIVE_COLOR_STRONG_LIGHT 0x14733F
#define LIVE_COLOR_GOOD_LIGHT   0x086A88
#define LIVE_COLOR_FAIR_LIGHT   0x956000
#define LIVE_COLOR_WEAK_LIGHT   0xB3261E
#define LIVE_DETAIL_CARD_Y      44
#define LIVE_DETAIL_CARD_H      70
#define LIVE_HISTORY_Y          142
#define LIVE_HISTORY_H          26
#define LIVE_HISTORY_GAP        2
#define LIVE_2G_BASE_MHZ        2407
#define LIVE_2G_CH14_MHZ        2484
#define LIVE_5G_BASE_MHZ        5000
#define LIVE_CHANNEL_STEP_MHZ   5

#define AP_ACTION_COUNT  4
#define AP_ACTION_H      38
#define AP_DASHBOARD_H   60
#define AP_DASHBOARD_GAP 6
#define AP_ACTION_H_WIDE 34

typedef enum {
  AP_VIEW_NONE,
  AP_VIEW_ACTIONS,
  AP_VIEW_SIGNAL,
  AP_VIEW_CLIENTS,
  AP_VIEW_SAVED,
  AP_VIEW_DETAILS
} ap_view_t;
static ap_view_t s_ap_view;
static uint8_t s_ap_action, s_client_first;
static bool s_owns_inspect, s_inspect_paused;
static bool s_is_clients_browser;
static esp_err_t s_inspect_error;
static wifi_ap_record_t s_target;
static wifi_live_scan_observation_t s_target_stats;
EXT_RAM_BSS_ATTR static wifi_ap_inspect_snapshot_t s_inspect;
static lv_obj_t *s_ap_panel, *s_ap_rows[LIVE_MAX_ROWS], *s_ap_titles[LIVE_MAX_ROWS];
static lv_obj_t *s_ap_captions[LIVE_MAX_ROWS], *s_ap_icons[LIVE_MAX_ROWS];
static lv_obj_t *s_ap_message, *s_ap_hint;
static lv_obj_t *s_profile, *s_profile_text, *s_profile_radio, *s_profile_identity;
static lv_obj_t *s_ap_signal_card, *s_ap_radio_card, *s_ap_signal, *s_ap_quality, *s_ap_channel,
    *s_ap_auth;
static const char *const AP_ACTIONS[] = {
    "Signal monitor", "Observed clients", "Save network", "Network details"};
static const char *const AP_CAPTIONS[] = {
    "Live signal", "Seen in traffic", "Details to microSD", "Security / WPS / radio"};

static const char *TAG = "WIFI_LIVE_UI";
static const char *const FILTER_NAMES[] = {"All networks", "Open", "Protected", "2.4 GHz", "5 GHz"};
static const char *const SORT_NAMES[] = {"Signal", "Name", "Channel"};
static lv_obj_t *s_screen, *s_summary, *s_state, *s_pause, *s_list, *s_empty;
static lv_obj_t *s_rows[LIVE_MAX_ROWS], *s_names[LIVE_MAX_ROWS], *s_meta[LIVE_MAX_ROWS];
static lv_obj_t *s_rssi[LIVE_MAX_ROWS], *s_bars[LIVE_MAX_ROWS][LIVE_BAR_COUNT];
static lv_obj_t *s_detail, *s_detail_name, *s_detail_mac, *s_detail_signal, *s_detail_stats;
static lv_obj_t *s_detail_info, *s_detail_seen, *s_scroll;
static lv_obj_t *s_signal_card, *s_radio_card, *s_quality, *s_security, *s_frequency;
static lv_obj_t *s_history, *s_history_bars[WIFI_LIVE_SCAN_HISTORY_COUNT];
static lv_obj_t *s_options, *s_option_rows[LIVE_OPTION_COUNT], *s_option_values[LIVE_OPTION_COUNT];
static control_skin_action_t s_actions[CONTROL_SKIN_FOOTER_ACTIONS];
static lv_timer_t *s_timer;
static wifi_live_scan_ui_done_cb_t s_done_cb;
static void *s_ctx;
static wifi_live_scan_ui_connect_cb_t s_connect_cb;
static void *s_connect_ctx;
static bool s_connect_pending, s_is_connecting;
static wifi_ap_record_t s_connect_target;
EXT_RAM_BSS_ATTR static wifi_ap_record_t s_records[WIFI_LIVE_SCAN_MAX_APS];
EXT_RAM_BSS_ATTR static wifi_live_scan_observation_t s_stats[WIFI_LIVE_SCAN_MAX_APS];
EXT_RAM_BSS_ATTR static uint16_t s_order[WIFI_LIVE_SCAN_MAX_APS];
static uint16_t s_count, s_visible, s_selected, s_first;
static uint8_t s_filter, s_sort, s_option;
static uint8_t s_identity[6];
static bool s_has_identity, s_is_detail, s_is_options, s_pause_requested, s_finish_requested;
static uint32_t s_limit_ms, s_elapsed_ms, s_tick;
static bool s_single_sweep, s_was_running, s_owns_scan, s_keep_results, s_completed;
static esp_err_t s_start_error;

static void refresh(lv_timer_t *timer);
static void on_input(const input_event_t *event, void *ctx);

static const char *auth_name(wifi_auth_mode_t auth) {
  switch (auth) {
    case WIFI_AUTH_OPEN:
      return "Open";
    case WIFI_AUTH_WEP:
      return "WEP";
    case WIFI_AUTH_WPA_PSK:
      return "WPA";
    case WIFI_AUTH_WPA2_PSK:
      return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK:
      return "WPA/WPA2";
    case WIFI_AUTH_WPA3_PSK:
      return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK:
      return "WPA2/WPA3";
    case WIFI_AUTH_WPA2_ENTERPRISE:
      return "WPA2-EAP";
    case WIFI_AUTH_WPA3_ENT_192:
      return "WPA3-EAP";
    case WIFI_AUTH_OWE:
      return "OWE";
    default:
      return "Protected";
  }
}

static void visible(lv_obj_t *obj, bool show) {
  if (show)
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
  else
    lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *label(lv_obj_t *parent, int x, int y, int width, bool secondary) {
  lv_obj_t *obj = lv_label_create(parent);
  lv_obj_set_pos(obj, x, y);
  lv_obj_set_width(obj, width);
  lv_obj_set_height(obj, LIVE_LINE_H);
  lv_label_set_long_mode(obj, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_font(obj, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(
      obj, secondary ? current_theme.text_secondary : current_theme.text_main, 0);
  lv_label_set_text(obj, "");
  return obj;
}

static lv_obj_t *panel(lv_obj_t *parent, int x, int y, int w, int h) {
  lv_obj_t *obj = lv_obj_create(parent);
  lv_obj_remove_style_all(obj);
  lv_obj_set_pos(obj, x, y);
  lv_obj_set_size(obj, w, h);
  lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_radius(obj, LIVE_RADIUS, 0);
  lv_obj_set_style_bg_color(obj, current_theme.screen_base, 0);
  lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(obj, current_theme.border_inactive, 0);
  lv_obj_set_style_border_width(obj, 1, 0);
  return obj;
}

static void focus(lv_obj_t *obj, bool selected) {
  lv_obj_set_style_bg_image_opa(obj, selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
  lv_obj_set_style_bg_color(
      obj, selected ? current_theme.bg_item_top : current_theme.screen_base, 0);
  lv_obj_set_style_border_color(
      obj, selected ? current_theme.border_accent : current_theme.border_inactive, 0);
}

static bool matches(const wifi_ap_record_t *ap) {
  return s_filter == 0 || (s_filter == 1 && ap->authmode == WIFI_AUTH_OPEN) ||
         (s_filter == 2 && ap->authmode != WIFI_AUTH_OPEN) ||
         (s_filter == 3 && ap->primary <= LIVE_2G_LAST_CHANNEL) ||
         (s_filter == 4 && ap->primary > LIVE_2G_LAST_CHANNEL);
}

static int compare(const void *left, const void *right) {
  const wifi_ap_record_t *a = &s_records[*(const uint16_t *)left];
  const wifi_ap_record_t *b = &s_records[*(const uint16_t *)right];
  int value = s_sort == 1   ? strcmp((const char *)a->ssid, (const char *)b->ssid)
              : s_sort == 2 ? (int)a->primary - b->primary
                            : (int)b->rssi - a->rssi;
  return value ? value : memcmp(a->bssid, b->bssid, sizeof(a->bssid));
}

static void remember_selection(void) {
  s_has_identity = s_count > 0;
  if (s_has_identity)
    memcpy(s_identity, s_records[s_order[s_selected]].bssid, sizeof(s_identity));
}

static void collect(uint16_t count) {
  s_count = 0;
  for (uint16_t i = 0; i < count && i < WIFI_LIVE_SCAN_MAX_APS; ++i) {
    if (wifi_live_scan_get_entry(i, &s_records[i], &s_stats[i]) == ESP_OK && matches(&s_records[i]))
      s_order[s_count++] = i;
  }
  qsort(s_order, s_count, sizeof(s_order[0]), compare);
  bool found = false;
  for (uint16_t i = 0; s_has_identity && i < s_count; ++i) {
    if (memcmp(s_records[s_order[i]].bssid, s_identity, sizeof(s_identity)) == 0) {
      s_selected = i;
      found = true;
      break;
    }
  }
  if (!found)
    s_selected = 0;
  remember_selection();
  if (s_selected < s_first)
    s_first = s_selected;
  if (s_selected >= s_first + s_visible)
    s_first = s_selected - s_visible + 1;
  if (s_first >= s_count)
    s_first = 0;
}

static lv_color_t signal_color(int rssi) {
  bool light = current_theme.screen_base.red + current_theme.screen_base.green +
                   current_theme.screen_base.blue >
               LIVE_LIGHT_THRESHOLD;
  uint32_t color = rssi >= LIVE_RSSI_STRONG ? (light ? LIVE_COLOR_STRONG_LIGHT : LIVE_COLOR_STRONG)
                   : rssi >= LIVE_RSSI_GOOD ? (light ? LIVE_COLOR_GOOD_LIGHT : LIVE_COLOR_GOOD)
                   : rssi >= LIVE_RSSI_FAIR ? (light ? LIVE_COLOR_FAIR_LIGHT : LIVE_COLOR_FAIR)
                                            : (light ? LIVE_COLOR_WEAK_LIGHT : LIVE_COLOR_WEAK);
  return lv_color_hex(color);
}

static const char *signal_name(int rssi) {
  return rssi >= LIVE_RSSI_STRONG ? "Strong"
         : rssi >= LIVE_RSSI_GOOD ? "Good"
         : rssi >= LIVE_RSSI_FAIR ? "Fair"
                                  : "Weak";
}

static int channel_mhz(uint8_t channel) {
  return channel == LIVE_2G_LAST_CHANNEL  ? LIVE_2G_CH14_MHZ
         : channel < LIVE_2G_LAST_CHANNEL ? LIVE_2G_BASE_MHZ + LIVE_CHANNEL_STEP_MHZ * channel
                                          : LIVE_5G_BASE_MHZ + LIVE_CHANNEL_STEP_MHZ * channel;
}

static void
render_detail(const wifi_ap_record_t *ap, const wifi_live_scan_observation_t *stats, bool valid) {
  uint32_t age = (uint32_t)(esp_timer_get_time() / LIVE_US_PER_MS) - stats->last_seen_ms;
  lv_color_t color = signal_color(ap->rssi);
  lv_label_set_text(s_detail_name, ap->ssid[0] ? (const char *)ap->ssid : "Hidden network");
  lv_label_set_text_fmt(s_detail_mac,
                        "%02X:%02X:%02X:%02X:%02X:%02X",
                        ap->bssid[0],
                        ap->bssid[1],
                        ap->bssid[2],
                        ap->bssid[3],
                        ap->bssid[4],
                        ap->bssid[5]);
  lv_label_set_text_fmt(s_detail_signal, "%d", ap->rssi);
  lv_obj_set_style_text_color(s_detail_signal, color, 0);
  lv_obj_set_style_border_color(s_signal_card, color, 0);
  lv_label_set_text_fmt(s_quality, "dBm / %s", signal_name(ap->rssi));
  lv_obj_set_style_text_color(s_quality, color, 0);
  lv_label_set_text(s_security, auth_name(ap->authmode));
  lv_label_set_text_fmt(s_detail_info,
                        "CH %u / %s",
                        ap->primary,
                        ap->primary <= LIVE_2G_LAST_CHANNEL ? "2.4G" : "5G");
  lv_label_set_text_fmt(s_frequency, "%d MHz", channel_mhz(ap->primary));
  int avg = stats->samples ? stats->rssi_sum / stats->samples : ap->rssi;
  lv_label_set_text_fmt(
      s_detail_stats, "MIN %d   MAX %d   AVG %d", stats->rssi_min, stats->rssi_max, avg);
  lv_label_set_text_fmt(s_detail_seen,
                        "%u readings / %lu s ago",
                        stats->samples,
                        (unsigned long)(age / LIVE_MS_PER_S));
  if (!valid) {
    lv_label_set_text(s_detail_signal, "--");
    lv_label_set_text(s_quality, "No AP frames");
    lv_label_set_text(s_detail_stats, "Waiting for this access point");
    lv_label_set_text(s_detail_seen, "No signal received yet");
    lv_obj_set_style_text_color(s_detail_signal, current_theme.text_secondary, 0);
    lv_obj_set_style_border_color(s_signal_card, current_theme.border_inactive, 0);
  }
  int width = lv_obj_get_width(s_history);
  int bar_w = (width - (WIFI_LIVE_SCAN_HISTORY_COUNT - 1) * LIVE_HISTORY_GAP) /
              WIFI_LIVE_SCAN_HISTORY_COUNT;
  uint8_t first = (stats->history_head + WIFI_LIVE_SCAN_HISTORY_COUNT - stats->history_count) %
                  WIFI_LIVE_SCAN_HISTORY_COUNT;
  for (unsigned i = 0; i < WIFI_LIVE_SCAN_HISTORY_COUNT; ++i) {
    visible(s_history_bars[i], i < stats->history_count);
    if (i >= stats->history_count)
      continue;
    int rssi = stats->recent_rssi[(first + i) % WIFI_LIVE_SCAN_HISTORY_COUNT];
    int height = (rssi - LIVE_RSSI_FLOOR) * LIVE_HISTORY_H / (LIVE_RSSI_CEILING - LIVE_RSSI_FLOOR);
    if (height < LIVE_HISTORY_GAP)
      height = LIVE_HISTORY_GAP;
    if (height > LIVE_HISTORY_H)
      height = LIVE_HISTORY_H;
    lv_obj_set_pos(s_history_bars[i], i * (bar_w + LIVE_HISTORY_GAP), LIVE_HISTORY_H - height);
    lv_obj_set_size(s_history_bars[i], bar_w, height);
    lv_obj_set_style_bg_color(s_history_bars[i], signal_color(rssi), 0);
  }
}

static const char *cipher_name(wifi_cipher_type_t cipher) {
  switch (cipher) {
    case WIFI_CIPHER_TYPE_NONE:
      return "None";
    case WIFI_CIPHER_TYPE_WEP40:
      return "WEP40";
    case WIFI_CIPHER_TYPE_WEP104:
      return "WEP104";
    case WIFI_CIPHER_TYPE_TKIP:
      return "TKIP";
    case WIFI_CIPHER_TYPE_CCMP:
      return "CCMP / AES";
    case WIFI_CIPHER_TYPE_TKIP_CCMP:
      return "TKIP + CCMP";
    case WIFI_CIPHER_TYPE_GCMP:
      return "GCMP";
    case WIFI_CIPHER_TYPE_GCMP256:
      return "GCMP-256";
    default:
      return "Unknown";
  }
}

static lv_obj_t *profile_card(const char *title, int width) {
  lv_obj_t *card = panel(s_profile, 0, 0, width, LV_SIZE_CONTENT);
  lv_obj_set_width(card, LV_PCT(100));
  lv_obj_set_style_pad_all(card, LIVE_MARGIN, 0);
  lv_obj_set_style_pad_row(card, LIVE_ROW_GAP, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_bg_color(card, current_theme.bg_secondary, 0);
  lv_obj_t *heading = label(card, 0, 0, width, true);
  lv_obj_set_width(heading, LV_PCT(100));
  lv_obj_set_style_text_color(heading, current_theme.border_accent, 0);
  lv_label_set_text(heading, title);
  lv_obj_t *value = label(card, 0, 0, width, false);
  lv_obj_set_width(value, LV_PCT(100));
  lv_label_set_long_mode(value, LV_LABEL_LONG_WRAP);
  lv_obj_set_height(value, LV_SIZE_CONTENT);
  return value;
}

static void render_profile(void) {
  const wifi_ap_record_t *ap = &s_target;
  bool known = ap->pairwise_cipher != SPI_WIFI_SCAN_FIELD_UNKNOWN;
  lv_label_set_text_fmt(s_profile_text,
                        "%s\nWPS: %s\nPairwise: %s\nGroup: %s",
                        auth_name(ap->authmode),
                        !known    ? "Unknown (update C5)"
                        : ap->wps ? "Advertised"
                                  : "Not advertised",
                        cipher_name(ap->pairwise_cipher),
                        cipher_name(ap->group_cipher));
  lv_label_set_text_fmt(
      s_profile_radio,
      "Channel %u / %d MHz\n%s band / %d dBm\nPHY: %s%s%s%s%s%s\nCountry: %.2s",
      ap->primary,
      channel_mhz(ap->primary),
      ap->primary <= LIVE_2G_LAST_CHANNEL ? "2.4 GHz" : "5 GHz",
      ap->rssi,
      ap->phy_11a ? "a " : "",
      ap->phy_11b ? "b " : "",
      ap->phy_11g ? "g " : "",
      ap->phy_11n ? "n " : "",
      ap->phy_11ac ? "ac " : "",
      ap->phy_11ax ? "ax"
                   : (!known ? "Unknown"
                      : !(ap->phy_11a || ap->phy_11b || ap->phy_11g || ap->phy_11n || ap->phy_11ac)
                          ? "Not reported"
                          : ""),
      ap->country.cc[0] ? ap->country.cc : "--");
  lv_label_set_text_fmt(s_profile_identity,
                        "%s\n%02X:%02X:%02X:%02X:%02X:%02X",
                        ap->ssid[0] ? (const char *)ap->ssid : "Hidden network",
                        ap->bssid[0],
                        ap->bssid[1],
                        ap->bssid[2],
                        ap->bssid[3],
                        ap->bssid[4],
                        ap->bssid[5]);
}

static void render_ap_panel(void) {
  bool menu = s_ap_view == AP_VIEW_ACTIONS;
  bool clients = s_ap_view == AP_VIEW_CLIENTS;
  bool profile = s_ap_view == AP_VIEW_DETAILS;
  visible(s_profile, profile);
  if (profile)
    render_profile();
  bool wide = ui_screen_w() > ui_screen_h();
  int width = lv_obj_get_width(s_ap_panel);
  bool waiting = s_owns_inspect && s_inspect.is_busy && !s_inspect.is_monitoring;
  const char *state = s_inspect_error != ESP_OK || (s_owns_inspect && s_inspect.error != ESP_OK)
                          ? "Link error"
                      : s_inspect_paused        ? (s_inspect.is_busy ? "Stopping" : "Paused")
                      : waiting                 ? "Starting"
                      : s_inspect.is_monitoring ? "Listening"
                                                : "Stopped";
  visible(s_ap_signal_card, menu);
  visible(s_ap_radio_card, menu);
  if (menu) {
    int card_w = (width - LIVE_MARGIN) / 2;
    int card_h = wide ? (lv_obj_get_height(s_ap_panel) - LIVE_ROW_GAP) / 2 : AP_DASHBOARD_H;
    lv_obj_set_size(s_ap_signal_card, card_w, card_h);
    lv_obj_set_size(s_ap_radio_card, card_w, card_h);
    lv_obj_set_pos(
        s_ap_radio_card, wide ? 0 : card_w + LIVE_MARGIN, wide ? card_h + LIVE_ROW_GAP : 0);
    lv_obj_set_width(s_ap_signal, card_w - 16);
    lv_obj_set_width(s_ap_quality, card_w - 16);
    lv_obj_set_width(s_ap_channel, card_w - 16);
    lv_obj_set_width(s_ap_auth, card_w - 16);
    lv_obj_set_y(s_ap_quality, card_h - 19);
    lv_obj_set_y(s_ap_auth, card_h - 21);
    lv_label_set_text_fmt(s_ap_signal, "%d", s_target.rssi);
    lv_label_set_text_fmt(s_ap_quality, "dBm / %s", signal_name(s_target.rssi));
    lv_obj_set_style_text_color(s_ap_signal, signal_color(s_target.rssi), 0);
    lv_obj_set_style_text_color(s_ap_quality, signal_color(s_target.rssi), 0);
    lv_obj_set_style_border_color(s_ap_signal_card, signal_color(s_target.rssi), 0);
    lv_label_set_text_fmt(s_ap_channel,
                          "CH %u / %s",
                          s_target.primary,
                          s_target.primary <= LIVE_2G_LAST_CHANNEL ? "2.4G" : "5G");
    lv_label_set_text_fmt(s_ap_auth,
                          "%s\nWPS: %s",
                          auth_name(s_target.authmode),
                          s_target.pairwise_cipher == SPI_WIFI_SCAN_FIELD_UNKNOWN ? "Unknown"
                          : s_target.wps                                          ? "Advertised"
                                                                                  : "Not seen");
    lv_obj_set_height(s_ap_auth, LIVE_LINE_H * 2);
    lv_obj_set_y(s_ap_auth, card_h - LIVE_LINE_H * 2 - 2);
    lv_obj_set_y(s_ap_channel, 2);
    lv_obj_set_width(s_state, width);
    visible(s_pause, false);
    lv_label_set_text(s_summary, s_target.ssid[0] ? (const char *)s_target.ssid : "Hidden network");
    lv_label_set_text_fmt(s_state,
                          "%02X:%02X:%02X:%02X:%02X:%02X",
                          s_target.bssid[0],
                          s_target.bssid[1],
                          s_target.bssid[2],
                          s_target.bssid[3],
                          s_target.bssid[4],
                          s_target.bssid[5]);
    if (wifi_ap_inspect_is_busy()) {
      visible(s_pause, true);
      lv_label_set_text(s_pause, "Stopping");
      lv_obj_set_width(s_state, width - 80);
    }
  } else {
    if (s_ap_view == AP_VIEW_SIGNAL)
      lv_label_set_text(s_summary, "Signal monitor");
    else
      lv_label_set_text_fmt(s_summary,
                            "%s / %s",
                            clients   ? "Clients"
                            : profile ? "Details"
                                      : "Save",
                            s_target.ssid[0] ? (const char *)s_target.ssid : "Hidden network");
    lv_label_set_text(s_state,
                      profile                      ? "Security & radio"
                      : s_ap_view == AP_VIEW_SAVED ? "Network details"
                                                   : state);
    if (clients)
      lv_label_set_text_fmt(s_pause, "%u seen", s_inspect.client_count);
    else if (s_ap_view == AP_VIEW_SIGNAL)
      lv_label_set_text_fmt(s_pause, "%lu frames", (unsigned long)s_inspect.frames);
    else
      lv_label_set_text(s_pause, profile ? "Profile" : "JSON");
  }
  bool empty = clients && s_inspect.client_count == 0;
  visible(s_ap_message, empty || s_ap_view == AP_VIEW_SAVED);
  visible(s_ap_hint, empty || s_ap_view == AP_VIEW_SAVED);
  if (empty) {
    bool is_error = s_inspect_error != ESP_OK || s_inspect.error != ESP_OK;
    lv_label_set_text(s_ap_message,
                      s_is_clients_browser && is_error ? "Observer unavailable"
                                                       : "No clients observed");
    lv_label_set_text(s_ap_hint,
                      s_is_clients_browser && is_error
                          ? "OK to retry.\nBACK to networks."
                          : "Devices appear when their\ntraffic is received.");
  }
  if (s_ap_view == AP_VIEW_SAVED) {
    bool error = s_inspect_error != ESP_OK || s_inspect.error != ESP_OK;
    lv_label_set_text(s_ap_message,
                      error                ? "Could not save"
                      : s_inspect.is_saved ? LV_SYMBOL_OK " Network saved"
                                           : "Saving to microSD...");
    lv_label_set_text(
        s_ap_hint,
        error ? "Check the microSD card.\nOK to retry."
        : s_inspect.is_saved
            ? (strrchr(s_inspect.path, '/') ? strrchr(s_inspect.path, '/') + 1 : s_inspect.path)
            : "Keep the card inserted.");
  }
  for (unsigned i = 0; i < LIVE_MAX_ROWS; ++i) {
    bool show = menu ? i < AP_ACTION_COUNT
                     : clients && i < s_visible && i + s_client_first < s_inspect.client_count;
    visible(s_ap_rows[i], show);
    if (!show)
      continue;
    int action_area =
        lv_obj_get_height(s_ap_panel) - (wide ? 0 : AP_DASHBOARD_H + AP_DASHBOARD_GAP);
    int height =
        menu ? (action_area - (AP_ACTION_COUNT - 1) * LIVE_ROW_GAP) / AP_ACTION_COUNT : LIVE_ROW_H;
    int row_x = menu && wide ? (width + LIVE_MARGIN) / 2 : 0;
    int row_y = menu && !wide ? AP_DASHBOARD_H + AP_DASHBOARD_GAP : 0;
    int row_width = width - row_x;
    lv_obj_set_pos(s_ap_rows[i], row_x, row_y + i * (height + LIVE_ROW_GAP));
    lv_obj_set_size(s_ap_rows[i], row_width, height);
    visible(s_ap_icons[i], menu);
    visible(s_ap_captions[i], !menu);
    lv_obj_set_pos(s_ap_titles[i], menu ? 31 : 8, menu ? (height - LIVE_LINE_H) / 2 : 6);
    if (menu)
      lv_obj_set_y(s_ap_icons[i], (height - 18) / 2);
    lv_obj_set_width(s_ap_titles[i], row_width - (menu ? 37 : 16));
    lv_obj_set_width(s_ap_captions[i], row_width - (menu ? 37 : 16));
    lv_obj_set_pos(s_ap_captions[i], menu ? 31 : 8, menu ? 20 : 24);
    if (menu) {
      focus(s_ap_rows[i], i == s_ap_action);
      lv_label_set_text(s_ap_titles[i], AP_ACTIONS[i]);
      lv_label_set_text(s_ap_captions[i], AP_CAPTIONS[i]);
    } else {
      const wifi_ap_inspect_client_t *client = &s_inspect.clients[i + s_client_first];
      focus(s_ap_rows[i], false);
      lv_label_set_text_fmt(s_ap_titles[i],
                            "%02X:%02X:%02X:%02X:%02X:%02X",
                            client->mac[0],
                            client->mac[1],
                            client->mac[2],
                            client->mac[3],
                            client->mac[4],
                            client->mac[5]);
      if (client->has_rssi)
        lv_label_set_text_fmt(
            s_ap_captions[i], "%d dBm  /  %lu frames", client->rssi, (unsigned long)client->frames);
      else
        lv_label_set_text_fmt(
            s_ap_captions[i], "RSSI --  /  %lu frames", (unsigned long)client->frames);
      lv_obj_set_style_text_color(s_ap_captions[i],
                                  client->has_rssi ? signal_color(client->rssi)
                                                   : current_theme.text_secondary,
                                  0);
    }
  }
  control_skin_action_set(&s_actions[0],
                          menu || clients || profile ? CONTROL_GLYPH_VERTICAL : CONTROL_GLYPH_LEFT,
                          menu || clients || profile ? "Browse" : "Menu");
  control_skin_action_set(&s_actions[1],
                          CONTROL_GLYPH_OK,
                          profile                      ? "Back"
                          : menu                       ? "Open"
                          : s_ap_view == AP_VIEW_SAVED ? (s_inspect.is_saved  ? "Done"
                                                          : s_inspect.is_busy ? "Wait"
                                                                              : "Retry")
                          : s_inspect_error != ESP_OK || s_inspect.error != ESP_OK ? "Retry"
                          : s_inspect_paused                                       ? "Resume"
                                                                                   : "Pause");
  control_skin_action_set(&s_actions[2], CONTROL_GLYPH_BACK, "Back");
}

static void render(const wifi_live_scan_status_t *status) {
  collect(status->count);
  bool ap_function = s_ap_view != AP_VIEW_NONE;
  lv_obj_set_width(s_state, ui_screen_w() - 100);
  visible(s_pause, true);
  if (s_ap_view == AP_VIEW_ACTIONS && s_count &&
      memcmp(s_target.bssid, s_records[s_order[s_selected]].bssid, 6) == 0) {
    s_target = s_records[s_order[s_selected]];
    s_target_stats = s_stats[s_order[s_selected]];
  }
  if (s_owns_inspect)
    wifi_ap_inspect_snapshot(&s_inspect);
  if (s_ap_view == AP_VIEW_SIGNAL)
    render_detail(&s_inspect.ap, &s_inspect.signal, s_inspect.has_signal);
  else if (s_is_detail && s_count)
    render_detail(&s_records[s_order[s_selected]], &s_stats[s_order[s_selected]], true);
  visible(s_list, !s_is_detail && !s_is_options && !ap_function);
  visible(s_detail, s_ap_view == AP_VIEW_SIGNAL || (s_is_detail && !s_is_options && !ap_function));
  visible(s_options, s_is_options && !ap_function);
  visible(s_ap_panel, ap_function && s_ap_view != AP_VIEW_SIGNAL);
  const char *state = s_is_connecting      ? "Connecting"
                      : s_connect_pending  ? "Stopping scan"
                      : s_finish_requested ? "Finishing"
                      : s_is_clients_browser && !ap_function && wifi_ap_inspect_is_busy()
                          ? "Stopping observer"
                      : s_pause_requested && status->is_running            ? "Pausing"
                      : status->error != ESP_OK || s_start_error != ESP_OK ? "Link error"
                      : status->is_running                                 ? "Live"
                      : s_completed                                        ? "Complete"
                                                                           : "Paused";
  lv_label_set_text_fmt(
      s_summary, "%u / %u networks%s", s_count, status->count, status->is_full ? "  FULL" : "");
  lv_label_set_text_fmt(s_state, "%s  /  %s", state, FILTER_NAMES[s_filter]);
  lv_label_set_text(s_pause,
                    status->is_running ? LV_SYMBOL_RIGHT " Pause" : LV_SYMBOL_RIGHT " Resume");
  visible(s_empty, s_count == 0);
  lv_label_set_text(s_empty,
                    status->error != ESP_OK || s_start_error != ESP_OK
                        ? "C5 link unavailable\nRIGHT to retry"
                    : status->count      ? "No networks match\nLEFT to change filters"
                    : status->is_running ? "Looking for networks...\nResults appear by channel"
                                         : "No networks found\nRIGHT to continue");
  for (uint16_t row = 0; row < LIVE_MAX_ROWS; ++row) {
    uint16_t pos = s_first + row;
    visible(s_rows[row], row < s_visible && pos < s_count);
    if (row >= s_visible || pos >= s_count)
      continue;
    uint16_t at = s_order[pos];
    const wifi_ap_record_t *ap = &s_records[at];
    uint32_t age = (uint32_t)(esp_timer_get_time() / LIVE_US_PER_MS) - s_stats[at].last_seen_ms;
    focus(s_rows[row], pos == s_selected);
    lv_label_set_text(s_names[row], ap->ssid[0] ? (const char *)ap->ssid : "Hidden network");
    lv_label_set_text_fmt(s_meta[row],
                          "CH %u  %s  %s%s",
                          ap->primary,
                          ap->primary <= LIVE_2G_LAST_CHANNEL ? "2.4G" : "5G",
                          auth_name(ap->authmode),
                          age >= LIVE_STALE_MS ? "  old" : "");
    lv_label_set_text_fmt(s_rssi[row], "%d", ap->rssi);
    lv_obj_set_style_text_color(s_rssi[row], signal_color(ap->rssi), 0);
    int bars =
        (ap->rssi - LIVE_RSSI_FLOOR) * LIVE_BAR_COUNT / (LIVE_RSSI_CEILING - LIVE_RSSI_FLOOR);
    for (int bar = 0; bar < LIVE_BAR_COUNT; ++bar)
      lv_obj_set_style_bg_color(
          s_bars[row][bar], bars > bar ? signal_color(ap->rssi) : current_theme.border_inactive, 0);
  }
  visible(s_scroll, s_count > s_visible);
  if (s_count > s_visible) {
    int height = lv_obj_get_height(s_list);
    int thumb = height * s_visible / s_count;
    if (thumb < LIVE_SCROLL_MIN_H)
      thumb = LIVE_SCROLL_MIN_H;
    lv_obj_set_height(s_scroll, thumb);
    lv_obj_set_y(s_scroll, (height - thumb) * s_first / (s_count - s_visible));
  }
  for (unsigned i = 0; i < LIVE_OPTION_COUNT; ++i)
    focus(s_option_rows[i], s_option == i);
  lv_label_set_text(s_option_values[0], FILTER_NAMES[s_filter]);
  lv_label_set_text(s_option_values[1], SORT_NAMES[s_sort]);
  control_skin_action_set(&s_actions[0],
                          s_is_detail ? CONTROL_GLYPH_HORIZONTAL : CONTROL_GLYPH_LEFT,
                          s_is_options  ? "Change"
                          : s_is_detail ? "Browse"
                                        : "Filter");
  control_skin_action_set(&s_actions[1],
                          CONTROL_GLYPH_OK,
                          s_is_options                  ? "Change"
                          : s_is_detail && s_connect_cb ? "Connect"
                          : s_is_detail                 ? "List"
                          : s_is_clients_browser        ? "Clients"
                                                        : "Open");
  control_skin_action_set(&s_actions[2],
                          CONTROL_GLYPH_BACK,
                          s_is_options || s_is_detail || s_keep_results ? "Back" : "Done");
  if (ap_function)
    render_ap_panel();
}

void wifi_live_scan_ui_close(void) {
  if (s_screen == NULL && s_timer == NULL)
    return;
  if (s_owns_inspect)
    wifi_ap_inspect_stop();
  s_owns_inspect = false;
  if (s_owns_scan)
    wifi_live_scan_stop();
  s_owns_scan = false;
  if (s_timer)
    lv_timer_delete(s_timer);
  s_timer = NULL;
  s_screen = NULL;
  s_done_cb = NULL;
  s_connect_cb = NULL;
  s_connect_pending = s_is_connecting = false;
}

static void on_delete(lv_event_t *event) {
  if (lv_event_get_target(event) == s_screen)
    wifi_live_scan_ui_close();
}

static void finish(void) {
  wifi_live_scan_ui_done_cb_t done = s_done_cb;
  void *ctx = s_ctx;
  lv_obj_t *finished = s_screen;
  wifi_live_scan_ui_close();
  if (done)
    done(ctx);
  if (lv_screen_active() != finished)
    lv_obj_del_async(finished);
}

static void refresh(lv_timer_t *timer) {
  (void)timer;
  if (!s_screen)
    return;
  if (lv_screen_active() != s_screen) {
    wifi_live_scan_ui_close();
    return;
  }
  wifi_live_scan_status_t status;
  wifi_live_scan_get_status(&status);
  uint32_t now = lv_tick_get();
  if (s_was_running)
    s_elapsed_ms += now - s_tick;
  s_tick = now;
  s_was_running = status.is_running;
  if (!status.is_running)
    s_pause_requested = false;
  if ((s_limit_ms && s_elapsed_ms >= s_limit_ms) || (s_single_sweep && status.sweeps > 0)) {
    if (s_keep_results) {
      s_completed = true;
      s_pause_requested = true;
      s_limit_ms = 0;
      s_single_sweep = false;
    } else
      s_finish_requested = true;
    wifi_live_scan_stop();
  }
  if (s_finish_requested && !status.is_running) {
    finish();
    return;
  }
  if (s_connect_pending && !status.is_running) {
    s_connect_pending = false;
    if (s_connect_cb) {
      s_connect_cb(&s_connect_target, s_connect_ctx);
      if (!s_screen)
        return;
    }
  }
  render(&status);
}

static void move_selection(int step) {
  if (!s_count)
    return;
  int next = (int)s_selected + step;
  if (next < 0)
    next = 0;
  if (next >= s_count)
    next = s_count - 1;
  s_selected = (uint16_t)next;
  remember_selection();
}

static void start_ap_function(void) {
  if (s_ap_action == AP_ACTION_COUNT - 1) {
    s_ap_view = AP_VIEW_DETAILS;
    lv_obj_scroll_to_y(s_profile, 0, LV_ANIM_OFF);
    return;
  }
  if (wifi_ap_inspect_is_busy())
    return;
  wifi_live_scan_stop();
  s_inspect_paused = false;
  esp_err_t err = s_ap_action == 2 ? wifi_ap_inspect_save(&s_target, &s_target_stats)
                                   : wifi_ap_inspect_start(&s_target);
  s_inspect_error = err;
  s_inspect = (wifi_ap_inspect_snapshot_t){.ap = s_target, .error = err};
  s_owns_inspect = err == ESP_OK;
  s_client_first = 0;
  s_ap_view = s_ap_action == 0   ? AP_VIEW_SIGNAL
              : s_ap_action == 1 ? AP_VIEW_CLIENTS
                                 : AP_VIEW_SAVED;
}

static void ap_input(const input_event_t *event) {
  if (s_ap_view == AP_VIEW_DETAILS) {
    if (event->action == INPUT_ACTION_PRESS &&
        (event->button == INPUT_BTN_BACK || event->button == INPUT_BTN_LEFT ||
         event->button == INPUT_BTN_OK))
      s_ap_view = AP_VIEW_ACTIONS;
    else if (event->action == INPUT_ACTION_PRESS || event->action == INPUT_ACTION_REPEAT) {
      if (event->button == INPUT_BTN_UP)
        lv_obj_scroll_by(s_profile, 0, LIVE_ROW_H, LV_ANIM_OFF);
      if (event->button == INPUT_BTN_DOWN)
        lv_obj_scroll_by(s_profile, 0, -LIVE_ROW_H, LV_ANIM_OFF);
    }
    return;
  }
  bool press = event->action == INPUT_ACTION_PRESS;
  bool nav = press || event->action == INPUT_ACTION_REPEAT;
  if (press && (event->button == INPUT_BTN_BACK || event->button == INPUT_BTN_LEFT)) {
    if (s_owns_inspect)
      wifi_ap_inspect_stop();
    s_ap_view =
        s_is_clients_browser || s_ap_view == AP_VIEW_ACTIONS ? AP_VIEW_NONE : AP_VIEW_ACTIONS;
    if (s_ap_view == AP_VIEW_NONE)
      s_is_detail = false;
  } else if (s_ap_view == AP_VIEW_ACTIONS) {
    if (nav && event->button == INPUT_BTN_UP && s_ap_action > 0)
      s_ap_action--;
    if (nav && event->button == INPUT_BTN_DOWN && s_ap_action + 1 < AP_ACTION_COUNT)
      s_ap_action++;
    if (press && event->button == INPUT_BTN_OK)
      start_ap_function();
  } else if (press && event->button == INPUT_BTN_OK) {
    if (s_ap_view == AP_VIEW_SAVED && s_inspect.is_saved)
      s_ap_view = AP_VIEW_ACTIONS;
    else if (s_ap_view == AP_VIEW_SAVED) {
      if (!wifi_ap_inspect_is_busy())
        start_ap_function();
    } else if (!s_inspect_paused && wifi_ap_inspect_is_busy()) {
      wifi_ap_inspect_stop();
      s_inspect_paused = true;
    } else if (!wifi_ap_inspect_is_busy())
      start_ap_function();
  } else if (s_ap_view == AP_VIEW_CLIENTS && nav) {
    if (event->button == INPUT_BTN_UP && s_client_first > 0)
      s_client_first--;
    if (event->button == INPUT_BTN_DOWN && s_client_first + s_visible < s_inspect.client_count)
      s_client_first++;
  }
}

static void on_input(const input_event_t *event, void *ctx) {
  (void)ctx;
  bool press = event->action == INPUT_ACTION_PRESS;
  bool nav = press || event->action == INPUT_ACTION_REPEAT;
  if (!s_screen || s_finish_requested)
    return;
  wifi_live_scan_status_t status;
  wifi_live_scan_get_status(&status);
  if (s_is_connecting || s_connect_pending) {
    if (press && event->button == INPUT_BTN_BACK) {
      s_connect_pending = false;
      s_finish_requested = true;
      wifi_live_scan_stop();
    }
    return;
  }
  if (s_ap_view != AP_VIEW_NONE) {
    ap_input(event);
    refresh(NULL);
    return;
  }
  if (s_is_options) {
    if (press && event->button == INPUT_BTN_BACK)
      s_is_options = false;
    else if (nav && (event->button == INPUT_BTN_UP || event->button == INPUT_BTN_DOWN))
      s_option ^= 1;
    else if (press && (event->button == INPUT_BTN_OK || event->button == INPUT_BTN_LEFT ||
                       event->button == INPUT_BTN_RIGHT)) {
      int step = event->button == INPUT_BTN_LEFT ? -1 : 1;
      if (s_option == 0)
        s_filter = (s_filter + LIVE_FILTER_COUNT + step) % LIVE_FILTER_COUNT;
      else
        s_sort = (s_sort + LIVE_SORT_COUNT + step) % LIVE_SORT_COUNT;
    }
  } else if (s_is_detail) {
    if (press && event->button == INPUT_BTN_OK && s_connect_cb && s_count) {
      s_connect_target = s_records[s_order[s_selected]];
      s_connect_pending = true;
      wifi_live_scan_stop();
    } else if (press && (event->button == INPUT_BTN_BACK || event->button == INPUT_BTN_OK))
      s_is_detail = false;
    else if (nav && (event->button == INPUT_BTN_UP || event->button == INPUT_BTN_LEFT))
      move_selection(-1);
    else if (nav && (event->button == INPUT_BTN_DOWN || event->button == INPUT_BTN_RIGHT))
      move_selection(1);
  } else if (press && event->button == INPUT_BTN_BACK) {
    s_finish_requested = true;
    wifi_live_scan_stop();
  } else if (press && event->button == INPUT_BTN_OK && s_count) {
    if (s_is_clients_browser) {
      if (wifi_ap_inspect_is_busy())
        return;
      s_target = s_records[s_order[s_selected]];
      s_target_stats = s_stats[s_order[s_selected]];
      s_ap_action = 1;
      start_ap_function();
    } else if (s_keep_results) {
      s_target = s_records[s_order[s_selected]];
      s_target_stats = s_stats[s_order[s_selected]];
      s_ap_action = 0;
      s_ap_view = AP_VIEW_ACTIONS;
    } else
      s_is_detail = true;
  } else if (press && event->button == INPUT_BTN_LEFT)
    s_is_options = true;
  else if (nav && event->button == INPUT_BTN_DOWN)
    move_selection(1);
  else if (nav && event->button == INPUT_BTN_UP)
    move_selection(-1);
  else if (press && event->button == INPUT_BTN_RIGHT &&
           (!s_pause_requested || !status.is_running)) {
    if (status.is_running) {
      s_pause_requested = true;
      wifi_live_scan_stop();
    } else if (!wifi_ap_inspect_is_busy()) {
      s_completed = false;
      s_start_error = wifi_live_scan_resume();
      s_was_running = s_start_error == ESP_OK;
      s_tick = lv_tick_get();
    }
  }
  if (!status.is_running)
    s_pause_requested = false;
  refresh(NULL);
}

static void client_row_clicked(lv_event_t *event) {
  if (!s_screen || !s_is_clients_browser || s_is_options || s_ap_view != AP_VIEW_NONE ||
      s_finish_requested || wifi_ap_inspect_is_busy())
    return;
  uint32_t row = (uintptr_t)lv_event_get_user_data(event);
  uint32_t index = s_first + row;
  if (row >= s_visible || index >= s_count)
    return;
  s_selected = (uint16_t)index;
  remember_selection();
  input_event_t input = {.button = INPUT_BTN_OK, .action = INPUT_ACTION_PRESS};
  on_input(&input, NULL);
}

static void on_resize(lv_event_t *event) {
  if (lv_event_get_target(event) != s_screen || !s_timer)
    return;
  int w = ui_screen_w(), h = ui_screen_h();
  int top = UI_CHROME_HEADER_H + LIVE_MARGIN;
  int list_y = top + LIVE_SUMMARY_H;
  int list_h = h - UI_CHROME_FOOTER_H - LIVE_MARGIN - list_y;
  int width = w - 2 * LIVE_MARGIN, row_w = width - 6;
  bool wide = w > h;
  s_visible = (list_h + LIVE_ROW_GAP) / (LIVE_ROW_H + LIVE_ROW_GAP);
  if (s_visible > LIVE_MAX_ROWS)
    s_visible = LIVE_MAX_ROWS;
  if (!s_visible)
    s_visible = 1;
  lv_obj_set_width(s_summary, width);
  lv_obj_set_width(s_state, w - 100);
  lv_obj_set_x(s_pause, w - 88);
  lv_obj_set_size(s_list, width, list_h);
  lv_obj_set_width(s_empty, w - 4 * LIVE_MARGIN);
  for (unsigned i = 0; i < LIVE_MAX_ROWS; ++i) {
    lv_obj_set_width(s_rows[i], row_w);
    lv_obj_set_width(s_names[i], row_w - 62);
    lv_obj_set_width(s_meta[i], row_w - 52);
    lv_obj_set_x(s_rssi[i], row_w - 44);
    for (int bar = 0; bar < LIVE_BAR_COUNT; ++bar)
      lv_obj_set_x(s_bars[i][bar], row_w - 30 + bar * 5);
  }
  lv_obj_set_x(s_scroll, width - 3);
  lv_obj_set_size(s_detail, width, list_h);
  lv_obj_set_width(s_detail_name, width);
  lv_obj_set_width(s_detail_mac, wide ? width / 2 : width);
  int card_w = (width - LIVE_MARGIN) / 2;
  lv_obj_set_pos(s_signal_card, 0, wide ? 40 : LIVE_DETAIL_CARD_Y);
  lv_obj_set_size(s_signal_card, card_w, LIVE_DETAIL_CARD_H);
  lv_obj_set_pos(s_radio_card, card_w + LIVE_MARGIN, wide ? 40 : LIVE_DETAIL_CARD_Y);
  lv_obj_set_size(s_radio_card, card_w, LIVE_DETAIL_CARD_H);
  lv_obj_set_width(s_detail_signal, card_w - 16);
  lv_obj_set_width(s_quality, card_w - 16);
  lv_obj_set_width(s_security, card_w - 16);
  lv_obj_set_width(s_detail_info, card_w - 16);
  lv_obj_set_width(s_frequency, card_w - 16);
  lv_obj_set_width(s_detail_stats, width);
  lv_obj_set_pos(s_detail_seen, wide ? width / 2 : 0, wide ? 21 : 174);
  lv_obj_set_width(s_detail_seen, wide ? width / 2 : width);
  lv_obj_set_width(s_history, width);
  visible(s_history, !wide);
  visible(s_detail_stats, !wide);
  lv_obj_set_size(s_ap_panel, width, list_h);
  lv_obj_set_size(s_profile, width, list_h);
  lv_obj_set_width(s_ap_message, width - 16);
  lv_obj_set_width(s_ap_hint, width - 16);
  lv_obj_set_height(s_ap_hint, list_h - 58);
  lv_obj_set_size(s_options, width, list_h);
  for (unsigned i = 0; i < LIVE_OPTION_COUNT; ++i) {
    lv_obj_set_width(s_option_rows[i], width);
    lv_obj_set_width(s_option_values[i], width - 16);
  }
  wifi_live_scan_status_t status;
  wifi_live_scan_get_status(&status);
  render(&status);
}

esp_err_t wifi_live_scan_ui_open(uint8_t band, wifi_live_scan_ui_done_cb_t done_cb, void *ctx) {
  if (s_timer || !done_cb || wifi_ap_inspect_is_busy())
    return ESP_ERR_INVALID_STATE;
  wifi_live_scan_status_t status;
  wifi_live_scan_get_status(&status);
  if (status.is_running)
    return ESP_ERR_INVALID_STATE;
  s_screen = ui_chrome_screen_create();
  if (!s_screen)
    return ESP_ERR_NO_MEM;
  s_connect_cb = NULL;
  s_connect_pending = s_is_connecting = false;
  s_done_cb = done_cb;
  s_ctx = ctx;
  s_selected = s_first = s_count = s_filter = s_sort = s_option = 0;
  s_has_identity = s_is_detail = s_is_options = s_pause_requested = s_finish_requested = false;
  s_owns_scan = s_keep_results = s_completed = false;
  s_is_clients_browser = false;
  s_ap_view = AP_VIEW_NONE;
  s_ap_action = s_client_first = 0;
  s_owns_inspect = s_inspect_paused = false;
  s_inspect_error = ESP_OK;
  s_inspect = (wifi_ap_inspect_snapshot_t){0};
  s_limit_ms = s_elapsed_ms = 0;
  s_single_sweep = false;
  s_start_error = ESP_OK;
  int w = ui_screen_w(), h = ui_screen_h();
  int top = UI_CHROME_HEADER_H + LIVE_MARGIN;
  int list_y = top + LIVE_SUMMARY_H;
  int list_h = h - UI_CHROME_FOOTER_H - LIVE_MARGIN - list_y;
  s_visible = (list_h + LIVE_ROW_GAP) / (LIVE_ROW_H + LIVE_ROW_GAP);
  if (s_visible > LIVE_MAX_ROWS)
    s_visible = LIVE_MAX_ROWS;
  if (!s_visible)
    s_visible = 1;
  ui_chrome_header(s_screen, "Wi-Fi scan", NULL);
  s_summary = label(s_screen, LIVE_MARGIN, top, w - 2 * LIVE_MARGIN, false);
  s_state = label(s_screen, LIVE_MARGIN, top + 18, w - 100, true);
  s_pause = label(s_screen, w - 88, top + 18, 80, false);
  lv_obj_set_style_text_align(s_pause, LV_TEXT_ALIGN_RIGHT, 0);
  s_list = panel(s_screen, LIVE_MARGIN, list_y, w - 2 * LIVE_MARGIN, list_h);
  lv_obj_set_style_border_width(s_list, 0, 0);
  s_empty = label(s_list, LIVE_MARGIN, 25, w - 4 * LIVE_MARGIN, true);
  lv_obj_set_height(s_empty, LIVE_LINE_H * 2);
  lv_label_set_long_mode(s_empty, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(s_empty, LV_TEXT_ALIGN_CENTER, 0);
  int row_w = w - 2 * LIVE_MARGIN - 6;
  for (unsigned i = 0; i < LIVE_MAX_ROWS; ++i) {
    s_rows[i] = panel(s_list, 0, i * (LIVE_ROW_H + LIVE_ROW_GAP), row_w, LIVE_ROW_H);
    ui_chrome_gradient(s_rows[i], current_theme.bg_item_top, current_theme.bg_item_bot, LIVE_ROW_H);
    s_names[i] = label(s_rows[i], 8, 5, row_w - 62, false);
    s_meta[i] = label(s_rows[i], 8, 24, row_w - 52, true);
    s_rssi[i] = label(s_rows[i], row_w - 44, 5, 36, false);
    lv_obj_set_style_text_align(s_rssi[i], LV_TEXT_ALIGN_RIGHT, 0);
    for (int bar = 0; bar < LIVE_BAR_COUNT; ++bar) {
      s_bars[i][bar] = panel(s_rows[i], row_w - 30 + bar * 5, 36 - (bar + 1) * 3, 3, (bar + 1) * 3);
      lv_obj_set_style_border_width(s_bars[i][bar], 0, 0);
      lv_obj_set_style_radius(s_bars[i][bar], 1, 0);
    }
  }
  s_scroll = panel(s_list, w - 2 * LIVE_MARGIN - 3, 0, 3, 12);
  lv_obj_set_style_bg_color(s_scroll, current_theme.border_accent, 0);
  s_detail = panel(s_screen, LIVE_MARGIN, list_y, w - 2 * LIVE_MARGIN, list_h);
  lv_obj_set_style_border_width(s_detail, 0, 0);
  int detail_w = w - 2 * LIVE_MARGIN;
  bool wide = w > h;
  s_detail_name = label(s_detail, 0, 0, detail_w, false);
  lv_obj_set_height(s_detail_name, 19);
  lv_obj_set_style_text_font(s_detail_name, &lv_font_montserrat_14, 0);
  lv_label_set_long_mode(s_detail_name, LV_LABEL_LONG_SCROLL_CIRCULAR);
  s_detail_mac = label(s_detail, 0, 21, wide ? detail_w / 2 : detail_w, true);
  int card_w = (detail_w - LIVE_MARGIN) / 2;
  s_signal_card = panel(s_detail, 0, wide ? 40 : LIVE_DETAIL_CARD_Y, card_w, LIVE_DETAIL_CARD_H);
  s_radio_card = panel(
      s_detail, card_w + LIVE_MARGIN, wide ? 40 : LIVE_DETAIL_CARD_Y, card_w, LIVE_DETAIL_CARD_H);
  ui_chrome_gradient(
      s_signal_card, current_theme.bg_item_top, current_theme.bg_item_bot, LIVE_DETAIL_CARD_H);
  ui_chrome_gradient(
      s_radio_card, current_theme.bg_item_top, current_theme.bg_item_bot, LIVE_DETAIL_CARD_H);
  s_detail_signal = label(s_signal_card, 8, 6, card_w - 16, false);
  lv_obj_set_height(s_detail_signal, 29);
  lv_obj_set_style_text_font(s_detail_signal, &lv_font_montserrat_24, 0);
  s_quality = label(s_signal_card, 8, 45, card_w - 16, false);
  s_security = label(s_radio_card, 8, 6, card_w - 16, false);
  s_detail_info = label(s_radio_card, 8, 27, card_w - 16, true);
  s_frequency = label(s_radio_card, 8, 47, card_w - 16, true);
  s_detail_stats = label(s_detail, 0, 121, detail_w, true);
  s_history = panel(s_detail, 0, LIVE_HISTORY_Y, detail_w, LIVE_HISTORY_H);
  lv_obj_set_style_border_width(s_history, 0, 0);
  for (unsigned i = 0; i < WIFI_LIVE_SCAN_HISTORY_COUNT; ++i) {
    s_history_bars[i] = panel(s_history, 0, 0, 1, 1);
    lv_obj_set_style_border_width(s_history_bars[i], 0, 0);
    lv_obj_set_style_radius(s_history_bars[i], 1, 0);
  }
  visible(s_history, !wide);
  visible(s_detail_stats, !wide);
  s_detail_seen = label(
      s_detail, wide ? detail_w / 2 : 0, wide ? 21 : 174, wide ? detail_w / 2 : detail_w, true);
  s_options = panel(s_screen, LIVE_MARGIN, list_y, detail_w, list_h);
  lv_obj_set_style_border_width(s_options, 0, 0);
  for (unsigned i = 0; i < LIVE_OPTION_COUNT; ++i) {
    s_option_rows[i] = panel(s_options, 0, i * 55, detail_w, 49);
    ui_chrome_gradient(s_option_rows[i], current_theme.bg_item_top, current_theme.bg_item_bot, 49);
    lv_obj_t *name = label(s_option_rows[i], 8, 5, detail_w - 16, true);
    lv_label_set_text(name, i == 0 ? "Show" : "Order by");
    s_option_values[i] = label(s_option_rows[i], 8, 25, detail_w - 16, false);
  }
  s_ap_panel = panel(s_screen, LIVE_MARGIN, list_y, detail_w, list_h);
  lv_obj_set_style_border_width(s_ap_panel, 0, 0);
  s_ap_signal_card = panel(s_ap_panel, 0, 0, card_w, AP_DASHBOARD_H);
  s_ap_radio_card = panel(s_ap_panel, card_w + LIVE_MARGIN, 0, card_w, AP_DASHBOARD_H);
  ui_chrome_gradient(
      s_ap_signal_card, current_theme.bg_item_top, current_theme.bg_item_bot, AP_DASHBOARD_H);
  ui_chrome_gradient(
      s_ap_radio_card, current_theme.bg_item_top, current_theme.bg_item_bot, AP_DASHBOARD_H);
  s_ap_signal = label(s_ap_signal_card, 8, 4, card_w - 16, false);
  lv_obj_set_height(s_ap_signal, 29);
  lv_obj_set_style_text_font(s_ap_signal, &lv_font_montserrat_24, 0);
  s_ap_quality = label(s_ap_signal_card, 8, 41, card_w - 16, false);
  s_ap_channel = label(s_ap_radio_card, 8, 9, card_w - 16, false);
  s_ap_auth = label(s_ap_radio_card, 8, 39, card_w - 16, true);
  static const control_glyph_t icons[] = {
      CONTROL_GLYPH_RADIO, CONTROL_GLYPH_GRID, CONTROL_GLYPH_SAVE, CONTROL_GLYPH_GRID};
  for (unsigned i = 0; i < LIVE_MAX_ROWS; ++i) {
    s_ap_rows[i] = panel(s_ap_panel, 0, 0, detail_w, AP_ACTION_H);
    ui_chrome_gradient(
        s_ap_rows[i], current_theme.bg_item_top, current_theme.bg_item_bot, AP_ACTION_H);
    s_ap_titles[i] = label(s_ap_rows[i], 36, 6, detail_w - 44, false);
    s_ap_captions[i] = label(s_ap_rows[i], 8, 29, detail_w - 16, true);
    s_ap_icons[i] = control_skin_icon(
        s_ap_rows[i], icons[i % AP_ACTION_COUNT], 18, current_theme.border_accent);
    lv_obj_set_pos(s_ap_icons[i], 9, 7);
  }
  s_ap_message = label(s_ap_panel, 8, 17, detail_w - 16, false);
  lv_obj_set_style_text_align(s_ap_message, LV_TEXT_ALIGN_CENTER, 0);
  s_ap_hint = label(s_ap_panel, 8, 50, detail_w - 16, true);
  lv_label_set_long_mode(s_ap_hint, LV_LABEL_LONG_WRAP);
  lv_obj_set_height(s_ap_hint, list_h - 58);
  lv_obj_set_style_text_align(s_ap_hint, LV_TEXT_ALIGN_CENTER, 0);
  s_profile = panel(s_ap_panel, 0, 0, detail_w, list_h);
  lv_obj_set_style_border_width(s_profile, 0, 0);
  lv_obj_set_flex_flow(s_profile, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(s_profile, LIVE_MARGIN, 0);
  ui_scroll_vertical(s_profile);
  s_profile_text = profile_card("SECURITY", detail_w);
  s_profile_radio = profile_card("RADIO", detail_w);
  s_profile_identity = profile_card("ACCESS POINT", detail_w);
  control_skin_footer_create(s_screen, s_actions);
  lv_obj_add_event_cb(s_screen, on_delete, LV_EVENT_DELETE, NULL);
  lv_obj_add_event_cb(s_screen, on_resize, LV_EVENT_SIZE_CHANGED, NULL);
  s_timer = lv_timer_create(refresh, LIVE_REFRESH_MS, NULL);
  if (!s_timer) {
    lv_obj_delete(s_screen);
    return ESP_ERR_NO_MEM;
  }
  esp_err_t err = wifi_live_scan_start(band);
  if (err != ESP_OK) {
    lv_obj_delete(s_screen);
    return err;
  }
  s_owns_scan = true;
  s_tick = lv_tick_get();
  s_was_running = true;
  lv_obj_t *outgoing = lv_screen_active();
  ui_screen_load(s_screen);
  ui_input_set_screen_handler(on_input, NULL);
  refresh(NULL);
  if (outgoing && outgoing != s_screen)
    lv_obj_del_async(outgoing);
  ESP_LOGI(TAG, "Live network browser opened");
  return ESP_OK;
}

esp_err_t
wifi_live_scan_ui_open_clients(uint8_t band, wifi_live_scan_ui_done_cb_t done_cb, void *ctx) {
  esp_err_t error = wifi_live_scan_ui_open(band, done_cb, ctx);
  if (error == ESP_OK) {
    s_is_clients_browser = true;
    s_keep_results = true;
    for (uint32_t row = 0; row < LIVE_MAX_ROWS; ++row) {
      lv_obj_add_flag(s_rows[row], LV_OBJ_FLAG_CLICKABLE);
      lv_obj_add_event_cb(
          s_rows[row], client_row_clicked, LV_EVENT_CLICKED, (void *)(uintptr_t)row);
    }
    refresh(NULL);
  }
  return error;
}

bool wifi_live_scan_ui_change_page(uint16_t *page, uint16_t page_size, bool forward) {
  if (!page || !page_size)
    return false;
  wifi_live_scan_status_t status;
  wifi_live_scan_get_status(&status);
  if (status.is_running)
    return false;
  if (forward && ((uint32_t)*page + 1) * page_size < status.count) {
    (*page)++;
    return true;
  }
  if (!forward && *page > 0) {
    (*page)--;
    return true;
  }
  return false;
}

void wifi_live_scan_ui_set_filter(uint8_t filter) {
  if (filter < LIVE_FILTER_COUNT) {
    s_filter = filter;
    if (s_screen)
      refresh(NULL);
  }
}

void wifi_live_scan_ui_keep_results(bool enabled) {
  s_keep_results = enabled;
}

void wifi_live_scan_ui_set_limit(uint32_t duration_ms, bool single_sweep) {
  s_limit_ms = duration_ms;
  s_single_sweep = single_sweep;
}

void wifi_live_scan_ui_set_connect_action(wifi_live_scan_ui_connect_cb_t callback, void *ctx) {
  s_connect_cb = callback;
  s_connect_ctx = ctx;
}

void wifi_live_scan_ui_set_connecting(bool is_connecting) {
  s_is_connecting = is_connecting;
}
