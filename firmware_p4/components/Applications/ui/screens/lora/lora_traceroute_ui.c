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

#include "esp_attr.h"
#include "lora_traceroute_ui.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"

#include "lora_session.h"
#include "meshtastic_nodedb.h"
#include "mt_mod_traceroute.h"
#include "st7789.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"
#include "ui_scroll.h"
#include "waves_ui.h"
#include "ui_list.h"
#include "notify_ui.h"
#include "led_control.h"

static const char *TAG = "LORA_TRACERT";

#define POLL_MS       500
#define TIMEOUT_TICKS 30

#define ICON_HUB        "/assets/icons/hub.bin"
#define TRACE_WAVE_SIZE LV_MIN(140, ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H - 36)

#define PICK_MAX 64

typedef enum {
  TR_UNSUPPORTED = 0,
  TR_PICKER,
  TR_TRACING,
  TR_RESULT,
  TR_TIMEOUT,
} tr_view_t;

typedef struct {
  uint32_t num;
  char name[MT_NODEDB_LONG_NAME_LEN];
} pick_entry_t;

static lv_obj_t *s_screen = NULL;
static lv_timer_t *s_poll_timer = NULL;
static tr_view_t s_view = TR_PICKER;
static int s_poll_ticks = 0;

EXT_RAM_BSS_ATTR static pick_entry_t s_picks[PICK_MAX];
static int s_pick_count = 0;
static int s_pick_sel = 0;
static lv_obj_t *s_pick_list = NULL;
static lv_obj_t *s_result_list = NULL;
static lv_obj_t *s_pick_rows[PICK_MAX];
static lv_obj_t *s_pick_names[PICK_MAX];

static uint32_t s_target_num = 0;
static char s_target_name[MT_NODEDB_LONG_NAME_LEN];

static uint32_t s_hops[MT_TRACE_MAX_HOPS];
static int s_hop_count = 0;

void ui_lora_traceroute_close(void) {
  mt_mod_traceroute_cancel();
  if (s_poll_timer != NULL) {
    lv_timer_delete(s_poll_timer);
    s_poll_timer = NULL;
  }
}

static void screen_deleted(lv_event_t *event) {
  if (lv_event_get_target(event) == s_screen) {
    ui_lora_traceroute_close();
    s_screen = NULL;
  }
}

static void lora_traceroute_input(const input_event_t *ev, void *ctx);
static void build_screen(void);

static void stop_poll_timer(void) {
  if (s_poll_timer != NULL) {
    lv_timer_delete(s_poll_timer);
    s_poll_timer = NULL;
  }
}

static const char *best_name(const mt_node_entry_t *e) {
  if (e == NULL)
    return NULL;
  if (e->long_name[0] != '\0')
    return e->long_name;
  if (e->short_name[0] != '\0')
    return e->short_name;
  if (e->id[0] != '\0')
    return e->id;
  return NULL;
}

static void resolve_hop_name(uint32_t num, char *buf, size_t len) {
  const char *nm = best_name(mt_nodedb_get(num));
  if (nm != NULL)
    snprintf(buf, len, "%s", nm);
  else
    snprintf(buf, len, "!%08lx", (unsigned long)num);
}

static const char *hop_role(int idx, int count) {
  if (idx >= count - 1)
    return "target";
  if (idx == 0)
    return "origin";
  return "relay";
}

static void make_hop_row(lv_obj_t *parent, int idx, int count) {
  char name[40];
  char title[48];
  char detail[48];
  resolve_hop_name(s_hops[idx], name, sizeof(name));
  snprintf(title, sizeof(title), "%d. %s", idx + 1, name);
  snprintf(detail, sizeof(detail), "%s / !%08lx", hop_role(idx, count), (unsigned long)s_hops[idx]);
  ui_list_entry_t entry = {.title = title, .detail = detail, .icon = FILE_ICON_FILE};
  ui_list_row_t row = ui_list_row_create(parent, &entry);
  if (row.root == NULL)
    ESP_LOGE(TAG, "Cannot allocate traceroute hop row");
}

