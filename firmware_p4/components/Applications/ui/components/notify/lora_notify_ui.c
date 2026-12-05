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

#include "lora_notify_ui.h"

#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "lvgl.h"
#include "nvs.h"

#include "dropdown_ui.h"
#include "keyboard_ui.h"
#include "lora_chat_ui.h"
#include "msgbox_ui.h"
#include "power_policy.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"

#define POLL_MS        250
#define BANNER_MS      6000
#define RX_BATCH       24
#define UNREAD_MAX     99
#define PROTO_SLOTS    (LORA_PROTO_MESHCORE + 1)
#define CARD_MARGIN    8
#define CARD_PADDING   10
#define CARD_HEIGHT    110
#define TITLE_HEIGHT   15
#define WHO_Y          29
#define WHO_HEIGHT     18
#define PREVIEW_Y      49
#define PREVIEW_HEIGHT 30
#define HINT_Y         84
#define NVS_NAMESPACE  "lora_ui"
#define NVS_ALERTS     "msg_alerts"

static const char *TAG = "LORA_NOTIFY";
static lv_timer_t *s_poll;
static bool s_is_enabled;
static uint32_t s_seq;
static uint16_t s_unread[PROTO_SLOTS];
EXT_RAM_BSS_ATTR static lora_msg_t s_batch[RX_BATCH];
EXT_RAM_BSS_ATTR static lora_msg_t s_latest;
static bool s_has_pending;
static bool s_has_cued;
static uint32_t s_cued_at;
static uint32_t s_shown_at;
static lv_obj_t *s_card;
static lv_obj_t *s_title;
static lv_obj_t *s_who;
static lv_obj_t *s_preview;
static lv_obj_t *s_hint;

static void poll_cb(lv_timer_t *timer);

static bool valid_proto(lora_proto_t proto) {
  return proto == LORA_PROTO_MESHCORE || proto == LORA_PROTO_MESHTASTIC;
}

static void clear_card(void) {
  if (s_card != NULL)
    lv_obj_delete(s_card);
  s_card = s_title = s_who = s_preview = s_hint = NULL;
}

static void card_deleted(lv_event_t *event) {
  (void)event;
  s_card = s_title = s_who = s_preview = s_hint = NULL;
}

static void clear_unread(void) {
  memset(s_unread, 0, sizeof(s_unread));
  s_has_pending = false;
  clear_card();
  ui_lora_chat_refresh_unread();
}

static lv_obj_t *make_label(int32_t y, int32_t height, const lv_font_t *font) {
  lv_obj_t *label = lv_label_create(s_card);
  if (label == NULL)
    return NULL;
  lv_obj_set_pos(label, 0, y);
  lv_obj_set_height(label, height);
  lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_font(label, font, 0);
  return label;
}

static void clean_line(char *text) {
  for (unsigned char *p = (unsigned char *)text; *p != 0; ++p) {
    if (*p < ' ' || *p == 127)
      *p = ' ';
  }
}

