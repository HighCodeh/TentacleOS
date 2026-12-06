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

#include "esp_attr.h"
#include "esp_log.h"
#include "lvgl.h"
#include "st7789.h"

#include "assets_manager.h"
#include "led_control.h"
#include "menu_component_ui.h"
#include "msgbox_ui.h"
#include "notify_ui.h"
#include "sigwave_ui.h"
#include "subghz_receiver.h"
#include "subghz_send_ui.h"
#include "subghz_settings.h"
#include "subghz_storage.h"
#include "ui_chrome.h"
#include "ui_list.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"
#include "ui_scroll.h"

static const char *TAG = "SUBGHZ_MENU_UI";

#define FADE_MS 200

#define OUTER_BORDER           4
#define TOP_BORDER_H           46
#define TOP_AREA_BORDER_WIDTH  3
#define TITLE_BAR_W            170
#define TITLE_BAR_H            30
#define TITLE_BAR_RADIUS       12
#define TITLE_BAR_BORDER_WIDTH 2

#define CARD_W       200
#define CARD_H       108
#define CARD_CTR_Y   -34
#define CARD_RISE_PX 70
#define CARD_RISE_MS 450

#define INFO_ACT_BOTTOM_Y -30
#define INFO_ACT_W        200
#define INFO_ACT_H        32
#define INFO_ACT_GAP      8

#define HINT_ANALYZER "BACK exit"

#define COL_RAISE 0x170A28

#define HINT_SAVED "UP/DOWN choose   OK open   BACK exit"
#define HINT_INFO  "UP/DOWN choose   OK do   BACK exit"

#define SEND_ANIM_MS  1500
#define SEND_DONE_MS  750
#define SEND_STATUS_Y 48
#define SEND_FREQ_Y   68
#define SEND_SCOPE_Y  -8

static const struct {
  const char *name;
  const char *icon;
  bool capture;
} ITEMS[] = {
    {"Read", "/assets/icons/sensors.bin", true},
    {"Read RAW", "/assets/icons/raw_on.bin", true},
    {"Frequency Analyzer", "/assets/icons/graphic_eq.bin", false},
    {"Brute Force", "/assets/icons/bolt.bin", true},
    {"Saved", "/assets/icons/folder.bin", false},
    {"Send", "/assets/icons/sensors.bin", false},
    {"Radio Config", "/assets/icons/tune.bin", false},
    {"RF Audio", "/assets/icons/waves.bin", false},
    {"Read continuous", "/assets/icons/sensors.bin", true},
};
#define ITEM_COUNT ((int)(sizeof(ITEMS) / sizeof(ITEMS[0])))

#define IDX_READ_RAW        1
#define IDX_ANALYZER        2
#define IDX_BRUTE           3
#define IDX_SAVED           4
#define IDX_SEND            5
#define IDX_CONFIG          6
#define IDX_RF_AUDIO        7
#define IDX_READ_CONTINUOUS 8

#define SAVED_MAX 64
EXT_RAM_BSS_ATTR static subghz_storage_entry_t s_saved[SAVED_MAX];
static int s_saved_count = 0;

static void fmt_mhz(uint32_t hz, char *out, size_t n) {
  if (hz == 0) {
    snprintf(out, n, "-- MHz");
    return;
  }
  snprintf(out,
           n,
           "%lu.%02lu MHz",
           (unsigned long)(hz / 1000000UL),
           (unsigned long)((hz % 1000000UL) / 10000UL));
}

static void load_saved(void) {
  int n = subghz_storage_list(s_saved, SAVED_MAX);
  s_saved_count = (n < 0) ? 0 : n;
}

static const struct {
  const char *icon;
  const char *label;
} INFO_ACTIONS[] = {
    {LV_SYMBOL_UPLOAD, "Send"},
    {LV_SYMBOL_TRASH, "Delete"},
};
#define INFO_ACTION_COUNT ((int)(sizeof(INFO_ACTIONS) / sizeof(INFO_ACTIONS[0])))

