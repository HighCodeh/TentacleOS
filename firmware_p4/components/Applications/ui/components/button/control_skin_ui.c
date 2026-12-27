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

#include "control_skin_ui.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"

#include "ui_chrome.h"
#include "ui_theme.h"

static const char *TAG = "CONTROL_SKIN";

#define SKIN_RADIUS        8
#define SKIN_BORDER        1
#define SKIN_FOCUS_BORDER  2
#define SKIN_HIGHLIGHT_MIX 96
#define SKIN_SHADOW_WIDTH  8
#define SKIN_SHADOW_SPREAD -3
#define TAB_HEIGHT         29
#define TAB_WIDTH          72
#define TAB_CLIP           6
#define TAB_GAP            3
#define TAB_ICON_SIZE      14
#define TAB_TEXT_PAD       3
#define MESSAGE_PAD        9
#define MESSAGE_GAP        4
#define MESSAGE_RADIUS     13
#define MESSAGE_FILL_MIX   45
#define KEY_RADIUS         6

static lv_color_t edge(void) {
  return lv_color_mix(current_theme.text_main, current_theme.border_accent, SKIN_HIGHLIGHT_MIX);
}

static void plain(lv_obj_t *object) {
  lv_obj_remove_flag(object, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_pad_all(object, 0, 0);
  lv_obj_set_style_border_width(object, 0, 0);
  lv_obj_set_style_bg_opa(object, LV_OPA_TRANSP, 0);
}

lv_obj_t *control_skin_message_create(lv_obj_t *parent, bool outgoing, int32_t width) {
  lv_obj_t *row = lv_obj_create(parent);
  if (row == NULL)
    goto cleanup;
  lv_obj_remove_style_all(row);
  lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row,
                        outgoing ? LV_FLEX_ALIGN_END : LV_FLEX_ALIGN_START,
                        LV_FLEX_ALIGN_START,
                        LV_FLEX_ALIGN_START);
  lv_obj_t *bubble = lv_obj_create(row);
  if (bubble == NULL)
    goto cleanup;
  lv_obj_remove_flag(bubble, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(bubble, width, LV_SIZE_CONTENT);
  lv_obj_set_style_pad_all(bubble, MESSAGE_PAD, 0);
  lv_obj_set_style_pad_row(bubble, MESSAGE_GAP, 0);
  lv_obj_set_style_radius(bubble, MESSAGE_RADIUS, 0);
  lv_obj_set_style_bg_opa(bubble, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(
      bubble,
      outgoing
          ? lv_color_mix(current_theme.border_accent, current_theme.bg_primary, MESSAGE_FILL_MIX)
          : current_theme.bg_secondary,
      0);
  lv_obj_set_style_bg_grad_dir(bubble, LV_GRAD_DIR_NONE, 0);
  lv_obj_set_style_border_width(bubble, SKIN_BORDER, 0);
  lv_obj_set_style_border_color(
      bubble, outgoing ? current_theme.border_accent : current_theme.border_inactive, 0);
  lv_obj_set_style_text_color(bubble, current_theme.text_main, 0);
  lv_obj_set_flex_flow(bubble, LV_FLEX_FLOW_COLUMN);
  return bubble;
cleanup:
  if (row != NULL)
    lv_obj_delete(row);
  ESP_LOGE(TAG, "Cannot allocate message surface");
  return NULL;
}

lv_obj_t *control_skin_card_create(lv_obj_t *parent, int32_t width, int32_t height) {
  lv_obj_t *card = lv_obj_create(parent);
  if (card == NULL) {
    ESP_LOGE(TAG, "Cannot allocate card");
    return NULL;
  }
  plain(card);
  lv_obj_set_size(card, width, height);
  control_skin_surface_init(card, height);
  return card;
}

void control_skin_surface_init(lv_obj_t *object, int height) {
  lv_obj_set_style_radius(object, SKIN_RADIUS, 0);
  ui_chrome_gradient(object, current_theme.bg_item_top, current_theme.bg_item_bot, height);
  control_skin_surface_state(object, CONTROL_SKIN_REST);
}

void control_skin_surface_state(lv_obj_t *object, control_skin_state_t state) {
  bool focused = state == CONTROL_SKIN_FOCUS || state == CONTROL_SKIN_PRESSED;
  lv_obj_set_style_border_width(object, focused ? SKIN_FOCUS_BORDER : SKIN_BORDER, 0);
  lv_obj_set_style_border_color(
      object, focused ? current_theme.border_selected : current_theme.border_accent, 0);
  lv_obj_set_style_shadow_width(object, focused ? SKIN_SHADOW_WIDTH : 0, 0);
  lv_obj_set_style_shadow_color(object, current_theme.border_selected, 0);
  lv_obj_set_style_shadow_opa(object, LV_OPA_30, 0);
  lv_obj_set_style_shadow_spread(object, SKIN_SHADOW_SPREAD, 0);
  lv_obj_set_style_opa(object, state == CONTROL_SKIN_DISABLED ? LV_OPA_40 : LV_OPA_COVER, 0);
  lv_obj_set_style_bg_image_opa(
      object, state == CONTROL_SKIN_PRESSED ? LV_OPA_40 : LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(
      object, state == CONTROL_SKIN_PRESSED ? edge() : current_theme.bg_item_top, 0);
}

lv_obj_t *control_skin_icon(lv_obj_t *parent, control_glyph_t glyph, int size, lv_color_t color) {
  lv_obj_t *icon = lv_image_create(parent);
  if (icon == NULL) {
    ESP_LOGE(TAG, "Cannot allocate control glyph");
    return NULL;
  }
  lv_image_set_src(icon, control_glyph_get(glyph, size));
  lv_obj_set_size(icon, size, size);
  lv_image_set_inner_align(icon, LV_IMAGE_ALIGN_CONTAIN);
  lv_obj_set_style_image_recolor(icon, color, 0);
  lv_obj_set_style_image_recolor_opa(icon, LV_OPA_COVER, 0);
  return icon;
}

static void action_resize(lv_event_t *event) {
  lv_obj_t *root = lv_event_get_target(event);
  lv_obj_t *label = lv_event_get_user_data(event);
  lv_obj_t *contents = lv_obj_get_parent(label);
  const int width = lv_obj_get_width(root);
  const bool compact = width < TAB_WIDTH;
  lv_obj_set_flex_flow(contents, compact ? LV_FLEX_FLOW_COLUMN : LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_row(contents, 0, 0);
  lv_obj_set_width(label,
                   LV_MAX(1, width - 2 * TAB_TEXT_PAD - (compact ? 0 : TAB_ICON_SIZE + TAB_GAP)));
  lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
}

control_skin_action_t control_skin_action_create(lv_obj_t *parent, bool primary) {
  control_skin_action_t action = {.primary = primary};
  action.root = lv_obj_create(parent);
  if (action.root == NULL)
    goto cleanup;
  plain(action.root);
  lv_obj_set_size(action.root, TAB_WIDTH, TAB_HEIGHT);
  lv_obj_set_style_radius(action.root, 0, 0);
  action.surface = lv_obj_create(action.root);
  if (action.surface == NULL)
    goto cleanup;
  plain(action.surface);
  lv_obj_set_size(action.surface, lv_pct(100), TAB_HEIGHT + TAB_CLIP);
  if (primary) {
    ui_chrome_gradient(action.surface, edge(), current_theme.border_accent, TAB_HEIGHT + TAB_CLIP);
    lv_obj_set_style_border_color(action.surface, edge(), 0);
    lv_obj_set_style_border_width(action.surface, SKIN_BORDER, 0);
    lv_obj_set_style_radius(action.surface, SKIN_RADIUS, 0);
  } else {
    control_skin_surface_init(action.surface, TAB_HEIGHT + TAB_CLIP);
  }
  lv_obj_t *contents = lv_obj_create(action.root);
  if (contents == NULL)
    goto cleanup;
  plain(contents);
  lv_obj_set_size(contents, lv_pct(100), TAB_HEIGHT);
  lv_obj_set_flex_flow(contents, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_hor(contents, TAB_TEXT_PAD, 0);
  lv_obj_set_style_pad_column(contents, TAB_GAP, 0);
  lv_obj_set_flex_align(contents, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_color_t ink = primary ? current_theme.screen_base : current_theme.text_main;
  action.icon = control_skin_icon(contents, CONTROL_GLYPH_LEFT, TAB_ICON_SIZE, ink);
  if (action.icon == NULL)
    goto cleanup;
  action.label = lv_label_create(contents);
  if (action.label == NULL)
    goto cleanup;
  lv_obj_set_style_text_font(action.label, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(action.label, ink, 0);
  lv_label_set_text(action.label, "");
  lv_label_set_long_mode(action.label, LV_LABEL_LONG_SCROLL_CIRCULAR);
  lv_obj_add_event_cb(action.root, action_resize, LV_EVENT_SIZE_CHANGED, action.label);
  return action;

cleanup:
  ESP_LOGE(TAG, "Cannot allocate control action");
  if (action.root != NULL)
    lv_obj_delete(action.root);
  return (control_skin_action_t){0};
}

void control_skin_action_set(control_skin_action_t *action,
                             control_glyph_t glyph,
                             const char *text) {
  if (action == NULL || action->root == NULL)
    return;
  lv_image_set_src(action->icon, control_glyph_get(glyph, TAB_ICON_SIZE));
  lv_label_set_text(action->label, text != NULL ? text : "");
}

void control_skin_action_state(control_skin_action_t *action, control_skin_state_t state) {
  if (action == NULL || action->root == NULL)
    return;
  lv_obj_set_style_opa(action->root, state == CONTROL_SKIN_DISABLED ? LV_OPA_40 : LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(
      action->surface, state == CONTROL_SKIN_FOCUS ? SKIN_FOCUS_BORDER : SKIN_BORDER, 0);
  lv_obj_set_style_border_color(action->surface,
                                state == CONTROL_SKIN_FOCUS || state == CONTROL_SKIN_PRESSED
                                    ? current_theme.border_selected
                                    : edge(),
                                0);
  lv_obj_set_style_bg_image_opa(
      action->surface, state == CONTROL_SKIN_PRESSED ? LV_OPA_60 : LV_OPA_COVER, 0);
}

void control_skin_keyboard(lv_obj_t *matrix) {
  lv_obj_set_style_outline_width(matrix, 0, LV_PART_MAIN | LV_STATE_FOCUSED);
  lv_obj_set_style_outline_width(matrix, 0, LV_PART_MAIN | LV_STATE_FOCUS_KEY);
  lv_obj_set_style_radius(matrix, KEY_RADIUS, LV_PART_ITEMS);
  lv_obj_set_style_bg_color(matrix, current_theme.bg_item_top, LV_PART_ITEMS);
  lv_obj_set_style_bg_grad_color(matrix, current_theme.bg_item_bot, LV_PART_ITEMS);
  lv_obj_set_style_bg_grad_dir(matrix, LV_GRAD_DIR_VER, LV_PART_ITEMS);
  lv_obj_set_style_border_width(matrix, SKIN_BORDER, LV_PART_ITEMS);
  lv_obj_set_style_border_color(matrix, current_theme.border_accent, LV_PART_ITEMS);
  lv_obj_set_style_text_color(matrix, current_theme.text_main, LV_PART_ITEMS);
  const lv_style_selector_t states[] = {LV_PART_ITEMS | LV_STATE_FOCUS_KEY,
                                        LV_PART_ITEMS | LV_STATE_PRESSED};
  for (unsigned i = 0; i < sizeof(states) / sizeof(states[0]); ++i) {
    lv_obj_set_style_bg_color(matrix, edge(), states[i]);
    lv_obj_set_style_bg_grad_color(matrix, current_theme.border_accent, states[i]);
    lv_obj_set_style_border_width(matrix, SKIN_FOCUS_BORDER, states[i]);
    lv_obj_set_style_border_color(matrix, current_theme.border_selected, states[i]);
    lv_obj_set_style_text_color(matrix, current_theme.screen_base, states[i]);
  }
}

lv_obj_t *control_skin_footer_create(lv_obj_t *parent, control_skin_action_t *actions) {
  if (actions == NULL)
    return NULL;
  memset(actions, 0, sizeof(*actions) * CONTROL_SKIN_FOOTER_ACTIONS);
  lv_obj_t *bar = lv_obj_create(parent);
  if (bar == NULL)
    goto cleanup;
  plain(bar);
  lv_obj_set_size(bar, lv_pct(100), CONTROL_SKIN_FOOTER_H);
  lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_set_style_pad_hor(bar, TAB_CLIP, 0);
  lv_obj_set_style_pad_column(bar, TAB_GAP, 0);
  lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  for (unsigned i = 0; i < CONTROL_SKIN_FOOTER_ACTIONS; ++i) {
    actions[i] = control_skin_action_create(bar, i == 1);
    if (actions[i].root == NULL)
      goto cleanup;
    lv_obj_set_width(actions[i].root, 0);
    lv_obj_set_flex_grow(actions[i].root, 1);
  }
  return bar;

cleanup:
  ESP_LOGE(TAG, "Cannot allocate control footer");
  if (bar != NULL)
    lv_obj_delete(bar);
  memset(actions, 0, sizeof(*actions) * CONTROL_SKIN_FOOTER_ACTIONS);
  return NULL;
}

#define HINT_MAX_PARTS 8
#define HINT_TEXT_SIZE 160

typedef struct {
  const char *token;
  control_glyph_t glyph;
} control_skin_token_t;

typedef struct {
  control_glyph_t glyph;
  const char *start;
  size_t length;
  bool is_hold;
} control_skin_hint_t;

static const control_skin_token_t HINT_TOKENS[] = {
    {"LEFT/RIGHT", CONTROL_GLYPH_HORIZONTAL},
    {"UP/DOWN", CONTROL_GLYPH_VERTICAL},
    {"UP/DN", CONTROL_GLYPH_VERTICAL},
    {"U/D", CONTROL_GLYPH_VERTICAL},
    {"L/R", CONTROL_GLYPH_HORIZONTAL},
    {"<>", CONTROL_GLYPH_HORIZONTAL},
    {LV_SYMBOL_UP LV_SYMBOL_DOWN, CONTROL_GLYPH_VERTICAL},
    {LV_SYMBOL_LEFT LV_SYMBOL_RIGHT, CONTROL_GLYPH_HORIZONTAL},
    {LV_SYMBOL_LEFT "  Back", CONTROL_GLYPH_BACK},
    {LV_SYMBOL_LEFT " BACK", CONTROL_GLYPH_BACK},
    {"BACK", CONTROL_GLYPH_BACK},
    {"LEFT", CONTROL_GLYPH_LEFT},
    {"RIGHT", CONTROL_GLYPH_RIGHT},
    {"DOWN", CONTROL_GLYPH_DOWN},
    {"UP", CONTROL_GLYPH_UP},
    {"OK", CONTROL_GLYPH_OK},
    {"L", CONTROL_GLYPH_LEFT},
    {"R", CONTROL_GLYPH_RIGHT},
    {LV_SYMBOL_LEFT, CONTROL_GLYPH_LEFT},
    {LV_SYMBOL_RIGHT, CONTROL_GLYPH_RIGHT},
    {LV_SYMBOL_UP, CONTROL_GLYPH_UP},
    {LV_SYMBOL_DOWN, CONTROL_GLYPH_DOWN},
    {LV_SYMBOL_OK, CONTROL_GLYPH_OK},
};

static bool separator(char c) {
  return c == ' ' || c == ':' || c == '=' || c == '|' || c == ';';
}

static size_t parse_hint(const char *hint, control_skin_hint_t *parts) {
  size_t count = 0;
  const char *pending = hint;
  for (const char *p = hint; *p && count < HINT_MAX_PARTS; ++p) {
    if (p != hint && !separator(p[-1]))
      continue;
    const control_skin_token_t *match = NULL;
    size_t size = 0;
    for (size_t i = 0; i < sizeof(HINT_TOKENS) / sizeof(HINT_TOKENS[0]); ++i) {
      size = strlen(HINT_TOKENS[i].token);
      if (strncmp(p, HINT_TOKENS[i].token, size) == 0 &&
          (p[size] == '\0' || separator(p[size]) || p[size] == '/')) {
        match = &HINT_TOKENS[i];
        break;
      }
    }
    if (match == NULL)
      continue;
    bool is_hold = false;
    const char *end = p;
    if (end - pending >= 5 && strncmp(end - 5, "Hold ", 5) == 0) {
      is_hold = true;
      end -= 5;
    }
    if (count != 0) {
      parts[count - 1].length = (size_t)(end - pending);
    } else if (end > pending) {
      const char *prefix = pending;
      while (prefix < end && separator(*prefix))
        ++prefix;
      if (prefix < end)
        parts[count++] =
            (control_skin_hint_t){CONTROL_GLYPH_COUNT, prefix, (size_t)(end - prefix), false};
    }
    if (count == HINT_MAX_PARTS)
      break;
    pending = p + size;
    parts[count++] = (control_skin_hint_t){match->glyph, pending, strlen(pending), is_hold};
    p += size - 1;
  }
  if (count == 0 && *hint)
    parts[count++] = (control_skin_hint_t){CONTROL_GLYPH_COUNT, hint, strlen(hint), false};
  return count;
}

static void hint_text(const control_skin_hint_t *part, char *out_text, size_t capacity) {
  const char *start = part->start;
  size_t length = part->length;
  while (length && separator(*start)) {
    ++start;
    --length;
  }
  while (length && separator(start[length - 1]))
    --length;
  if (length >= 3 && strncmp(start, "to ", 3) == 0) {
    start += 3;
    length -= 3;
  }
  const char *fallback = part->glyph == CONTROL_GLYPH_BACK ? "Back"
                         : part->glyph == CONTROL_GLYPH_OK ? "OK"
                                                           : "Move";
  if (length == 0)
    snprintf(out_text, capacity, "%s%s", part->is_hold ? "Hold " : "", fallback);
  else
    snprintf(out_text, capacity, "%s%.*s", part->is_hold ? "Hold " : "", (int)length, start);
}

lv_obj_t *control_skin_hint_create(lv_obj_t *parent, const char *hint) {
  control_skin_hint_t parts[HINT_MAX_PARTS];
  const size_t count = parse_hint(hint != NULL ? hint : "", parts);
  lv_obj_t *bar = lv_obj_create(parent);
  if (bar == NULL)
    goto cleanup;
  plain(bar);
  lv_obj_set_size(bar, lv_pct(100), CONTROL_SKIN_FOOTER_H);
  lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_set_style_pad_hor(bar, TAB_CLIP, 0);
  lv_obj_set_style_pad_column(bar, TAB_GAP, 0);
  lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  for (size_t i = 0; i < count; ++i) {
    char text[HINT_TEXT_SIZE];
    hint_text(&parts[i], text, sizeof(text));
    if (parts[i].glyph == CONTROL_GLYPH_COUNT) {
      lv_obj_t *note = lv_label_create(bar);
      if (note == NULL)
        goto cleanup;
      lv_label_set_text(note, text);
      lv_obj_set_style_text_font(note, &lv_font_montserrat_12, 0);
      lv_obj_set_style_text_color(note, current_theme.text_main, 0);
      lv_obj_set_style_text_align(note, LV_TEXT_ALIGN_CENTER, 0);
      lv_label_set_long_mode(note, LV_LABEL_LONG_SCROLL_CIRCULAR);
      lv_obj_set_width(note, 0);
      lv_obj_set_flex_grow(note, 1);
      continue;
    }
    control_skin_action_t action =
        control_skin_action_create(bar, parts[i].glyph == CONTROL_GLYPH_OK);
    if (action.root == NULL)
      goto cleanup;
    control_skin_action_set(&action, parts[i].glyph, text);
    if (count > 2) {
      lv_obj_set_width(action.root, 0);
      lv_obj_set_flex_grow(action.root, 1);
    }
  }
  return bar;

cleanup:
  ESP_LOGE(TAG, "Cannot allocate control hints");
  if (bar != NULL)
    lv_obj_delete(bar);
  return NULL;
}

lv_obj_t *control_skin_progress_create(lv_obj_t *parent) {
  lv_obj_t *bar = lv_bar_create(parent);
  if (bar == NULL) {
    ESP_LOGE(TAG, "Cannot allocate progress bar");
    return NULL;
  }
  lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_bg_color(bar, current_theme.bg_secondary, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_border_width(bar, 0, LV_PART_MAIN);
  lv_obj_set_style_radius(bar, LV_RADIUS_CIRCLE, LV_PART_MAIN);
  lv_obj_set_style_bg_color(bar, current_theme.border_accent, LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
  lv_obj_set_style_radius(bar, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
  return bar;
}