static bool render_card(void) {
  if (s_card == NULL) {
    s_card = lv_obj_create(lv_layer_top());
    if (s_card == NULL)
      return false;
    if (lv_obj_add_event_cb(s_card, card_deleted, LV_EVENT_DELETE, NULL) == NULL)
      goto failure;
    lv_obj_remove_flag(s_card, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(s_card, CARD_PADDING, 0);
    lv_obj_set_style_border_width(s_card, 1, 0);
    lv_obj_set_style_bg_opa(s_card, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(s_card, CARD_PADDING, 0);
    s_title = make_label(0, TITLE_HEIGHT, &lv_font_montserrat_12);
    s_who = make_label(WHO_Y - CARD_PADDING, WHO_HEIGHT, &lv_font_montserrat_14);
    s_preview = make_label(PREVIEW_Y - CARD_PADDING, PREVIEW_HEIGHT, &lv_font_montserrat_12);
    s_hint = make_label(HINT_Y - CARD_PADDING, TITLE_HEIGHT, &lv_font_montserrat_12);
    if (s_title == NULL || s_who == NULL || s_preview == NULL || s_hint == NULL)
      goto failure;
    lv_label_set_text(s_hint, "Read: LoRa > Chat");
  }
  lv_obj_set_size(s_card, ui_screen_w() - CARD_MARGIN * 2, CARD_HEIGHT);
  lv_obj_align(s_card, LV_ALIGN_TOP_MID, 0, UI_CHROME_HEADER_H + CARD_MARGIN);
  int32_t width = ui_screen_w() - CARD_MARGIN * 2 - (CARD_PADDING + 1) * 2;
  lv_obj_t *labels[] = {s_title, s_who, s_preview, s_hint};
  for (unsigned i = 0; i < sizeof(labels) / sizeof(labels[0]); ++i) {
    lv_obj_set_width(labels[i], width);
    lv_obj_set_style_text_color(labels[i], current_theme.text_main, 0);
  }
  lv_obj_set_style_bg_color(s_card, current_theme.bg_primary, 0);
  lv_obj_set_style_border_color(s_card, current_theme.border_accent, 0);
  lv_obj_set_style_text_color(s_title, current_theme.border_accent, 0);
  lv_obj_set_style_text_color(s_hint, current_theme.text_secondary, 0);
  char title[48];
  uint16_t unread = s_unread[s_latest.proto];
  snprintf(title,
           sizeof(title),
           "%s | %u%s new",
           s_latest.proto == LORA_PROTO_MESHCORE ? "MeshCore" : "Meshtastic",
           unread,
           unread == UNREAD_MAX ? "+" : "");
  lv_label_set_text(s_title, title);
  lv_label_set_text(s_who, s_latest.who[0] != '\0' ? s_latest.who : "Unknown sender");
  lv_label_set_text(s_preview, s_latest.text);
  return true;

failure:
  clear_card();
  ESP_LOGE(TAG, "Could not create message banner");
  return false;
}

esp_err_t lora_notify_ui_init(void) {
  if (s_poll != NULL)
    return ESP_OK;
  uint8_t enabled = 0;
  nvs_handle_t handle;
  esp_err_t error = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
  if (error == ESP_OK) {
    error = nvs_get_u8(handle, NVS_ALERTS, &enabled);
    nvs_close(handle);
  }
  if (error != ESP_OK && error != ESP_ERR_NVS_NOT_FOUND)
    return error;
  if (enabled > 1)
    return ESP_ERR_INVALID_STATE;
  error = lora_session_msg_cursor(&s_seq);
  if (error != ESP_OK)
    return error;
  s_poll = lv_timer_create(poll_cb, POLL_MS, NULL);
  if (s_poll == NULL)
    return ESP_ERR_NO_MEM;
  s_is_enabled = enabled != 0;
  return ESP_OK;
}

bool lora_notify_ui_enabled(void) {
  return s_poll != NULL && s_is_enabled;
}

esp_err_t lora_notify_ui_set_enabled(bool enabled) {
  esp_err_t error = lora_notify_ui_init();
  if (error != ESP_OK)
    return error;
  if (enabled == s_is_enabled)
    return ESP_OK;
  uint32_t cursor;
  error = lora_session_msg_cursor(&cursor);
  if (error != ESP_OK)
    return error;
  nvs_handle_t handle;
  error = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
  if (error != ESP_OK)
    return error;
  error = nvs_set_u8(handle, NVS_ALERTS, enabled ? 1 : 0);
  if (error == ESP_OK)
    error = nvs_commit(handle);
  nvs_close(handle);
  if (error != ESP_OK)
    return error;
  s_is_enabled = enabled;
  s_seq = cursor;
  clear_unread();
  s_has_cued = false;
  return ESP_OK;
}

uint16_t lora_notify_ui_unread(lora_proto_t proto) {
  return valid_proto(proto) ? s_unread[proto] : 0;
}

static void poll_cb(lv_timer_t *timer) {
  (void)timer;
  uint32_t now = lv_tick_get();
  lora_proto_t reading = ui_lora_chat_reading_protocol();
  uint16_t count = lora_session_msg_since(&s_seq, s_batch, RX_BATCH);
  bool has_new = false;
  for (uint16_t i = 0; i < count; ++i) {
    const lora_msg_t *message = &s_batch[i];
    if (!s_is_enabled || message->outgoing || !message->has_rf || !valid_proto(message->proto) ||
        message->text[0] == '\0' || message->proto == reading)
      continue;
    if (s_unread[message->proto] < UNREAD_MAX)
      ++s_unread[message->proto];
    s_latest = *message;
    clean_line(s_latest.who);
    clean_line(s_latest.text);
    s_has_pending = true;
    has_new = true;
  }
  if (valid_proto(reading)) {
    s_unread[reading] = 0;
    if (s_latest.proto == reading) {
      s_has_pending = false;
      clear_card();
    }
  }
  if (has_new || valid_proto(reading))
    ui_lora_chat_refresh_unread();
  if (has_new && (!s_has_cued || (uint32_t)(now - s_cued_at) >= BANNER_MS)) {
    s_has_cued = true;
    s_cued_at = now;
    ESP_LOGI(TAG,
             "Incoming LoRa message; unread MC=%u MT=%u",
             s_unread[LORA_PROTO_MESHCORE],
             s_unread[LORA_PROTO_MESHTASTIC]);
    ui_feedback(UI_FB_READ);
  }
  bool blocked = ui_input_is_locked() || keyboard_is_open() || msgbox_is_open() ||
                 dropdown_ui_is_open() || power_policy_is_asleep();
  if (blocked) {
    if (s_card != NULL) {
      s_has_pending = true;
      clear_card();
    }
    return;
  }
  if (s_card != NULL && (uint32_t)(now - s_shown_at) >= BANNER_MS)
    clear_card();
  if (s_has_pending) {
    bool is_new_card = s_card == NULL;
    if (render_card()) {
      s_has_pending = false;
      if (is_new_card)
        s_shown_at = now;
    }
  } else if (s_card != NULL) {
    (void)render_card();
  }
}