typedef enum {
  VIEW_LIST = 0,
  VIEW_SAVED,
  VIEW_SAVED_INFO,
} view_t;

static lv_obj_t *s_screen = NULL;
EXT_RAM_BSS_ATTR static menu_component_t s_menu;
static view_t s_view = VIEW_LIST;
static int s_saved_sel = 0;
static uintptr_t s_generation;
static uintptr_t s_delete_generation;

static lv_obj_t *s_info_rows[INFO_ACTION_COUNT];
static lv_obj_t *s_info_icons[INFO_ACTION_COUNT];
static lv_obj_t *s_info_labels[INFO_ACTION_COUNT];
static int s_info_sel = 0;

static lv_obj_t *s_sig_cont = NULL;
EXT_RAM_BSS_ATTR static lv_obj_t *s_sig_row[SAVED_MAX];

static void subghz_menu_input(const input_event_t *ev, void *ctx);
static void build_screen(void);

static void rebuild_async(void *p) {
  if ((uintptr_t)p == s_generation)
    build_screen();
}

static void opa_anim_cb(void *var, int32_t v) {
  lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)v, 0);
}

static void fade_in(lv_obj_t *obj, uint32_t duration_ms) {
  lv_obj_set_style_opa(obj, LV_OPA_TRANSP, 0);
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, obj);
  lv_anim_set_exec_cb(&a, opa_anim_cb);
  lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
  lv_anim_set_duration(&a, duration_ms);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_start(&a);
}

static void build_saved_empty(void) {
  ui_chrome_header(s_screen, "SAVED", "/assets/icons/folder.bin");
  ui_list_empty_create(
      s_screen, "No saved signals yet", "Read and save a signal first", FILE_ICON_SUBGHZ);
  ui_chrome_footer(s_screen, "BACK exit");
}

static void style_sig_row(int i, bool is_selected) {
  ui_list_row_focus(s_sig_row[i], is_selected);
}

static void update_sig_selection(void) {
  for (int i = 0; i < s_saved_count; i++)
    style_sig_row(i, i == s_saved_sel);
  if (s_sig_cont != NULL && s_sig_row[s_saved_sel] != NULL) {
    lv_obj_update_layout(s_sig_cont);
    ui_scroll_reveal(s_sig_row[s_saved_sel]);
  }
}

static void build_saved_list(void) {
  load_saved();
  if (s_saved_count == 0) {
    build_saved_empty();
    return;
  }
  ui_chrome_header(s_screen, "SAVED", "/assets/icons/folder.bin");

  if (s_saved_sel < 0)
    s_saved_sel = 0;
  if (s_saved_sel >= s_saved_count)
    s_saved_sel = s_saved_count - 1;

  lv_obj_t *cont = ui_list_create(s_screen);
  s_sig_cont = cont;
  for (int i = 0; i < s_saved_count; ++i) {
    char frequency[16];
    char detail[96];
    fmt_mhz(s_saved[i].frequency, frequency, sizeof(frequency));
    snprintf(detail, sizeof(detail), "%s / %s", s_saved[i].protocol, frequency);
    ui_list_entry_t entry = {.title = s_saved[i].name, .detail = detail, .icon = FILE_ICON_SUBGHZ};
    ui_list_row_t row = ui_list_row_create(cont, &entry);
    s_sig_row[i] = row.root;
  }
  update_sig_selection();
  fade_in(cont, FADE_MS);

  ui_chrome_footer(s_screen, HINT_SAVED);
}

static void card_rise_cb(void *var, int32_t v) {
  lv_obj_set_style_translate_y((lv_obj_t *)var, v, 0);
}

