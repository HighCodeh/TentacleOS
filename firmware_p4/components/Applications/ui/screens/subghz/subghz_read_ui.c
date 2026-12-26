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

#include "subghz_menu_ui.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_attr.h"
#include "lvgl.h"

#include "capture_result_ui.h"
#include "control_skin_ui.h"
#include "menu_component_ui.h"
#include "keyboard_ui.h"
#include "led_control.h"
#include "notify_ui.h"
#include "subghz_receiver.h"
#include "subghz_receive_ui.h"
#include "subghz_single_read_ui.h"
#include "subghz_send_ui.h"
#include "subghz_settings.h"
#include "subghz_storage.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"

static bool s_is_raw;

static const char *TAG = "SUBGHZ_RD";

#define READ_POLL_MS         50
#define CONTENT_PAD          10
#define CONTENT_GAP          6
#define GRAPH_PAD            8
#define GRAPH_AXIS_PAD       34
#define GRAPH_CAPTION_PAD    18
#define READOUT_HEIGHT       52
#define READOUT_HEIGHT_WIDE  40
#define STATS_HEIGHT_WIDE    20
#define RSSI_READOUT_WIDTH   66
#define SECONDS_PER_MINUTE   60U
#define SECONDS_PER_HOUR     3600U
#define GRAPH_RADIUS         10
#define GRAPH_LINE_WIDTH     2
#define GRAPH_GRID_LINES     3
#define GRAPH_GRID_DIVISOR   4
#define GRAPH_RSSI_MIN       (-120)
#define GRAPH_RSSI_MAX       (-20)
#define MHZ_SCALE            1000000UL
#define MHZ_DECIMALS         1000UL
#define FREQUENCY_TEXT_SIZE  24
#define TEXT_SIZE            96
#define HEX_BITS_PER_DIGIT   4U
#define RAW_VALUE_HEX_DIGITS 8U
#define MS_PER_SECOND        1000U
#define RAW_DEFAULT_HZ       433920000U
#define RAW_LIMIT_STEP_DB    5
#define RAW_CONFIG_FIELDS    3
#define RAW_COLOR_FLOOR      (-115)
#define RAW_COLOR_CEILING    (-35)
#define RAW_COLOR_MAX        255
#define RAW_CONFIG_PAD       6
#define RAW_CONFIG_GAP       4
#define RAW_CONFIG_HELP_H    28

static const cc1101_preset_t RAW_PRESETS[] = {CC1101_PRESET_OOK_270KHZ,
                                              CC1101_PRESET_OOK_650KHZ,
                                              CC1101_PRESET_2FSK_2KHZ,
                                              CC1101_PRESET_2FSK_47KHZ,
                                              CC1101_PRESET_OOK_800KHZ,
                                              CC1101_PRESET_2FSK_95KHZ};
static const char *RAW_PRESET_NAMES[] = {"AM270", "AM650", "FM238", "FM476", "AM812", "FM952"};
#define RAW_PRESET_COUNT (sizeof(RAW_PRESETS) / sizeof(RAW_PRESETS[0]))

static lv_obj_t *s_screen;
static lv_obj_t *s_content;
static lv_obj_t *s_status;
static lv_obj_t *s_freq;
static lv_obj_t *s_rssi;
static lv_obj_t *s_stats;
static lv_obj_t *s_graph;
static lv_obj_t *s_trace;
static uint32_t s_area_count;
static lv_obj_t *s_gate_line;
static lv_obj_t *s_gate_label;
static lv_obj_t *s_config_panel;
EXT_RAM_BSS_ATTR static menu_component_t s_config_menu;
static lv_obj_t *s_config_help;
static lv_obj_t *s_config_level;
static subghz_settings_t s_config;
static bool s_config_open;
static bool s_radio_changed;
static bool s_restart_pending;
static bool s_recording;
static bool s_finishing;
static unsigned s_config_field;
static lv_point_precise_t s_gate_points[2];
static lv_obj_t *s_grid[GRAPH_GRID_LINES];
static lv_obj_t *s_hint;
static lv_timer_t *s_tick_timer;
static bool s_options;
static bool s_saved;
static bool s_has_rx_error;
static bool s_owns_rx;
static subghz_rx_result_t s_result;
static capture_result_t s_cr;
static lv_point_precise_t s_trace_points[SUBGHZ_RX_RSSI_SAMPLES];
static lv_point_precise_t s_grid_points[GRAPH_GRID_LINES][2];
static char s_card_title[TEXT_SIZE];
static char s_card_sub[SUBGHZ_KEY_TEXT_SIZE + TEXT_SIZE];
static char s_card_value[TEXT_SIZE];

static void read_tick_cb(lv_timer_t *timer);
static void subghz_read_input(const input_event_t *event, void *context);
static void config_input(const input_event_t *event);
static void open_config(void);
static void update_hint(void);

static void stop_rx(void) {
  if (s_owns_rx) {
    subghz_receiver_stop();
    s_owns_rx = false;
  }
}