static void collect_nodes(void) {
  s_pick_count = 0;
  uint16_t total = mt_nodedb_count();
  for (uint16_t i = 0; i < total && s_pick_count < PICK_MAX; i++) {
    const mt_node_entry_t *e = mt_nodedb_get_by_index(i);
    if (e == NULL || !e->in_use)
      continue;
    const char *nm = best_name(e);
    if (nm != NULL)
      snprintf(s_picks[s_pick_count].name, sizeof(s_picks[s_pick_count].name), "%s", nm);
    else
      snprintf(s_picks[s_pick_count].name,
               sizeof(s_picks[s_pick_count].name),
               "!%08lx",
               (unsigned long)e->num);
    s_picks[s_pick_count].num = e->num;
    s_pick_count++;
  }
  if (s_pick_sel >= s_pick_count)
    s_pick_sel = (s_pick_count > 0) ? s_pick_count - 1 : 0;
  if (s_pick_sel < 0)
    s_pick_sel = 0;
}

static void pick_style_row(int i, bool selected) {
  if (i < 0 || i >= s_pick_count || s_pick_rows[i] == NULL)
    return;
  ui_list_row_focus(s_pick_rows[i], selected);
}

static void pick_select(int sel) {
  for (int i = 0; i < s_pick_count; i++)
    pick_style_row(i, i == sel);
  if (s_pick_list != NULL && sel >= 0 && sel < s_pick_count && s_pick_rows[sel] != NULL) {
    lv_obj_update_layout(s_pick_list);
    ui_scroll_reveal(s_pick_rows[sel]);
  }
}

static void centered_note(const char *text) {
  lv_obj_t *msg = lv_label_create(s_screen);
  lv_label_set_text(msg, text);
  lv_obj_set_style_text_color(msg, current_theme.text_secondary, 0);
  lv_obj_set_style_text_font(msg, &lv_font_montserrat_14, 0);
  lv_obj_center(msg);
}

static void build_unsupported(void) {
  ui_chrome_header(s_screen, "TRACEROUTE", ICON_HUB);
  centered_note("Meshtastic only");
  ui_chrome_footer(s_screen, LV_SYMBOL_LEFT " BACK to LoRa");
}

static void build_picker(void) {
  ui_chrome_header(s_screen, "TRACEROUTE", ICON_HUB);
  collect_nodes();

  if (s_pick_count == 0) {
    centered_note("No nodes discovered");
    ui_chrome_footer(s_screen, LV_SYMBOL_LEFT " BACK to LoRa");
    return;
  }

  s_pick_list = ui_list_create(s_screen);
  if (s_pick_list == NULL) {
    ESP_LOGE(TAG, "Cannot allocate traceroute node list");
    centered_note("Node list unavailable");
    ui_chrome_footer(s_screen, "BACK to LoRa");
    return;
  }
  for (int i = 0; i < s_pick_count; i++) {
    char detail[24];
    snprintf(detail, sizeof(detail), "!%08lx", (unsigned long)s_picks[i].num);
    ui_list_entry_t entry = {.title = s_picks[i].name, .detail = detail, .icon = FILE_ICON_FILE};
    ui_list_row_t row = ui_list_row_create(s_pick_list, &entry);
    if (row.root == NULL) {
      ESP_LOGE(TAG, "Cannot allocate traceroute node row");
      s_pick_count = i;
      break;
    }
    s_pick_rows[i] = row.root;
    s_pick_names[i] = row.title;
  }

  pick_select(s_pick_sel);
  ui_chrome_footer(s_screen, LV_SYMBOL_UP LV_SYMBOL_DOWN " pick  OK trace  BACK LoRa");
}