static void style_info_row(int idx, bool sel) {
  lv_obj_t *row = s_info_rows[idx];
  if (sel) {
    lv_obj_set_style_bg_color(row, lv_color_hex(COL_RAISE), 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(row, current_theme.border_accent, 0);
    lv_obj_set_style_border_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_color(row, current_theme.border_accent, 0);
    lv_obj_set_style_shadow_width(row, 14, 0);
    lv_obj_set_style_shadow_opa(row, LV_OPA_50, 0);
    lv_obj_set_style_shadow_spread(row, -3, 0);
    lv_obj_set_style_text_color(s_info_icons[idx], current_theme.border_accent, 0);
    lv_obj_set_style_text_color(s_info_labels[idx], current_theme.text_main, 0);
  } else {
    lv_obj_set_style_bg_color(row, current_theme.bg_secondary, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_80, 0);
    lv_obj_set_style_border_color(row, current_theme.border_inactive, 0);
    lv_obj_set_style_border_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(row, 0, 0);
    lv_obj_set_style_shadow_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_text_color(s_info_icons[idx], current_theme.text_secondary, 0);
    lv_obj_set_style_text_color(s_info_labels[idx], current_theme.text_main, 0);
  }
}

static void update_info_selection(void) {
  for (int i = 0; i < INFO_ACTION_COUNT; i++)
    style_info_row(i, i == s_info_sel);
}

static void build_saved_info(void) {
  ui_chrome_header(s_screen, "SAVED", "/assets/icons/folder.bin");

  lv_obj_t *card = lv_obj_create(s_screen);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(card, CARD_W, CARD_H);
  lv_obj_align(card, LV_ALIGN_CENTER, 0, CARD_CTR_Y);
  lv_obj_set_style_radius(card, 12, 0);
  lv_obj_set_style_bg_color(card, current_theme.bg_secondary, 0);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_NONE, 0);
  lv_obj_set_style_border_width(card, 1, 0);
  lv_obj_set_style_border_color(card, current_theme.border_accent, 0);
  lv_obj_set_style_shadow_color(card, current_theme.border_accent, 0);
  lv_obj_set_style_shadow_width(card, 14, 0);
  lv_obj_set_style_shadow_opa(card, LV_OPA_40, 0);
  lv_obj_set_style_shadow_spread(card, -3, 0);
  lv_obj_set_style_pad_all(card, 10, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(card, 4, 0);

  lv_obj_t *name = lv_label_create(card);
  lv_label_set_text(name, s_saved[s_saved_sel].name);
  lv_obj_set_style_text_color(name, current_theme.text_main, 0);
  lv_obj_set_style_text_font(name, &lv_font_montserrat_14, 0);

  char freq_str[16];
  fmt_mhz(s_saved[s_saved_sel].frequency, freq_str, sizeof(freq_str));

  char key_str[24];
  strlcpy(key_str, "RAW", sizeof(key_str));
  char content[512];
  if (subghz_storage_read(s_saved[s_saved_sel].name, content, sizeof(content)) > 0) {
    const char *kp = strstr(content, "Key: ");
    if (kp != NULL) {
      unsigned b[8] = {0};
      if (sscanf(kp + 5,
                 "%x %x %x %x %x %x %x %x",
                 &b[0],
                 &b[1],
                 &b[2],
                 &b[3],
                 &b[4],
                 &b[5],
                 &b[6],
                 &b[7]) >= 8) {
        uint32_t v = ((uint32_t)b[4] << 24) | ((uint32_t)b[5] << 16) | ((uint32_t)b[6] << 8) |
                     (uint32_t)b[7];
        snprintf(key_str, sizeof(key_str), "0x%lX", (unsigned long)v);
      }
    }
  }

  const struct {
    const char *label;
    const char *value;
  } rows[] = {
      {"Protocol", s_saved[s_saved_sel].protocol},
      {"Key", key_str},
      {"Frequency", freq_str},
  };

  for (int i = 0; i < (int)(sizeof(rows) / sizeof(rows[0])); i++) {
    lv_obj_t *row = lv_obj_create(card);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *label = lv_label_create(row);
    lv_label_set_text(label, rows[i].label);
    lv_obj_set_style_text_color(label, current_theme.border_inactive, 0);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_12, 0);

    lv_obj_t *value = lv_label_create(row);
    lv_label_set_text(value, rows[i].value);
    lv_obj_set_style_text_color(value, current_theme.border_accent, 0);
    lv_obj_set_style_text_font(value, &lv_font_montserrat_12, 0);
  }

  lv_obj_t *acts = lv_obj_create(s_screen);
  lv_obj_remove_flag(acts, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(acts, INFO_ACT_W, LV_SIZE_CONTENT);
  lv_obj_align(acts, LV_ALIGN_BOTTOM_MID, 0, INFO_ACT_BOTTOM_Y);
  lv_obj_set_style_bg_opa(acts, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(acts, 0, 0);
  lv_obj_set_style_pad_all(acts, 0, 0);
  lv_obj_set_flex_flow(acts, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(acts, INFO_ACT_GAP, 0);

  for (int i = 0; i < INFO_ACTION_COUNT; i++) {
    lv_obj_t *row = lv_obj_create(acts);
    s_info_rows[i] = row;
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(row, lv_pct(100), INFO_ACT_H);
    lv_obj_set_style_radius(row, 10, 0);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_bg_grad_dir(row, LV_GRAD_DIR_NONE, 0);
    lv_obj_set_style_pad_hor(row, 12, 0);
    lv_obj_set_style_pad_ver(row, 0, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 10, 0);

    lv_obj_t *icon = lv_label_create(row);
    s_info_icons[i] = icon;
    lv_label_set_text(icon, INFO_ACTIONS[i].icon);
    lv_obj_set_style_text_font(icon, &lv_font_montserrat_14, 0);

    lv_obj_t *label = lv_label_create(row);
    s_info_labels[i] = label;
    lv_label_set_text(label, INFO_ACTIONS[i].label);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_14, 0);
  }
  s_info_sel = 0;
  update_info_selection();

  ui_chrome_footer(s_screen, HINT_INFO);

  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, card);
  lv_anim_set_exec_cb(&a, card_rise_cb);
  lv_anim_set_values(&a, CARD_RISE_PX, 0);
  lv_anim_set_duration(&a, CARD_RISE_MS);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_start(&a);
}

static void info_del_confirm(bool confirm) {
  if (!confirm || s_delete_generation != s_generation || s_saved_count <= 0 || s_saved_sel < 0 ||
      s_saved_sel >= s_saved_count)
    return;
  esp_err_t err = subghz_storage_delete(s_saved[s_saved_sel].name);
  if (err == ESP_OK) {
    ESP_LOGI(TAG, "Signal deleted");
    led_signal_info();
    ui_feedback(UI_FB_WRITE);
  } else {
    ESP_LOGW(TAG, "Delete failed: %s", esp_err_to_name(err));
    led_signal_warning();
  }
  notify(err == ESP_OK ? NOTIFY_INFO : NOTIFY_WARNING,
         err == ESP_OK ? "Signal deleted" : "Delete failed");
  s_view = VIEW_SAVED;
  ui_async_call(rebuild_async, (void *)s_generation);
}

static void screen_deleted_cb(lv_event_t *event) {
  if (lv_event_get_target(event) == s_screen)
    ui_subghz_menu_stop();
}

static void build_screen(void) {
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }
  s_sig_cont = NULL;

  s_screen = ui_chrome_screen_create();
  lv_obj_add_event_cb(s_screen, screen_deleted_cb, LV_EVENT_DELETE, NULL);

  switch (s_view) {
    case VIEW_SAVED:
      build_saved_list();
      break;
    case VIEW_SAVED_INFO:
      build_saved_info();
      break;
    case VIEW_LIST:
    default:
      s_menu =
          menu_component_create(s_screen, "SUB-GHZ", "/assets/icons/settings_input_antenna.bin");
      for (int i = 0; i < ITEM_COUNT; i++)
        menu_component_add_item(&s_menu, ITEMS[i].icon, ITEMS[i].name);
      fade_in(s_menu.items_cont, FADE_MS);
      fade_in(s_menu.title_bar, FADE_MS);
      break;
  }

  ui_input_set_screen_handler(subghz_menu_input, NULL);

  ui_screen_load_owned(&s_screen, s_screen);
}

