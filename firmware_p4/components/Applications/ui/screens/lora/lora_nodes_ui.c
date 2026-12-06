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

#include "lora_nodes_ui.h"

#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "control_skin_ui.h"
#include "lora_session.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "ui_metrics.h"
#include "ui_semantic.h"
#include "ui_theme.h"

#define POLL_MS        2000
#define MAP_PINS       6
#define MAP_PIN_SIZE   26
#define MAP_CARD_H     58
#define ROW_LIMIT      4
#define ROW_H          48
#define ROW_GAP        6
#define CONTENT_TOP    86
#define PAGE_NOTE_H    20
#define SIDE_PAD       10
#define DETAIL_TOP     92
#define DETAIL_MAX_H   132
#define DETAIL_NOTE_H  32
#define SECONDS_MINUTE 60u
#define SECONDS_HOUR   3600u
#define SECONDS_DAY    86400u

static const char *TAG = "LORA_NODES_UI";

/* Bounded view snapshots live in PSRAM; only visible rows have LVGL widgets. */
EXT_RAM_BSS_ATTR static lora_node_t s_nodes[LORA_NODE_CAPACITY];
EXT_RAM_BSS_ATTR static lora_node_t s_pending[LORA_NODE_CAPACITY];
static uint16_t s_count;
static uint16_t s_selected;
static uint16_t s_online;
static uint8_t s_visible;
static bool s_is_detail;
static bool s_is_map;
static uint8_t s_map_slots;
static bool s_is_delayed;
static bool s_is_missing;
static lora_node_t s_detail_node;
static lora_proto_t s_protocol;
static lv_timer_t *s_poll;
static lv_obj_t *s_root;
static lv_obj_t *s_title;
static lv_obj_t *s_map;
static lv_obj_t *s_map_graph;
static lv_obj_t *s_map_self;
static lv_obj_t *s_map_name;
static lv_obj_t *s_map_meta;
static lv_obj_t *s_map_pins[MAP_PINS];
static lv_obj_t *s_map_numbers[MAP_PINS];
static lv_obj_t *s_map_dots[MAP_PINS];
static lv_obj_t *s_map_links[MAP_PINS];
static lv_point_precise_t s_map_points[MAP_PINS][2];
static lv_obj_t *s_summary;
static lv_obj_t *s_counter;
static lv_obj_t *s_empty;
static lv_obj_t *s_list;
static lv_obj_t *s_detail;
static lv_obj_t *s_detail_name;
static lv_obj_t *s_identity;
static lv_obj_t *s_detail_note;
static lv_obj_t *s_values[4];
static lv_obj_t *s_rows[ROW_LIMIT];
static lv_obj_t *s_names[ROW_LIMIT];
static lv_obj_t *s_meta[ROW_LIMIT];
static lv_obj_t *s_states[ROW_LIMIT];
static lv_obj_t *s_dots[ROW_LIMIT];
static lv_obj_t *s_track;
static lv_obj_t *s_thumb;
static control_skin_action_t s_actions[CONTROL_SKIN_FOOTER_ACTIONS];

static bool is_recent(const lora_node_t *node) {
  return node->has_seen && node->seen_age_s < LORA_NODE_RECENT_S;
}

static const char *presence(const lora_node_t *node) {
  return is_recent(node) ? "ONLINE" : node->has_seen ? "QUIET" : "UNKNOWN";
}

static bool same_node(const lora_node_t *a, const lora_node_t *b) {
  return a->identity_len != 0 && a->identity_len == b->identity_len &&
         memcmp(a->identity, b->identity, a->identity_len) == 0;
}

static void format_age(const lora_node_t *node, char *out, size_t size) {
  uint32_t age = node->seen_age_s;
  if (!node->has_seen)
    snprintf(out, size, "Not seen yet");
  else if (age < SECONDS_MINUTE)
    snprintf(out, size, "Just now");
  else if (age < SECONDS_HOUR)
    snprintf(out, size, "%lum ago", (unsigned long)(age / SECONDS_MINUTE));
  else if (age < SECONDS_DAY)
    snprintf(out, size, "%luh ago", (unsigned long)(age / SECONDS_HOUR));
  else
    snprintf(out, size, "%lud ago", (unsigned long)(age / SECONDS_DAY));
}