static bool build_tracing(void) {
  ui_chrome_header(s_screen, "TRACEROUTE", ICON_HUB);

  lv_obj_t *waves =
      waves_create(s_screen, LV_ALIGN_TOP_MID, 0, UI_CHROME_HEADER_H + 4, LV_SYMBOL_GPS, ICON_HUB);
  if (waves == NULL)
    return false;
  lv_obj_set_size(waves, TRACE_WAVE_SIZE, TRACE_WAVE_SIZE);

  lv_obj_t *status = lv_label_create(s_screen);
  if (status == NULL)
    return false;
  lv_obj_set_size(status, ui_screen_w() - 24, lv_font_get_line_height(&lv_font_montserrat_14));
  lv_label_set_long_mode(status, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(status, LV_TEXT_ALIGN_CENTER, 0);
  char buf[64];
  snprintf(buf, sizeof(buf), "Tracing to %s...", s_target_name);
  lv_label_set_text(status, buf);
  lv_obj_set_style_text_color(status, current_theme.text_main, 0);
  lv_obj_set_style_text_font(status, &lv_font_montserrat_14, 0);
  lv_obj_align(status, LV_ALIGN_TOP_MID, 0, UI_CHROME_HEADER_H + TRACE_WAVE_SIZE + 8);

  ui_chrome_footer(s_screen, "BACK to cancel");
  return true;
}

static void build_result(void) {
  ui_chrome_header(s_screen, "TRACEROUTE", ICON_HUB);

  int n = s_hop_count;
  if (n < 0)
    n = 0;
  if (n > MT_TRACE_MAX_HOPS)
    n = MT_TRACE_MAX_HOPS;

  if (n == 0) {
    centered_note("Empty route");
    ui_chrome_footer(s_screen, LV_SYMBOL_LEFT " BACK to LoRa");
    return;
  }

  lv_obj_t *list = ui_list_create(s_screen);
  s_result_list = list;
  if (list == NULL) {
    ESP_LOGE(TAG, "Cannot allocate traceroute result list");
    centered_note("Route list unavailable");
    ui_chrome_footer(s_screen, "BACK to LoRa");
    return;
  }
  for (int i = 0; i < n; i++)
    make_hop_row(list, i, n);

  ui_chrome_footer(s_screen, LV_SYMBOL_LEFT " BACK to LoRa");
}

static void build_timeout(void) {
  ui_chrome_header(s_screen, "TRACEROUTE", ICON_HUB);
  centered_note("No response");
  ui_chrome_footer(s_screen, LV_SYMBOL_LEFT " BACK to LoRa");
}

static void trace_poll_cb(lv_timer_t *t) {
  if (lv_screen_active() != s_screen || s_view != TR_TRACING) {
    lv_timer_delete(t);
    s_poll_timer = NULL;
    return;
  }

  uint32_t hops[MT_TRACE_MAX_HOPS];
  int n = 0;
  uint32_t target = 0;
  if (mt_mod_traceroute_get_result(hops, &n, &target)) {
    if (n < 0)
      n = 0;
    if (n > MT_TRACE_MAX_HOPS)
      n = MT_TRACE_MAX_HOPS;
    for (int i = 0; i < n; i++)
      s_hops[i] = hops[i];
    s_hop_count = n;
    s_view = TR_RESULT;
    ui_feedback(UI_FB_READ);
    build_screen();
    return;
  }

  if (++s_poll_ticks >= TIMEOUT_TICKS) {
    mt_mod_traceroute_cancel();
    s_view = TR_TIMEOUT;
    build_screen();
  }
}

static void build_screen(void) {
  stop_poll_timer();
  if (s_screen != NULL) {
    lv_obj_t *old_screen = s_screen;
    s_screen = NULL;
    lv_obj_del(old_screen);
  }
  s_pick_list = NULL;
  s_result_list = NULL;
  for (int i = 0; i < PICK_MAX; i++) {
    s_pick_rows[i] = NULL;
    s_pick_names[i] = NULL;
  }

  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL) {
    ESP_LOGE(TAG, "Cannot allocate LoRa screen");
    ui_lora_traceroute_close();
    ui_switch_screen(SCREEN_LORA_CHAT);
    return;
  }
  lv_obj_add_event_cb(s_screen, screen_deleted, LV_EVENT_DELETE, NULL);

  switch (s_view) {
    case TR_UNSUPPORTED:
      build_unsupported();
      break;
    case TR_TRACING:
      if (!build_tracing())
        goto cleanup;
      s_poll_ticks = 0;
      s_poll_timer = lv_timer_create(trace_poll_cb, POLL_MS, NULL);
      if (s_poll_timer == NULL)
        goto cleanup;
      break;
    case TR_RESULT:
      build_result();
      break;
    case TR_TIMEOUT:
      build_timeout();
      break;
    case TR_PICKER:
    default:
      build_picker();
      break;
  }

  ui_input_set_screen_handler(lora_traceroute_input, NULL);

  ui_screen_load_owned(&s_screen, s_screen);
  return;
cleanup:
  ESP_LOGE(TAG, "Cannot allocate traceroute progress display");
  ui_lora_traceroute_close();
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  ui_switch_screen(SCREEN_LORA_CHAT);
  notify(NOTIFY_WARNING, "Traceroute display unavailable");
}