static void screen_deleted_cb(lv_event_t *event) {
  if (lv_event_get_target(event) == s_screen)
    ui_subghz_read_stop();
}

static void fmt_mhz(uint32_t hz, char *out, size_t size) {
  if (!hz) {
    snprintf(out, size, "Hopping bands");
    return;
  }
  snprintf(out,
           size,
           "%lu.%03lu MHz",
           (unsigned long)(hz / MHZ_SCALE),
           (unsigned long)((hz % MHZ_SCALE) / MHZ_DECIMALS));
}

static lv_obj_t *make_label(lv_obj_t *parent, const char *text, lv_color_t color) {
  lv_obj_t *label = lv_label_create(parent);
  lv_obj_set_width(label, lv_pct(100));
  lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
  lv_label_set_text(label, text);
  lv_obj_set_style_text_color(label, color, 0);
  lv_obj_set_style_text_font(label, &lv_font_montserrat_12, 0);
  return label;
}

/* Draw one continuous opaque area under the same measured-history polyline.
 * Pixel columns interpolate between samples only for rendering, not acquisition. */
static void draw_signal_area(lv_event_t *event) {
  if (s_area_count < 2)
    return;
  lv_layer_t *layer = lv_event_get_layer(event);
  lv_area_t bounds;
  lv_obj_get_content_coords(lv_event_get_target(event), &bounds);
  int height = lv_area_get_height(&bounds);
  if (height <= 1)
    return;
  lv_draw_rect_dsc_t fill;
  lv_draw_rect_dsc_init(&fill);
  fill.bg_opa = LV_OPA_COVER;
  uint32_t segment = 0;
  for (int x = s_trace_points[0].x; x <= s_trace_points[s_area_count - 1].x; ++x) {
    while (segment + 2 < s_area_count && x > s_trace_points[segment + 1].x)
      ++segment;
    int x0 = s_trace_points[segment].x, x1 = s_trace_points[segment + 1].x;
    int y0 = s_trace_points[segment].y, y1 = s_trace_points[segment + 1].y;
    int y = x1 > x0 ? y0 + (y1 - y0) * (x - x0) / (x1 - x0) : y0;
    y = LV_CLAMP(0, y, height - 1);
    int dbm = GRAPH_RSSI_MAX - y * (GRAPH_RSSI_MAX - GRAPH_RSSI_MIN) / (height - 1);
    int intensity = (LV_CLAMP(RAW_COLOR_FLOOR, dbm, RAW_COLOR_CEILING) - RAW_COLOR_FLOOR) *
                    RAW_COLOR_MAX / (RAW_COLOR_CEILING - RAW_COLOR_FLOOR);
    fill.bg_color = ui_theme_get_raw_signal_color(intensity);
    lv_area_t column = {bounds.x1 + x, bounds.y1 + y, bounds.x1 + x, bounds.y2};
    lv_draw_rect(layer, &fill, &column);
  }
}