static lv_obj_t *
label(lv_obj_t *parent, int x, int y, int width, const lv_font_t *font, lv_color_t color) {
  lv_obj_t *obj = lv_label_create(parent);
  lv_obj_set_pos(obj, x, y);
  lv_obj_set_width(obj, width);
  lv_obj_set_height(obj, lv_font_get_line_height(font));
  lv_label_set_long_mode(obj, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_font(obj, font, 0);
  lv_obj_set_style_text_color(obj, color, 0);
  return obj;
}

static lv_obj_t *panel(lv_obj_t *parent, int x, int y, int width, int height) {
  lv_obj_t *obj = lv_obj_create(parent);
  lv_obj_set_pos(obj, x, y);
  lv_obj_set_size(obj, width, height);
  lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_pad_all(obj, 0, 0);
  lv_obj_set_style_border_width(obj, 0, 0);
  lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
  return obj;
}

static void set_visible(lv_obj_t *object, bool visible) {
  if (visible)
    lv_obj_remove_flag(object, LV_OBJ_FLAG_HIDDEN);
  else
    lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
}

static void render_map(void) {
  lv_obj_update_layout(s_map_graph);
  unsigned first = s_selected / s_map_slots * s_map_slots;
  int width = lv_obj_get_width(s_map_graph);
  int height = lv_obj_get_height(s_map_graph);
  int cx = width / 2;
  int cy = height / 2;
  static const int8_t x_percent[MAP_PINS] = {-36, 0, 36, 36, 0, -36};
  static const int8_t y_percent[MAP_PINS] = {-26, -34, -26, 26, 34, 26};
  static const int8_t wide_x[4] = {-33, 33, 33, -33};
  static const int8_t wide_y[4] = {-26, -26, 26, 26};
  bool is_wide = ui_screen_w() > ui_screen_h();
  lv_obj_set_pos(s_map_self, cx - MAP_PIN_SIZE / 2, cy - MAP_PIN_SIZE / 2);
  for (unsigned pin = 0; pin < MAP_PINS; ++pin) {
    unsigned index = first + pin;
    bool visible = pin < s_map_slots && index < s_count;
    set_visible(s_map_pins[pin], visible);
    set_visible(s_map_links[pin], visible && s_nodes[index < s_count ? index : 0].has_seen);
    if (!visible)
      continue;
    const lora_node_t *node = &s_nodes[index];
    int x = cx + width * (is_wide ? wide_x[pin] : x_percent[pin]) / 100;
    int y = cy + height * (is_wide ? wide_y[pin] : y_percent[pin]) / 100;
    bool selected = index == s_selected;
    lv_obj_set_pos(s_map_pins[pin], x - MAP_PIN_SIZE / 2, y - MAP_PIN_SIZE / 2);
    lv_label_set_text_fmt(s_map_numbers[pin], "%u", index + 1);
    lv_obj_set_style_border_color(s_map_pins[pin],
                                  selected         ? current_theme.border_accent
                                  : node->has_seen ? current_theme.text_secondary
                                                   : current_theme.border_inactive,
                                  0);
    lv_obj_set_style_border_width(s_map_pins[pin], selected ? 2 : 1, 0);
    lv_obj_set_style_shadow_width(s_map_pins[pin], selected ? 8 : 0, 0);
    lv_obj_set_style_bg_color(s_map_dots[pin],
                              is_recent(node) && !s_is_delayed ? lv_color_hex(UI_COL_SUCCESS)
                                                               : current_theme.text_secondary,
                              0);
    s_map_points[pin][0] = (lv_point_precise_t){cx, cy};
    s_map_points[pin][1] = (lv_point_precise_t){x, y};
    lv_line_set_points(s_map_links[pin], s_map_points[pin], 2);
    lv_obj_set_style_line_color(
        s_map_links[pin], selected ? current_theme.border_accent : current_theme.text_secondary, 0);
    lv_obj_set_style_line_opa(s_map_links[pin], selected ? LV_OPA_COVER : LV_OPA_40, 0);
  }
  if (s_count) {
    const lora_node_t *node = &s_nodes[s_selected];
    char age[24];
    format_age(node, age, sizeof(age));
    lv_label_set_text(s_map_name, node->name[0] ? node->name : "Unnamed node");
    lv_label_set_text_fmt(s_map_meta, "%s\n%s", s_is_delayed ? "UNKNOWN" : presence(node), age);
  } else {
    lv_label_set_text(s_map_name, "No nodes yet");
    lv_label_set_text(s_map_meta, "Listening...");
  }
}

static void create_map(lv_obj_t *parent) {
  int width = ui_screen_w();
  int height = ui_screen_h() - UI_CHROME_FOOTER_H - PAGE_NOTE_H - CONTENT_TOP;
  bool is_wide = ui_screen_w() > ui_screen_h();
  s_map_slots = is_wide ? 4 : MAP_PINS;
  s_map = panel(parent, SIDE_PAD, CONTENT_TOP, width - 2 * SIDE_PAD, height);
  int graph_w = is_wide ? width * 3 / 5 - SIDE_PAD : width - 2 * SIDE_PAD;
  int graph_h = is_wide ? height : height - MAP_CARD_H - ROW_GAP;
  s_map_graph = panel(s_map, 0, 0, graph_w, graph_h);
  for (unsigned i = 0; i < 2; ++i) {
    int diameter = LV_MIN(graph_w, graph_h) * (i ? 9 : 6) / 10;
    lv_obj_t *ring =
        panel(s_map_graph, (graph_w - diameter) / 2, (graph_h - diameter) / 2, diameter, diameter);
    lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(ring, 1, 0);
    lv_obj_set_style_border_color(ring, current_theme.border_accent, 0);
    lv_obj_set_style_border_opa(ring, LV_OPA_20, 0);
  }
  for (unsigned i = 0; i < MAP_PINS; ++i) {
    s_map_links[i] = lv_line_create(s_map_graph);
    lv_obj_set_pos(s_map_links[i], 0, 0);
    lv_obj_set_style_line_width(s_map_links[i], 1, 0);
    lv_obj_set_style_line_dash_width(s_map_links[i], 3, 0);
    lv_obj_set_style_line_dash_gap(s_map_links[i], 3, 0);
  }
  s_map_self = panel(s_map_graph, 0, 0, MAP_PIN_SIZE, MAP_PIN_SIZE);
  lv_obj_set_style_radius(s_map_self, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(s_map_self, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(s_map_self, current_theme.bg_item_bot, 0);
  lv_obj_set_style_border_color(s_map_self, current_theme.border_accent, 0);
  lv_obj_set_style_border_width(s_map_self, 2, 0);
  lv_obj_t *you =
      label(s_map_self, 0, 0, MAP_PIN_SIZE - 2, &lv_font_montserrat_12, current_theme.text_main);
  lv_label_set_text(you, "HB");
  lv_obj_set_style_text_align(you, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_center(you);
  for (unsigned i = 0; i < MAP_PINS; ++i) {
    s_map_pins[i] = panel(s_map_graph, 0, 0, MAP_PIN_SIZE, MAP_PIN_SIZE);
    lv_obj_set_style_radius(s_map_pins[i], LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_map_pins[i], current_theme.bg_item_bot, 0);
    lv_obj_set_style_bg_opa(s_map_pins[i], LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_color(s_map_pins[i], current_theme.border_accent, 0);
    lv_obj_set_style_shadow_opa(s_map_pins[i], LV_OPA_30, 0);
    s_map_numbers[i] = label(
        s_map_pins[i], 0, 0, MAP_PIN_SIZE - 2, &lv_font_montserrat_12, current_theme.text_main);
    lv_obj_set_style_text_align(s_map_numbers[i], LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(s_map_numbers[i]);
    s_map_dots[i] = panel(s_map_pins[i], MAP_PIN_SIZE - 8, 2, 4, 4);
    lv_obj_set_style_radius(s_map_dots[i], LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_map_dots[i], LV_OPA_COVER, 0);
  }
  int card_x = is_wide ? graph_w + ROW_GAP : 0;
  int card_y = is_wide ? 0 : graph_h + ROW_GAP;
  int card_w = is_wide ? width - 2 * SIDE_PAD - card_x : graph_w;
  int card_h = is_wide ? height : MAP_CARD_H;
  lv_obj_t *card = panel(s_map, card_x, card_y, card_w, card_h);
  control_skin_surface_init(card, card_h);
  s_map_name = label(card, 8, 5, card_w - 16, &lv_font_montserrat_14, current_theme.text_main);
  s_map_meta =
      label(card, 8, 25, card_w - 16, &lv_font_montserrat_12, current_theme.text_secondary);
  lv_label_set_long_mode(s_map_meta, LV_LABEL_LONG_WRAP);
  lv_obj_set_height(s_map_meta, 30);
}

static void render(void) {
  if (s_root == NULL)
    return;
  const char *protocol = s_protocol == LORA_PROTO_MESHCORE ? "MeshCore" : "Meshtastic";
  lv_label_set_text_fmt(s_summary, "%s  /  %u online", protocol, s_online);
  if (s_is_delayed)
    lv_label_set_text(s_summary, "Refresh delayed - retrying");
  lv_label_set_text(s_title, s_is_map ? "Node map" : "Nodes");
  set_visible(s_map, s_is_map && !s_is_detail);
  set_visible(s_list, !s_is_detail && !s_is_map && s_count != 0);
  set_visible(s_detail, s_is_detail);
  set_visible(s_empty, !s_is_detail && !s_is_map && s_count == 0);
  if (s_count == 0)
    lv_label_set_text(s_empty,
                      s_is_delayed ? "Nodes unavailable\nRetrying automatically..."
                                   : "Listening for nodes\nNew peers appear here");
  control_skin_action_set(&s_actions[0],
                          s_is_detail ? CONTROL_GLYPH_VERTICAL : CONTROL_GLYPH_LEFT,
                          s_is_detail ? "Browse"
                          : s_is_map  ? "List"
                                      : "Map");
  control_skin_action_set(
      &s_actions[1], CONTROL_GLYPH_OK, s_is_detail ? (s_is_map ? "Map" : "List") : "Details");
  control_skin_action_set(
      &s_actions[2], CONTROL_GLYPH_BACK, s_is_detail ? (s_is_map ? "Map" : "List") : "Mesh");
  control_skin_action_state(&s_actions[1],
                            s_count || s_is_detail ? CONTROL_SKIN_REST : CONTROL_SKIN_DISABLED);
  if (s_is_detail) {
    const lora_node_t *node = &s_detail_node;
    lv_label_set_text(s_detail_name, node->name[0] ? node->name : "Unnamed node");
    lv_label_set_text_fmt(s_identity,
                          "%s %02X%02X%02X%02X%s",
                          node->identity_len == 4 ? "ID" : "Key",
                          node->identity[0],
                          node->identity[1],
                          node->identity[2],
                          node->identity[3],
                          node->identity_len > 4 ? "..." : "");
    char age[24];
    format_age(node, age, sizeof(age));
    lv_label_set_text(s_values[0],
                      s_is_missing   ? "REMOVED"
                      : s_is_delayed ? "UNKNOWN"
                                     : presence(node));
    lv_label_set_text(s_values[1], age);
    if (node->has_rf) {
      lv_label_set_text_fmt(s_values[2], "%d dBm", node->rssi);
      char snr[24];
      snprintf(snr, sizeof(snr), "%.1f dB", (double)node->snr);
      lv_label_set_text(s_values[3], snr);
    } else {
      lv_label_set_text(s_values[2], "--");
      lv_label_set_text(s_values[3], "--");
    }
    lv_obj_set_style_text_color(s_values[0],
                                is_recent(node) && !s_is_missing && !s_is_delayed
                                    ? current_theme.text_main
                                    : current_theme.text_secondary,
                                0);
    lv_label_set_text(s_detail_note,
                      s_is_missing
                          ? "Node removed from contacts.\nBACK returns to the list."
                          : "Online = heard within 15 min.\nRF values are the received hop.");
    lv_label_set_text(s_counter, "");
    return;
  }
  if (s_is_map) {
    render_map();
    lv_label_set_text_fmt(s_counter,
                          "%s  %u/%u  -  schematic",
                          LV_SYMBOL_UP LV_SYMBOL_DOWN,
                          s_count ? s_selected + 1 : 0,
                          s_count);
    return;
  }
  unsigned first = s_selected / s_visible * s_visible;
  for (unsigned row = 0; row < s_visible; ++row) {
    unsigned index = first + row;
    set_visible(s_rows[row], index < s_count);
    if (index >= s_count)
      continue;
    const lora_node_t *node = &s_nodes[index];
    bool is_selected = index == s_selected;
    control_skin_surface_state(s_rows[row], is_selected ? CONTROL_SKIN_FOCUS : CONTROL_SKIN_REST);
    lv_label_set_text(s_names[row], node->name[0] ? node->name : "Unnamed node");
    char age[24];
    format_age(node, age, sizeof(age));
    lv_label_set_text(s_meta[row], age);
    lv_label_set_text(s_states[row], s_is_delayed ? "UNKNOWN" : presence(node));
    lv_color_t color = is_recent(node) && !s_is_delayed ? lv_color_hex(UI_COL_SUCCESS)
                                                        : current_theme.text_secondary;
    lv_obj_set_style_text_color(s_states[row],
                                is_recent(node) && !s_is_delayed ? current_theme.text_main
                                                                 : current_theme.text_secondary,
                                0);
    lv_obj_set_style_bg_color(s_dots[row], color, 0);
  }
  if (s_count)
    lv_label_set_text_fmt(s_counter, "%u / %u nodes", s_selected + 1, s_count);
  else
    lv_label_set_text(s_counter, "Matching channel + preset required");
  set_visible(s_track, s_count > s_visible);
  if (s_count > s_visible) {
    int track_h = lv_obj_get_height(s_track);
    int thumb_h = LV_MAX(10, track_h * s_visible / s_count);
    unsigned last_page = (s_count - 1) / s_visible;
    lv_obj_set_height(s_thumb, thumb_h);
    lv_obj_set_y(s_thumb, (track_h - thumb_h) * (first / s_visible) / last_page);
  }
}

static void poll(lv_timer_t *timer) {
  (void)timer;
  uint16_t total = 0;
  esp_err_t error = lora_session_nodes_snapshot(0, NULL, &total);
  if (error != ESP_OK || total > LORA_NODE_CAPACITY) {
    s_is_delayed = true;
    render();
    return;
  }
  uint16_t found = 0;
  int selected = -1;
  const lora_node_t *previous = s_is_detail ? &s_detail_node
                                : s_count   ? &s_nodes[s_selected]
                                            : NULL;
  for (uint16_t i = 0; i < total; ++i) {
    uint16_t current_total;
    error = lora_session_nodes_snapshot(i, &s_pending[i], &current_total);
    if (error != ESP_OK || current_total != total) {
      s_is_delayed = true;
      render();
      return;
    }
    for (uint16_t j = 0; j < i; ++j) {
      if (same_node(&s_pending[i], &s_pending[j])) {
        s_is_delayed = true;
        render();
        return;
      }
    }
    if (previous != NULL && same_node(previous, &s_pending[i]))
      selected = i;
    if (is_recent(&s_pending[i]))
      ++found;
  }
  s_is_delayed = false;
  s_is_missing = s_is_detail && selected < 0;
  if (selected >= 0)
    s_selected = (uint16_t)selected;
  else if (s_selected >= total)
    s_selected = total ? total - 1 : 0;
  memcpy(s_nodes, s_pending, total * sizeof(*s_nodes));
  s_count = total;
  s_online = found;
  if (s_is_detail && !s_is_missing)
    s_detail_node = s_nodes[s_selected];
  render();
}

void lora_nodes_ui_close(void) {
  if (s_poll != NULL) {
    lv_timer_delete(s_poll);
    s_poll = NULL;
  }
  s_root = NULL;
}

static void deleted(lv_event_t *event) {
  if (lv_event_get_target(event) == s_root)
    lora_nodes_ui_close();
}

void lora_nodes_ui_create(lv_obj_t *parent, lora_proto_t protocol) {
  lora_nodes_ui_close();
  s_root = parent;
  s_protocol = protocol;
  s_count = s_selected = s_online = 0;
  s_is_detail = s_is_map = s_is_delayed = s_is_missing = false;
  int width = ui_screen_w();
  int height = ui_screen_h();
  ui_chrome_header(parent, "LoRa / Nodes", NULL);
  s_title = label(parent,
                  SIDE_PAD,
                  UI_CHROME_HEADER_H + 3,
                  width - 2 * SIDE_PAD,
                  &lv_font_montserrat_16,
                  current_theme.text_main);
  lv_label_set_text(s_title, "Nodes");
  s_summary = label(parent,
                    SIDE_PAD,
                    UI_CHROME_HEADER_H + 25,
                    width - 2 * SIDE_PAD,
                    &lv_font_montserrat_12,
                    current_theme.text_secondary);
  int list_h = height - UI_CHROME_FOOTER_H - PAGE_NOTE_H - CONTENT_TOP;
  s_visible = LV_MIN(ROW_LIMIT, LV_MAX(1, (list_h + ROW_GAP) / (ROW_H + ROW_GAP)));
  s_list = panel(parent, 0, CONTENT_TOP, width, list_h);
  for (unsigned i = 0; i < s_visible; ++i) {
    int row_width = width - 3 * SIDE_PAD;
    s_rows[i] = panel(s_list, SIDE_PAD, i * (ROW_H + ROW_GAP), row_width, ROW_H);
    control_skin_surface_init(s_rows[i], ROW_H);
    s_dots[i] = panel(s_rows[i], 10, 11, 6, 6);
    lv_obj_set_style_bg_opa(s_dots[i], LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_dots[i], LV_RADIUS_CIRCLE, 0);
    s_names[i] =
        label(s_rows[i], 24, 5, row_width - 36, &lv_font_montserrat_14, current_theme.text_main);
    s_meta[i] = label(
        s_rows[i], 10, 27, row_width - 104, &lv_font_montserrat_12, current_theme.text_secondary);
    s_states[i] = label(
        s_rows[i], row_width - 91, 27, 80, &lv_font_montserrat_12, current_theme.border_accent);
    lv_obj_set_style_text_align(s_states[i], LV_TEXT_ALIGN_RIGHT, 0);
  }
  s_track = panel(s_list, width - 10, 0, 5, s_visible * (ROW_H + ROW_GAP) - ROW_GAP);
  int track_h = s_visible * (ROW_H + ROW_GAP) - ROW_GAP;
  for (int y = 2; y < track_h; y += 6) {
    lv_obj_t *dot = panel(s_track, 2, y, 1, 2);
    lv_obj_set_style_bg_color(dot, current_theme.text_secondary, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_50, 0);
  }
  s_thumb = panel(s_track, 0, 0, 5, 14);
  lv_obj_set_style_radius(s_thumb, 2, 0);
  lv_obj_set_style_bg_color(s_thumb, current_theme.border_accent, 0);
  lv_obj_set_style_bg_opa(s_thumb, LV_OPA_COVER, 0);
  s_counter = label(parent,
                    SIDE_PAD,
                    height - UI_CHROME_FOOTER_H - PAGE_NOTE_H,
                    width - 2 * SIDE_PAD,
                    &lv_font_montserrat_12,
                    current_theme.text_secondary);
  lv_obj_set_style_text_align(s_counter, LV_TEXT_ALIGN_CENTER, 0);
  s_empty = label(parent,
                  SIDE_PAD,
                  CONTENT_TOP + 25,
                  width - 2 * SIDE_PAD,
                  &lv_font_montserrat_14,
                  current_theme.text_secondary);
  lv_label_set_long_mode(s_empty, LV_LABEL_LONG_WRAP);
  lv_obj_set_height(s_empty, 42);
  lv_obj_set_style_text_align(s_empty, LV_TEXT_ALIGN_CENTER, 0);
  create_map(parent);
  s_detail =
      panel(parent, 0, UI_CHROME_HEADER_H, width, height - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H);
  lv_obj_set_style_bg_opa(s_detail, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(s_detail, current_theme.screen_base, 0);
  s_detail_name = label(
      s_detail, SIDE_PAD, 4, width - 2 * SIDE_PAD, &lv_font_montserrat_16, current_theme.text_main);
  lv_label_set_long_mode(s_detail_name, LV_LABEL_LONG_SCROLL_CIRCULAR);
  s_identity = label(s_detail,
                     SIDE_PAD,
                     29,
                     width - 2 * SIDE_PAD,
                     &lv_font_montserrat_12,
                     current_theme.text_secondary);
  int card_h = LV_MIN(DETAIL_MAX_H, height - UI_CHROME_FOOTER_H - DETAIL_NOTE_H - DETAIL_TOP);
  lv_obj_t *card =
      panel(s_detail, SIDE_PAD, DETAIL_TOP - UI_CHROME_HEADER_H, width - 2 * SIDE_PAD, card_h);
  control_skin_surface_init(card, card_h);
  const char *captions[] = {"STATUS", "LAST HEARD", "RX RSSI", "RX SNR"};
  int col_width = (width - 2 * SIDE_PAD) / 2;
  for (unsigned i = 0; i < 4; ++i) {
    int x = (i % 2) * col_width + 10;
    int y = (i / 2) * (card_h / 2) + 4;
    lv_obj_t *caption =
        label(card, x, y, col_width - 15, &lv_font_montserrat_12, current_theme.text_secondary);
    lv_label_set_text(caption, captions[i]);
    s_values[i] =
        label(card, x, y + 17, col_width - 15, &lv_font_montserrat_14, current_theme.text_main);
  }
  s_detail_note = label(s_detail,
                        SIDE_PAD,
                        DETAIL_TOP - UI_CHROME_HEADER_H + card_h + 4,
                        width - 2 * SIDE_PAD,
                        &lv_font_montserrat_12,
                        current_theme.text_secondary);
  lv_label_set_long_mode(s_detail_note, LV_LABEL_LONG_WRAP);
  lv_obj_set_height(s_detail_note, DETAIL_NOTE_H - 4);
  control_skin_footer_create(parent, s_actions);
  lv_obj_add_event_cb(parent, deleted, LV_EVENT_DELETE, NULL);
  poll(NULL);
  s_poll = lv_timer_create(poll, POLL_MS, NULL);
  if (s_poll == NULL) {
    ESP_LOGE(TAG, "Node refresh timer unavailable");
    s_is_delayed = true;
    render();
    lv_label_set_text(s_summary, "Refresh unavailable - reopen Nodes");
  }
}

bool lora_nodes_ui_input(const input_event_t *event) {
  if (event == NULL || s_root == NULL)
    return false;
  bool press = event->action == INPUT_ACTION_PRESS;
  bool nav = press || event->action == INPUT_ACTION_REPEAT;
  if (press && !s_is_detail &&
      (event->button == INPUT_BTN_LEFT || event->button == INPUT_BTN_RIGHT)) {
    s_is_map = !s_is_map;
    ui_feedback(UI_FB_SELECT);
    render();
  } else if (nav && s_count && (event->button == INPUT_BTN_UP || event->button == INPUT_BTN_DOWN)) {
    if (event->button == INPUT_BTN_UP && s_selected > 0)
      --s_selected;
    else if (event->button == INPUT_BTN_DOWN && s_selected + 1 < s_count)
      ++s_selected;
    if (s_is_detail) {
      s_detail_node = s_nodes[s_selected];
      s_is_missing = false;
    }
    ui_feedback(UI_FB_NAV);
    render();
  } else if (press && event->button == INPUT_BTN_OK && (s_count || s_is_detail)) {
    s_is_detail = !s_is_detail;
    if (s_is_detail)
      s_detail_node = s_nodes[s_selected];
    s_is_missing = false;
    ui_feedback(UI_FB_SELECT);
    render();
  } else if (press && event->button == INPUT_BTN_BACK) {
    if (!s_is_detail)
      return false;
    s_is_detail = false;
    render();
  }
  return true;
}