static void lora_traceroute_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  const bool nav = press || (ev->action == INPUT_ACTION_REPEAT);

  if ((ev->button == INPUT_BTN_BACK) && press) {
    ui_switch_screen(SCREEN_LORA_CHAT);
    return;
  }

  if (s_view == TR_RESULT) {
    if (nav && ev->button == INPUT_BTN_UP)
      ui_scroll_move(s_result_list, -UI_SCROLL_STEP);
    if (nav && ev->button == INPUT_BTN_DOWN)
      ui_scroll_move(s_result_list, UI_SCROLL_STEP);
    return;
  }
  if (s_view != TR_PICKER || s_pick_count <= 0)
    return;

  switch (ev->button) {
    case INPUT_BTN_DOWN:
      if (nav) {
        s_pick_sel = (s_pick_sel + 1) % s_pick_count;
        pick_select(s_pick_sel);
      }
      break;
    case INPUT_BTN_UP:
      if (nav) {
        s_pick_sel = (s_pick_sel - 1 + s_pick_count) % s_pick_count;
        pick_select(s_pick_sel);
      }
      break;
    case INPUT_BTN_OK:
      if (press) {
        if (s_pick_sel < 0 || s_pick_sel >= s_pick_count)
          break;
        s_target_num = s_picks[s_pick_sel].num;
        snprintf(s_target_name, sizeof(s_target_name), "%s", s_picks[s_pick_sel].name);
        ui_feedback(UI_FB_SELECT);
        esp_err_t error = mt_mod_traceroute_start(s_target_num);
        if (error != ESP_OK) {
          ESP_LOGW(TAG, "Cannot start traceroute: %s", esp_err_to_name(error));
          led_signal_warning();
          notify(NOTIFY_WARNING, "Could not queue traceroute");
          break;
        }
        s_view = TR_TRACING;
        build_screen();
      }
      break;
    default:
      break;
  }
}

void ui_lora_traceroute_open(void) {
  ui_theme_set_protocol(PROTOCOL_LORA);

  ui_lora_traceroute_close();
  s_poll_ticks = 0;
  s_pick_count = 0;
  s_pick_sel = 0;
  s_pick_list = NULL;
  s_result_list = NULL;
  s_hop_count = 0;
  s_target_num = 0;
  s_target_name[0] = '\0';
  for (int i = 0; i < PICK_MAX; i++) {
    s_pick_rows[i] = NULL;
    s_pick_names[i] = NULL;
  }

  lora_proto_t proto = lora_session_active();
  s_view = (proto == LORA_PROTO_MESHTASTIC) ? TR_PICKER : TR_UNSUPPORTED;

  build_screen();
  ESP_LOGI(TAG, "LoRa traceroute opened (proto=%d)", (int)proto);
}