static void draw_rssi(const subghz_rx_progress_t *progress) {
  lv_obj_update_layout(s_screen);
  int width = lv_obj_get_content_width(s_graph);
  int height = lv_obj_get_content_height(s_graph);
  if (width <= 1 || height <= 1)
    return;
  for (int i = 0; i < GRAPH_GRID_LINES; ++i) {
    int y = (height - 1) * (i + 1) / GRAPH_GRID_DIVISOR;
    s_grid_points[i][0] = (lv_point_precise_t){0, y};
    s_grid_points[i][1] = (lv_point_precise_t){width - 1, y};
    lv_line_set_points(s_grid[i], s_grid_points[i], 2);
  }
  uint32_t count = progress->rssi_count;
  if (count > SUBGHZ_RX_RSSI_SAMPLES)
    count = SUBGHZ_RX_RSSI_SAMPLES;
  s_area_count = count;
  for (uint32_t i = 0; i < count; ++i) {
    int value = progress->rssi_dbm[i];
    value = LV_CLAMP(GRAPH_RSSI_MIN, value, GRAPH_RSSI_MAX);
    s_trace_points[i].x =
        (width - 1) * (SUBGHZ_RX_RSSI_SAMPLES - count + i) / (SUBGHZ_RX_RSSI_SAMPLES - 1);
    s_trace_points[i].y =
        (height - 1) * (GRAPH_RSSI_MAX - value) / (GRAPH_RSSI_MAX - GRAPH_RSSI_MIN);
  }
  lv_obj_invalidate(s_graph);
  if (count > 1) {
    lv_line_set_points(s_trace, s_trace_points, count);
    lv_obj_remove_flag(s_trace, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(s_trace, LV_OBJ_FLAG_HIDDEN);
  }
  if (s_config.raw_rssi_threshold_dbm == SUBGHZ_RAW_RSSI_OFF) {
    lv_obj_add_flag(s_gate_line, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_gate_label, LV_OBJ_FLAG_HIDDEN);
  } else {
    int y = (height - 1) * (GRAPH_RSSI_MAX - s_config.raw_rssi_threshold_dbm) /
            (GRAPH_RSSI_MAX - GRAPH_RSSI_MIN);
    s_gate_points[0] = (lv_point_precise_t){0, y};
    s_gate_points[1] = (lv_point_precise_t){width - 1, y};
    lv_line_set_points(s_gate_line, s_gate_points, 2);
    lv_label_set_text_fmt(s_gate_label, "%d dBm", s_config.raw_rssi_threshold_dbm);
    lv_obj_align(s_gate_label, LV_ALIGN_TOP_RIGHT, 0, LV_CLAMP(0, y - 15, height - 15));
    lv_obj_remove_flag(s_gate_line, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_gate_label, LV_OBJ_FLAG_HIDDEN);
  }
}

void ui_subghz_read_set_raw(bool is_raw) {
  s_is_raw = is_raw;
}

void ui_subghz_read_open(void) {
  if (!s_is_raw) {
    ui_subghz_single_read_open();
    return;
  }
  ui_subghz_read_stop();
  lv_obj_t *previous = s_screen;
  s_screen = NULL;
  if (previous != NULL)
    lv_obj_delete(previous);
  s_options = s_saved = s_has_rx_error = false;
  s_config_open = s_radio_changed = s_restart_pending = s_recording = s_finishing = false;
  s_config_panel = NULL;
  s_area_count = 0;
  s_result = (subghz_rx_result_t){0};
  s_cr = (capture_result_t){0};
  s_config = subghz_settings_get();
  if (!s_config.freq)
    s_config.freq = RAW_DEFAULT_HZ;
  s_screen = ui_chrome_screen_create();
  bool wide = ui_screen_w() > ui_screen_h();
  int readout_height = wide ? READOUT_HEIGHT_WIDE : READOUT_HEIGHT;
  int content_pad = wide ? CONTENT_GAP : CONTENT_PAD;
  lv_obj_add_event_cb(s_screen, screen_deleted_cb, LV_EVENT_DELETE, NULL);
  ui_chrome_header(s_screen, "READ RAW", "/assets/icons/sensors.bin");
  s_content = lv_obj_create(s_screen);
  lv_obj_set_pos(s_content, 0, UI_CHROME_HEADER_H);
  lv_obj_set_size(
      s_content, ui_screen_w(), ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H);
  lv_obj_remove_flag(s_content, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_opa(s_content, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(s_content, 0, 0);
  lv_obj_set_style_pad_all(s_content, content_pad, 0);
  lv_obj_set_style_pad_row(s_content, wide ? RAW_CONFIG_GAP : CONTENT_GAP, 0);
  lv_obj_set_flex_flow(s_content, LV_FLEX_FLOW_COLUMN);
  lv_obj_t *readout = lv_obj_create(s_content);
  lv_obj_remove_style_all(readout);
  lv_obj_set_size(readout, lv_pct(100), readout_height);
  lv_obj_remove_flag(readout, LV_OBJ_FLAG_SCROLLABLE);
  char frequency[FREQUENCY_TEXT_SIZE];
  fmt_mhz(s_config.freq, frequency, sizeof(frequency));
  s_freq = make_label(readout, frequency, current_theme.text_main);
  control_skin_surface_init(readout, readout_height);
  lv_obj_set_style_pad_all(readout, wide ? 4 : 8, 0);
  lv_obj_set_width(s_freq, ui_screen_w() - 2 * CONTENT_PAD - RSSI_READOUT_WIDTH - 20);
  lv_obj_set_style_text_font(s_freq, wide ? &lv_font_montserrat_14 : &lv_font_montserrat_16, 0);
  lv_label_set_long_mode(s_freq, LV_LABEL_LONG_CLIP);
  s_rssi = make_label(readout, "-- dBm", current_theme.border_accent);
  lv_obj_set_width(s_rssi, RSSI_READOUT_WIDTH);
  lv_obj_set_style_text_align(s_rssi, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_align(s_rssi, LV_ALIGN_TOP_RIGHT, 0, 0);
  s_status = make_label(readout, "Ready", current_theme.text_secondary);
  lv_label_set_long_mode(s_status, LV_LABEL_LONG_DOT);
  lv_obj_align(s_status, LV_ALIGN_BOTTOM_LEFT, 0, 0);
  s_graph = lv_obj_create(s_content);
  lv_obj_set_width(s_graph, lv_pct(100));
  lv_obj_set_height(s_graph, 0);
  lv_obj_set_flex_grow(s_graph, 1);
  lv_obj_remove_flag(s_graph, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_pad_all(s_graph, GRAPH_PAD, 0);
  lv_obj_set_style_pad_left(s_graph, GRAPH_AXIS_PAD, 0);
  lv_obj_set_style_pad_top(s_graph, GRAPH_CAPTION_PAD, 0);
  lv_obj_set_style_pad_bottom(s_graph, GRAPH_CAPTION_PAD, 0);
  lv_obj_set_style_bg_color(s_graph, current_theme.screen_base, 0);
  lv_obj_set_style_bg_opa(s_graph, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(s_graph, current_theme.border_accent, 0);
  lv_obj_set_style_border_opa(s_graph, LV_OPA_40, 0);
  lv_obj_set_style_border_width(s_graph, 1, 0);
  lv_obj_set_style_radius(s_graph, GRAPH_RADIUS, 0);
  for (int i = 0; i < GRAPH_GRID_LINES; ++i) {
    s_grid[i] = lv_line_create(s_graph);
    lv_obj_set_style_line_color(s_grid[i], current_theme.border_inactive, 0);
    lv_obj_set_style_line_opa(s_grid[i], LV_OPA_30, 0);
  }
  lv_obj_add_event_cb(s_graph, draw_signal_area, LV_EVENT_DRAW_MAIN, NULL);
  s_trace = lv_line_create(s_graph);
  lv_obj_set_style_line_color(s_trace, current_theme.text_main, 0);
  lv_obj_set_style_line_opa(s_trace, LV_OPA_50, 0);
  lv_obj_set_style_line_width(s_trace, GRAPH_LINE_WIDTH, 0);
  lv_obj_set_style_line_rounded(s_trace, true, 0);
  s_gate_line = lv_line_create(s_graph);
  lv_obj_set_style_line_color(s_gate_line, current_theme.border_accent, 0);
  lv_obj_set_style_line_width(s_gate_line, 1, 0);
  lv_obj_set_style_line_dash_width(s_gate_line, 4, 0);
  lv_obj_set_style_line_dash_gap(s_gate_line, 3, 0);
  s_gate_label = make_label(s_graph, "", current_theme.border_accent);
  lv_obj_set_width(s_gate_label, LV_SIZE_CONTENT);
  lv_obj_set_style_bg_color(s_gate_label, current_theme.screen_base, 0);
  lv_obj_set_style_bg_opa(s_gate_label, LV_OPA_COVER, 0);
  lv_obj_t *caption = make_label(s_graph, "Signal / time", current_theme.text_secondary);
  lv_obj_set_width(caption, LV_SIZE_CONTENT);
  lv_obj_align(caption, LV_ALIGN_TOP_LEFT, -GRAPH_AXIS_PAD + GRAPH_PAD, -GRAPH_CAPTION_PAD + 1);
  for (unsigned i = 0; i < 2; ++i) {
    lv_obj_t *axis = make_label(s_graph, i == 0 ? "-20" : "-120", current_theme.text_secondary);
    lv_obj_set_width(axis, LV_SIZE_CONTENT);
    lv_obj_align(axis, i == 0 ? LV_ALIGN_TOP_LEFT : LV_ALIGN_BOTTOM_LEFT, -GRAPH_AXIS_PAD + 1, 0);
  }
  lv_obj_t *older = make_label(s_graph, "older", current_theme.text_secondary);
  lv_obj_set_width(older, LV_SIZE_CONTENT);
  lv_obj_align(older, LV_ALIGN_BOTTOM_LEFT, 0, GRAPH_CAPTION_PAD - 1);
  lv_obj_t *now = make_label(s_graph, "now", current_theme.text_secondary);
  lv_obj_set_width(now, LV_SIZE_CONTENT);
  lv_obj_align(now, LV_ALIGN_BOTTOM_RIGHT, 0, GRAPH_CAPTION_PAD - 1);
  s_stats = make_label(s_content, "0 pulses  |  00:00:00", current_theme.text_main);
  int stats_height = wide ? STATS_HEIGHT_WIDE : READOUT_HEIGHT / 2;
  control_skin_surface_init(s_stats, stats_height);
  lv_obj_set_height(s_stats, stats_height);
  lv_obj_set_style_pad_ver(s_stats, wide ? 2 : 5, 0);
  lv_obj_set_style_text_align(s_stats, LV_TEXT_ALIGN_CENTER, 0);
  s_hint = ui_chrome_footer(s_screen, "LEFT Config  OK Record  BACK");
  s_tick_timer = lv_timer_create(read_tick_cb, READ_POLL_MS, NULL);
  ui_input_set_screen_handler(subghz_read_input, NULL);
  esp_err_t error = s_tick_timer != NULL
                        ? subghz_receiver_start_raw(
                              &s_config.radio, s_config.freq, s_config.raw_rssi_threshold_dbm)
                        : ESP_ERR_NO_MEM;
  s_owns_rx = error == ESP_OK;
  if (error != ESP_OK) {
    s_has_rx_error = true;
    ESP_LOGE(TAG, "Cannot start reception: %s", esp_err_to_name(error));
    led_signal_error();
    lv_label_set_text(s_status, "Cannot start reception");
  }
  ui_screen_load_owned(&s_screen, s_screen);
  subghz_rx_progress_t empty = {0};
  draw_rssi(&empty);
}

static void update_hint(void) {
  ui_chrome_footer_set_text(s_hint,
                            s_config_open ? "UP/DOWN Field  L/R Adjust  BACK Done"
                            : s_recording ? "LEFT Config  OK Stop  BACK"
                                          : "LEFT Config  OK Record  BACK");
}

static void refresh_config(void) {
  char frequency[FREQUENCY_TEXT_SIZE];
  snprintf(frequency,
           sizeof(frequency),
           "%lu.%03lu",
           (unsigned long)(s_config.freq / MHZ_SCALE),
           (unsigned long)(s_config.freq % MHZ_SCALE / MHZ_DECIMALS));
  menu_component_set_selector_value(&s_config_menu, 0, frequency);
  const char *preset = "Custom";
  if (!s_config.has_custom_radio)
    for (unsigned i = 0; i < RAW_PRESET_COUNT; ++i)
      if (RAW_PRESETS[i] == s_config.preset)
        preset = RAW_PRESET_NAMES[i];
  menu_component_set_selector_value(&s_config_menu, 1, preset);
  if (s_config.raw_rssi_threshold_dbm == SUBGHZ_RAW_RSSI_OFF)
    snprintf(frequency, sizeof(frequency), "Off");
  else
    snprintf(frequency, sizeof(frequency), "%d dBm", s_config.raw_rssi_threshold_dbm);
  menu_component_set_selector_value(&s_config_menu, 2, frequency);
  lv_bar_set_value(s_config_level,
                   s_config.raw_rssi_threshold_dbm == SUBGHZ_RAW_RSSI_OFF
                       ? SUBGHZ_RAW_RSSI_MIN
                       : s_config.raw_rssi_threshold_dbm,
                   LV_ANIM_OFF);
  lv_obj_set_style_opa(s_config_level,
                       s_config.raw_rssi_threshold_dbm == SUBGHZ_RAW_RSSI_OFF ? LV_OPA_30
                                                                              : LV_OPA_COVER,
                       0);
  menu_component_select(&s_config_menu, s_config_field);
  for (unsigned i = 0; i < RAW_CONFIG_FIELDS; ++i) {
    lv_obj_set_style_opa(
        s_config_menu.items[i], s_recording && i < 2 ? LV_OPA_40 : LV_OPA_COVER, 0);
  }
  const char *help = s_config_field == 0   ? "Frequency in MHz."
                     : s_config_field == 1 ? "Choose the remote's modulation."
                                           : "Below the limit: pause after 1 s.";
  if (s_config_field == 2 && s_config.raw_rssi_threshold_dbm == SUBGHZ_RAW_RSSI_OFF)
    help = "Off records all received pulses.";
  if (s_recording && s_config_field < 2)
    help = "Finish recording to change the radio.";
  lv_label_set_text(s_config_help, help);
}

static void open_config(void) {
  if (s_has_rx_error || s_restart_pending || s_finishing)
    return;
  s_config_open = true;
  s_config_field = s_recording ? 2 : 0;
  s_radio_changed = false;
  lv_obj_add_flag(s_content, LV_OBJ_FLAG_HIDDEN);
  s_config_panel = lv_obj_create(s_screen);
  lv_obj_set_pos(s_config_panel, 0, UI_CHROME_HEADER_H);
  lv_obj_set_size(
      s_config_panel, ui_screen_w(), ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H);
  lv_obj_remove_flag(s_config_panel, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(s_config_panel, current_theme.screen_base, 0);
  lv_obj_set_style_border_width(s_config_panel, 0, 0);
  lv_obj_set_style_pad_all(s_config_panel, 0, 0);
  lv_obj_set_style_radius(s_config_panel, 0, 0);
  s_config_menu = (menu_component_t){.screen = s_config_panel};
  s_config_menu.items_cont = lv_obj_create(s_config_panel);
  lv_obj_remove_style_all(s_config_menu.items_cont);
  lv_obj_set_pos(s_config_menu.items_cont, RAW_CONFIG_PAD, RAW_CONFIG_GAP);
  lv_obj_set_size(s_config_menu.items_cont,
                  ui_screen_w() - 22,
                  ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H - RAW_CONFIG_HELP_H - 8);
  lv_obj_set_style_pad_all(s_config_menu.items_cont, 2, 0);
  lv_obj_set_style_pad_row(s_config_menu.items_cont, CONTENT_GAP, 0);
  lv_obj_set_flex_flow(s_config_menu.items_cont, LV_FLEX_FLOW_COLUMN);
  menu_component_attach_scroll(&s_config_menu, s_config_panel, s_config_menu.items_cont);
  static const char *names[] = {"Frequency", "Preset", "RSSI limit"};
  for (unsigned i = 0; i < RAW_CONFIG_FIELDS; ++i) {
    lv_obj_t *row = menu_component_add_selector(&s_config_menu, NULL, names[i], "");
    lv_obj_set_style_pad_right(row, 6, 0);
    lv_obj_set_style_max_width(s_config_menu.val_labels[i], 110, 0);
  }
  /* Use the menu's own cards, with room for the two numeric controls. */
  lv_obj_t *frequency_row = s_config_menu.items[0];
  lv_obj_set_layout(frequency_row, LV_LAYOUT_NONE);
  lv_obj_set_height(frequency_row, 66);
  lv_obj_t *frequency_name = lv_obj_get_child(frequency_row, 0);
  lv_obj_set_width(frequency_name, lv_pct(100));
  lv_label_set_text(frequency_name, "Frequency / MHz");
  lv_obj_set_style_text_color(frequency_name, current_theme.text_secondary, 0);
  lv_obj_align(frequency_name, LV_ALIGN_TOP_LEFT, 0, -4);
  lv_obj_set_style_max_width(s_config_menu.val_labels[0], ui_screen_w() - 54, 0);
  lv_obj_set_style_text_font(s_config_menu.val_labels[0], &lv_font_montserrat_16, 0);
  lv_obj_align(s_config_menu.val_labels[0], LV_ALIGN_BOTTOM_MID, 0, 2);
  lv_obj_t *limit_row = s_config_menu.items[2];
  lv_obj_set_height(limit_row, 66);
  s_config_level = control_skin_progress_create(limit_row);
  lv_obj_add_flag(s_config_level, LV_OBJ_FLAG_FLOATING);
  lv_obj_set_size(s_config_level, lv_pct(100), 6);
  lv_obj_align(s_config_level, LV_ALIGN_BOTTOM_MID, 0, 7);
  lv_bar_set_range(s_config_level, SUBGHZ_RAW_RSSI_MIN, SUBGHZ_RAW_RSSI_MAX);
  lv_obj_set_style_bg_color(s_config_level, current_theme.screen_base, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s_config_level, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_border_width(s_config_level, 1, LV_PART_MAIN);
  lv_obj_set_style_border_color(s_config_level, current_theme.border_accent, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s_config_level, LV_OPA_COVER, LV_PART_INDICATOR);
  s_config_help = make_label(s_config_panel, "", current_theme.text_secondary);
  lv_obj_set_width(s_config_help, ui_screen_w() - 2 * CONTENT_PAD);
  lv_obj_set_height(s_config_help, RAW_CONFIG_HELP_H);
  lv_obj_align(s_config_help, LV_ALIGN_BOTTOM_LEFT, CONTENT_PAD, 0);
  refresh_config();
  update_hint();
}

static void close_config(void) {
  s_config_open = false;
  lv_obj_delete(s_config_panel);
  s_config_panel = NULL;
  lv_obj_remove_flag(s_content, LV_OBJ_FLAG_HIDDEN);
  if (s_radio_changed) {
    subghz_settings_set_freq(s_config.freq);
    subghz_settings_set_radio(&s_config.radio);
    stop_rx();
    s_restart_pending = true;
    lv_label_set_text(s_status, "Retuning...");
  }
  update_hint();
}

static void config_input(const input_event_t *event) {
  bool press = event->action == INPUT_ACTION_PRESS;
  bool nav = press || event->action == INPUT_ACTION_REPEAT;
  if (press && (event->button == INPUT_BTN_BACK || event->button == INPUT_BTN_OK)) {
    close_config();
    return;
  }
  if (!nav)
    return;
  if (event->button == INPUT_BTN_UP || event->button == INPUT_BTN_DOWN) {
    s_config_field =
        (s_config_field + RAW_CONFIG_FIELDS + (event->button == INPUT_BTN_UP ? -1 : 1)) %
        RAW_CONFIG_FIELDS;
  } else if (event->button == INPUT_BTN_LEFT || event->button == INPUT_BTN_RIGHT) {
    int direction = event->button == INPUT_BTN_LEFT ? -1 : 1;
    if (s_recording && s_config_field < 2) {
      refresh_config();
      return;
    }
    if (s_config_field == 0) {
      size_t count, index = 0;
      const uint32_t *frequencies = subghz_settings_get_frequencies(&count);
      if (!count)
        return;
      for (size_t i = 0; i < count; ++i)
        if (frequencies[i] == s_config.freq)
          index = i;
      for (size_t attempts = 0; attempts < count; ++attempts) {
        index = direction < 0 ? (index + count - 1) % count : (index + 1) % count;
        if (frequencies[index]) {
          s_config.freq = frequencies[index];
          s_radio_changed = true;
          break;
        }
      }
    } else if (s_config_field == 1) {
      unsigned index = 0;
      for (unsigned i = 0; i < RAW_PRESET_COUNT; ++i)
        if (RAW_PRESETS[i] == s_config.preset)
          index = i;
      index = (index + RAW_PRESET_COUNT + direction) % RAW_PRESET_COUNT;
      cc1101_radio_config_t radio;
      if (cc1101_config_from_preset(RAW_PRESETS[index], &radio) == ESP_OK) {
        s_config.preset = RAW_PRESETS[index];
        s_config.radio = radio;
        s_config.has_custom_radio = false;
        s_radio_changed = true;
      }
    } else {
      int threshold = s_config.raw_rssi_threshold_dbm;
      if (threshold == SUBGHZ_RAW_RSSI_OFF)
        threshold = direction > 0 ? SUBGHZ_RAW_RSSI_MIN : SUBGHZ_RAW_RSSI_MAX;
      else {
        threshold += direction * RAW_LIMIT_STEP_DB;
        if (threshold < SUBGHZ_RAW_RSSI_MIN || threshold > SUBGHZ_RAW_RSSI_MAX)
          threshold = SUBGHZ_RAW_RSSI_OFF;
      }
      if (subghz_receiver_raw_set_threshold(threshold) == ESP_OK) {
        s_config.raw_rssi_threshold_dbm = threshold;
        subghz_settings_set_raw_rssi_threshold(threshold);
      }
    }
  }
  refresh_config();
  ui_feedback(UI_FB_NAV);
}

static void format_key(void) {
  char key[SUBGHZ_KEY_TEXT_SIZE];
  size_t length = 0;
  for (const char *cursor = s_result.data.key_text; *cursor && length < sizeof(key) - 1; ++cursor) {
    if (*cursor != ' ' && *cursor != '\t' && *cursor != '\r' && *cursor != '\n')
      key[length++] = *cursor;
  }
  key[length] = '\0';
  if (length == 0) {
    snprintf(
        key, sizeof(key), "%0*lX", RAW_VALUE_HEX_DIGITS, (unsigned long)s_result.data.raw_value);
    length = strlen(key);
  }
  size_t digits = (s_result.data.bit_count + HEX_BITS_PER_DIGIT - 1) / HEX_BITS_PER_DIGIT;
  if (digits == 0)
    digits = 1;
  const char *start = key;
  while (length > digits && *start == '0') {
    ++start;
    --length;
  }
  snprintf(s_card_sub, sizeof(s_card_sub), "Key: %s", start);
}

static void show_result(void) {
  if (s_config_panel) {
    lv_obj_delete(s_config_panel);
    s_config_panel = NULL;
    s_config_open = false;
  }
  stop_rx();
  lv_obj_delete(s_content);
  s_content = NULL;
  s_graph = s_trace = s_status = s_freq = s_rssi = s_stats = NULL;
  char frequency[FREQUENCY_TEXT_SIZE];
  fmt_mhz(s_result.freq, frequency, sizeof(frequency));
  if (s_result.decoded) {
    snprintf(s_card_title,
             sizeof(s_card_title),
             "%s / %u bits",
             s_result.data.protocol_name,
             (unsigned)s_result.data.bit_count);
    format_key();
  } else {
    snprintf(s_card_title, sizeof(s_card_title), "RAW / Unknown protocol");
    snprintf(s_card_sub, sizeof(s_card_sub), "Raw waveform captured");
  }
  snprintf(s_card_value,
           sizeof(s_card_value),
           "%s / %lu pulses%s",
           frequency,
           (unsigned long)s_result.pulse_count,
           s_result.is_limited ? " / LIMITED" : "");
  capture_result_cfg_t config = {
      .accent = current_theme.border_accent,
      .card_icon = "/assets/icons/graphic_eq.bin",
      .card_title = s_card_title,
      .full_width_text = true,
      .card_sub = s_card_sub,
      .card_value = s_card_value,
      .primary_label = "Send",
      .again_label = "Capture again",
  };
  s_cr = capture_result_create(s_screen, &config);
  s_options = true;
  ui_chrome_footer_set_text(s_hint, "UP/DOWN  OK select  BACK");
  ESP_LOGI(TAG,
           "Capture analyzed: %lu pulses, %lu blocks, %lu matches%s",
           (unsigned long)s_result.pulse_count,
           (unsigned long)s_result.frame_count,
           (unsigned long)s_result.matching_frames,
           s_result.is_limited ? " (limited)" : "");
  ui_feedback(UI_FB_READ);
}

static void read_tick_cb(lv_timer_t *timer) {
  (void)timer;
  if (lv_screen_active() != s_screen) {
    ui_subghz_read_stop();
    return;
  }
  if (s_options)
    return;
  if (s_restart_pending) {
    if (subghz_receiver_is_running())
      return;
    subghz_receiver_discard();
    s_restart_pending = false;
    esp_err_t error =
        subghz_receiver_start_raw(&s_config.radio, s_config.freq, s_config.raw_rssi_threshold_dbm);
    s_owns_rx = error == ESP_OK;
    s_has_rx_error = error != ESP_OK;
    if (s_has_rx_error)
      lv_label_set_text(s_status, "Cannot start reception / BACK");
    return;
  }
  if (subghz_receiver_get_result(&s_result)) {
    show_result();
    return;
  }
  if (s_has_rx_error)
    return;
  if (subghz_receiver_get_error() != ESP_OK) {
    s_has_rx_error = true;
    stop_rx();
    lv_label_set_text(s_status, "Capture failed / BACK to exit");
    return;
  }
  subghz_rx_progress_t progress;
  if (!subghz_receiver_get_progress(&progress))
    return;
  lv_label_set_text(s_status,
                    !s_recording             ? "Ready"
                    : s_finishing            ? "Finishing..."
                    : progress.raw_gate_open ? "Recording"
                                             : "Paused / below RSSI limit");
  if (s_finishing && !subghz_receiver_is_running()) {
    s_finishing = s_recording = false;
    s_restart_pending = true;
    notify(NOTIFY_INFO, "No pulses recorded");
    update_hint();
    return;
  }
  if (s_config_open)
    return;
  char frequency[FREQUENCY_TEXT_SIZE];
  fmt_mhz(progress.frequency_hz, frequency, sizeof(frequency));
  lv_label_set_text(s_freq, frequency);
  uint32_t rssi_count = LV_MIN(progress.rssi_count, SUBGHZ_RX_RSSI_SAMPLES);
  if (rssi_count)
    lv_label_set_text_fmt(s_rssi, "%d dBm", (int)progress.rssi_dbm[rssi_count - 1]);
  else
    lv_label_set_text(s_rssi, "-- dBm");
  uint32_t seconds = progress.elapsed_ms / MS_PER_SECOND;
  lv_label_set_text_fmt(s_stats,
                        "%lu pulses  |  %02lu:%02lu:%02lu",
                        (unsigned long)progress.pulse_count,
                        (unsigned long)(seconds / SECONDS_PER_HOUR),
                        (unsigned long)(seconds / SECONDS_PER_MINUTE % SECONDS_PER_MINUTE),
                        (unsigned long)(seconds % SECONDS_PER_MINUTE));
  draw_rssi(&progress);
}

static void send_current(void) {
  if (s_saved) {
    ui_subghz_send_select(s_result.save_name);
  } else {
    esp_err_t error = ui_subghz_send_capture(s_result.seq);
    if (error != ESP_OK) {
      ESP_LOGE(TAG, "Cannot prepare capture: %s", esp_err_to_name(error));
      led_signal_error();
      notify(NOTIFY_WARNING, "Cannot prepare signal for sending");
      return;
    }
  }
  ui_switch_screen(SCREEN_SUBGHZ_SEND);
}

static void save_name_submit(const char *name, void *context) {
  (void)context;
  esp_err_t err = subghz_receiver_save(s_result.seq, name);
  if (err == ESP_OK) {
    snprintf(s_result.save_name, sizeof(s_result.save_name), "%s", name);
    s_saved = true;
    capture_result_mark_saved(&s_cr);
    ESP_LOGI(TAG, "Capture saved: %s", name);
    led_signal_info();
    ui_feedback(UI_FB_WRITE);
    notify(NOTIFY_SAVED, "Saved to SD");
  } else {
    ESP_LOGE(TAG, "Capture save failed: %s", esp_err_to_name(err));
    led_signal_error();
    if (err == ESP_ERR_NOT_FOUND) {
      notify(NOTIFY_WARNING, "Capture no longer available");
      return;
    }
    notify(NOTIFY_WARNING,
           err == ESP_ERR_INVALID_STATE ? "Name exists; choose another"
                                        : "Capture not saved; check SD");
    keyboard_open_filename(
        "Signal name (without .sub)", name, sizeof(s_result.save_name) - 1, save_name_submit);
  }
}

static void subghz_read_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  const bool nav = press || (ev->action == INPUT_ACTION_REPEAT);

  if (s_config_open) {
    config_input(ev);
    return;
  }
  if (ev->button == INPUT_BTN_BACK) {
    if (press) {
      stop_rx();
      ui_switch_screen(SCREEN_SUBGHZ_MENU);
    }
    return;
  }

  if (!s_options) {
    if (press && ev->button == INPUT_BTN_LEFT)
      open_config();
    if (press && ev->button == INPUT_BTN_OK && !s_restart_pending && !s_has_rx_error &&
        !s_finishing) {
      if (!s_recording) {
        if (subghz_receiver_raw_record() == ESP_OK)
          s_recording = true;
      } else {
        subghz_receiver_finish();
        s_finishing = true;
      }
      update_hint();
    }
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
        switch (capture_result_selected(&s_cr)) {
          case CAP_ACT_PRIMARY:
            send_current();
            break;
          case CAP_ACT_SAVE:
            if (!s_result.save_name[0]) {
              notify(NOTIFY_WARNING, "Capture not saved; check SD");
              break;
            }
            if (!s_saved)
              keyboard_open_filename("Signal name (without .sub)",
                                     s_result.save_name,
                                     sizeof(s_result.save_name) - 1,
                                     save_name_submit);
            break;
          case CAP_ACT_AGAIN:
            ui_subghz_read_open();
            return;
          case CAP_ACT_DISCARD:
            stop_rx();
            ui_switch_screen(SCREEN_SUBGHZ_MENU);
            return;
          default:
            break;
        }
      }
      break;
    default:
      break;
  }
}

void ui_subghz_read_stop(void) {
  if (!s_is_raw) {
    ui_subghz_single_read_stop();
    return;
  }
  stop_rx();
  subghz_receiver_discard();
  if (s_tick_timer != NULL) {
    lv_timer_delete(s_tick_timer);
    s_tick_timer = NULL;
  }
}