void ui_subghz_menu_stop(void) {
  ++s_generation;
}

static void start_saved_send(void) {
  ui_subghz_send_select(s_saved[s_saved_sel].name);
  ui_switch_screen(SCREEN_SUBGHZ_SEND);
}

static void subghz_menu_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  const bool nav = press || (ev->action == INPUT_ACTION_REPEAT);

  switch (s_view) {
    case VIEW_LIST:
      switch (ev->button) {
        case INPUT_BTN_DOWN:
          if (nav)
            menu_component_next(&s_menu);
          break;
        case INPUT_BTN_UP:
          if (nav)
            menu_component_prev(&s_menu);
          break;
        case INPUT_BTN_OK:
          if (press) {
            int sel = menu_component_get_selected(&s_menu);
            if (sel == IDX_ANALYZER) {
              ui_switch_screen(SCREEN_SUBGHZ_SPECTRUM);
            } else if (sel == IDX_SAVED) {
              s_saved_sel = 0;
              s_view = VIEW_SAVED;
              build_screen();
            } else if (sel == IDX_BRUTE) {
              ui_switch_screen(SCREEN_SUBGHZ_BRUTE);
            } else if (sel == IDX_SEND) {
              ui_switch_screen(SCREEN_SUBGHZ_SEND);
            } else if (sel == IDX_CONFIG) {
              ui_switch_screen(SCREEN_SUBGHZ_CONFIG);
            } else if (sel == IDX_READ_CONTINUOUS) {
              ui_switch_screen(SCREEN_SUBGHZ_READ_CONTINUOUS);
            } else if (sel == IDX_RF_AUDIO) {
              ui_switch_screen(SCREEN_RF_AUDIO);

            } else if (sel >= 0 && sel < ITEM_COUNT && ITEMS[sel].capture) {
              ui_subghz_read_set_raw(sel == IDX_READ_RAW);
              ui_switch_screen(SCREEN_SUBGHZ_READ);
            }
          }
          break;
        case INPUT_BTN_BACK:
          if (press)
            ui_switch_screen(SCREEN_MENU);
          break;
        default:
          break;
      }
      break;

    case VIEW_SAVED:
      switch (ev->button) {
        case INPUT_BTN_DOWN:
          if (nav && s_saved_sel < s_saved_count - 1) {
            s_saved_sel++;
            update_sig_selection();
            ui_feedback(UI_FB_NAV);
          }
          break;
        case INPUT_BTN_UP:
          if (nav && s_saved_sel > 0) {
            s_saved_sel--;
            update_sig_selection();
            ui_feedback(UI_FB_NAV);
          }
          break;
        case INPUT_BTN_OK:
          if (press && s_saved_count > 0 && s_saved_sel >= 0 && s_saved_sel < s_saved_count) {
            s_view = VIEW_SAVED_INFO;
            build_screen();
          }
          break;
        case INPUT_BTN_BACK:
          if (press) {
            s_view = VIEW_LIST;
            build_screen();
          }
          break;
        default:
          break;
      }
      break;

    case VIEW_SAVED_INFO:
      switch (ev->button) {
        case INPUT_BTN_DOWN:
          if (nav && s_info_sel < INFO_ACTION_COUNT - 1) {
            s_info_sel++;
            update_info_selection();
            ui_feedback(UI_FB_NAV);
          }
          break;
        case INPUT_BTN_UP:
          if (nav && s_info_sel > 0) {
            s_info_sel--;
            update_info_selection();
            ui_feedback(UI_FB_NAV);
          }
          break;
        case INPUT_BTN_OK:
          if (press) {
            if (s_info_sel == 0) {
              start_saved_send();
            } else {
              s_delete_generation = s_generation;
              msgbox_open(LV_SYMBOL_TRASH, "Delete signal?", "Delete", "Cancel", info_del_confirm);
            }
          }
          break;
        case INPUT_BTN_BACK:
          if (press) {
            s_view = VIEW_SAVED;
            build_screen();
          }
          break;
        default:
          break;
      }
      break;
  }
}

void ui_subghz_menu_open(void) {
  s_view = VIEW_LIST;
  s_saved_sel = 0;
  build_screen();
}
