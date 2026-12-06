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

#include "wifi_client_ui.h"
#include "esp_attr.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sys_prio.h"

#include "st7789.h"

#include "client_scanner.h"
#include "menu_component_ui.h"
#include "msgbox_ui.h"
#include "ui_chrome.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"
#include "ui_scroll.h"
#include "ui_semantic.h"
#include "control_skin_ui.h"
#include "waves_ui.h"
#include "wifi_service.h"

static const char *TAG = "WIFI_CLI_UI";

#define CLI_HEADER_ICON "/assets/icons/devices.bin"
#define CLI_STATUS_ICON "/assets/icons/wifi_find.bin"
#define CLI_MAX         12
#define TASK_STACK_SIZE 8192
#define TASK_PRIORITY   SYS_PRIO_SERVICE_LO

#define COLOR_STRONG_HEX UI_COL_SUCCESS
#define COLOR_WEAK_HEX   UI_COL_WARNING
#define RSSI_STRONG_DBM  -60

#define SCAN_WAVES_Y_OFS   -6
#define SCAN_CAPTION_Y_OFS 78

#define MAP_BODY_H     (ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H)
#define MAP_PAD        10
#define MAP_AP_X       8
#define MAP_AP_W       96
#define MAP_AP_H       44
#define MAP_CLI_X      (ui_screen_w() - MAP_CLI_W - UI_SCROLL_GUTTER - MAP_PAD)
#define MAP_CLI_W      92
#define MAP_CLI_H      40
#define MAP_LINK_START (MAP_AP_X + MAP_AP_W)
#define MAP_LINK_END   MAP_CLI_X
#define MAP_ROW_HEIGHT 54
#define MAP_CANVAS_H \
  LV_MAX(MAP_BODY_H, LV_MAX(s_ap_count, s_cli_count) * MAP_ROW_HEIGHT + 2 * MAP_PAD)
#define MAP_LINK_W_SEL 3
#define MAP_LINK_W     1

typedef enum { SCAN_RUNNING, SCAN_DONE, SCAN_FAIL } scan_state_t;

static lv_obj_t *s_screen = NULL;
EXT_RAM_BSS_ATTR static menu_component_t s_menu;

static scan_state_t s_scan_state = SCAN_RUNNING;
static bool s_scanning = false;

static int s_cli_count = 0;
static uint8_t s_cli_addr[CLI_MAX][6];
static uint8_t s_cli_bssid[CLI_MAX][6];
static uint8_t s_cli_channel[CLI_MAX];
static int8_t s_cli_rssi[CLI_MAX];
static int s_cli_ap[CLI_MAX];

static int s_ap_count = 0;
static uint8_t s_ap_channel[CLI_MAX];
static int s_ap_sta[CLI_MAX];

static int s_sel = 0;
static lv_obj_t *s_cli_card[CLI_MAX];
static lv_obj_t *s_ap_card[CLI_MAX];
static lv_obj_t *s_link[CLI_MAX];
static lv_point_precise_t s_link_pts[CLI_MAX][2];

static void wifi_client_input(const input_event_t *ev, void *ctx);

static uint32_t link_color(int8_t rssi) {
  return rssi >= RSSI_STRONG_DBM ? COLOR_STRONG_HEX : COLOR_WEAK_HEX;
}

static void derive_aps(void) {
  s_ap_count = 0;
  for (int i = 0; i < s_cli_count; i++) {
    int found = -1;
    for (int a = 0; a < s_ap_count; a++) {
      if (s_ap_channel[a] == s_cli_channel[i]) {
        found = a;
        break;
      }
    }
    if (found < 0) {
      found = s_ap_count;
      s_ap_channel[found] = s_cli_channel[i];
      s_ap_sta[found] = 0;
      s_ap_count++;
    }
    s_cli_ap[i] = found;
    s_ap_sta[found]++;
  }
}

static lv_obj_t *make_card(lv_obj_t *parent, int x, int y, int w, int h) {
  lv_obj_t *card = control_skin_card_create(parent, w, h);
  if (card == NULL)
    return NULL;
  lv_obj_set_pos(card, x, y);
  return card;
}

static void
add_card_text(lv_obj_t *card, const char *title, lv_color_t title_color, const char *sub) {
  if (card == NULL)
    return;
  lv_obj_t *t = lv_label_create(card);
  if (t == NULL)
    return;
  lv_obj_set_size(t, LV_PCT(100), lv_font_get_line_height(&lv_font_montserrat_14));
  lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(t, title);
  lv_obj_set_style_text_color(t, title_color, 0);
  lv_obj_set_style_text_font(t, &lv_font_montserrat_14, 0);
  lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 5);

  lv_obj_t *s = lv_label_create(card);
  if (s == NULL)
    return;
  lv_obj_set_size(s, LV_PCT(100), lv_font_get_line_height(&lv_font_montserrat_12));
  lv_label_set_long_mode(s, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(s, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(s, sub);
  lv_obj_set_style_text_color(s, current_theme.text_secondary, 0);
  lv_obj_set_style_text_font(s, &lv_font_montserrat_12, 0);
  lv_obj_align(s, LV_ALIGN_BOTTOM_MID, 0, -4);
}

static int ap_center_y(int idx) {
  int usable = MAP_CANVAS_H - MAP_PAD * 2;
  return MAP_PAD + (idx * 2 + 1) * usable / (s_ap_count * 2);
}

static int cli_center_y(int idx) {
  int usable = MAP_CANVAS_H - MAP_PAD * 2;
  return MAP_PAD + (idx * 2 + 1) * usable / (s_cli_count * 2);
}

static void apply_selection(void) {
  if (s_sel < 0 || s_sel >= s_cli_count)
    return;
  int sel_ap = s_cli_ap[s_sel];
  for (int a = 0; a < s_ap_count; a++) {
    if (s_ap_card[a] != NULL)
      control_skin_surface_state(s_ap_card[a],
                                 a == sel_ap ? CONTROL_SKIN_FOCUS : CONTROL_SKIN_REST);
  }
  for (int i = 0; i < s_cli_count; i++) {
    bool on = i == s_sel;
    if (s_cli_card[i] != NULL)
      control_skin_surface_state(s_cli_card[i], on ? CONTROL_SKIN_FOCUS : CONTROL_SKIN_REST);
    if (s_link[i] != NULL) {
      lv_obj_set_style_line_width(s_link[i], on ? MAP_LINK_W_SEL : MAP_LINK_W, 0);
      lv_obj_set_style_line_color(
          s_link[i], on ? current_theme.border_accent : lv_color_hex(link_color(s_cli_rssi[i])), 0);
    }
  }
  if (s_cli_card[s_sel] != NULL)
    ui_scroll_reveal(s_cli_card[s_sel]);
}

static void build_map(void) {
  ui_chrome_header(s_screen, "Clients", CLI_HEADER_ICON);

  memset(s_cli_card, 0, sizeof(s_cli_card));
  memset(s_ap_card, 0, sizeof(s_ap_card));
  memset(s_link, 0, sizeof(s_link));
  lv_obj_t *body = lv_obj_create(s_screen);
  if (body == NULL) {
    ESP_LOGE(TAG, "Cannot allocate client map");
    ui_chrome_footer(s_screen, "Map unavailable / BACK exit");
    return;
  }
  lv_obj_set_size(body, ui_screen_w(), MAP_BODY_H);
  lv_obj_align(body, LV_ALIGN_TOP_MID, 0, UI_CHROME_HEADER_H);
  ui_scroll_vertical(body);
  lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(body, 0, 0);
  lv_obj_set_style_pad_all(body, 0, 0);

  for (int i = 0; i < s_cli_count; i++) {
    int ay = ap_center_y(s_cli_ap[i]);
    int cy = cli_center_y(i);
    s_link_pts[i][0].x = MAP_LINK_START;
    s_link_pts[i][0].y = ay;
    s_link_pts[i][1].x = MAP_LINK_END;
    s_link_pts[i][1].y = cy;
    lv_obj_t *line = lv_line_create(body);
    if (line == NULL) {
      ESP_LOGE(TAG, "Cannot allocate client link");
      continue;
    }
    lv_obj_align(line, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    lv_line_set_points(line, s_link_pts[i], 2);
    s_link[i] = line;
  }

  for (int a = 0; a < s_ap_count; a++) {
    int y = ap_center_y(a) - MAP_AP_H / 2;
    lv_obj_t *card = make_card(body, MAP_AP_X, y, MAP_AP_W, MAP_AP_H);
    char title[12];
    char sub[16];
    snprintf(title, sizeof(title), "CH %d", s_ap_channel[a]);
    snprintf(sub, sizeof(sub), "%d sta", s_ap_sta[a]);
    add_card_text(card, title, current_theme.text_main, sub);
    s_ap_card[a] = card;
  }

  for (int i = 0; i < s_cli_count; i++) {
    int y = cli_center_y(i) - MAP_CLI_H / 2;
    lv_obj_t *card = make_card(body, MAP_CLI_X, y, MAP_CLI_W, MAP_CLI_H);
    char title[12];
    char sub[12];
    snprintf(title, sizeof(title), "STA %02X", s_cli_addr[i][5]);
    snprintf(sub, sizeof(sub), "%d dBm", s_cli_rssi[i]);
    add_card_text(card, title, lv_color_hex(link_color(s_cli_rssi[i])), sub);
    s_cli_card[i] = card;
  }

  apply_selection();
  ui_chrome_footer(s_screen,
                   LV_SYMBOL_UP LV_SYMBOL_DOWN " Sel  " LV_SYMBOL_OK " Detail  " LV_SYMBOL_LEFT
                                               " Back");
}

static void open_detail(void) {
  char msg[96];
  snprintf(msg,
           sizeof(msg),
           "STA %02X:%02X:%02X:%02X:%02X:%02X\nAP  %02X:%02X:%02X:%02X:%02X:%02X\nCH %d   %d dBm",
           s_cli_addr[s_sel][0],
           s_cli_addr[s_sel][1],
           s_cli_addr[s_sel][2],
           s_cli_addr[s_sel][3],
           s_cli_addr[s_sel][4],
           s_cli_addr[s_sel][5],
           s_cli_bssid[s_sel][0],
           s_cli_bssid[s_sel][1],
           s_cli_bssid[s_sel][2],
           s_cli_bssid[s_sel][3],
           s_cli_bssid[s_sel][4],
           s_cli_bssid[s_sel][5],
           s_cli_channel[s_sel],
           s_cli_rssi[s_sel]);
  msgbox_open_info(
      "/assets/icons/smartphone.bin", "Client", msg, lv_color_hex(link_color(s_cli_rssi[s_sel])));
}

static void build_screen(void) {
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }

  s_screen = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(s_screen, current_theme.screen_base, 0);
  lv_obj_set_style_bg_opa(s_screen, LV_OPA_COVER, 0);
  lv_obj_remove_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);

  s_menu = (menu_component_t){0};

  if (s_scan_state == SCAN_RUNNING) {
    ui_chrome_header(s_screen, "Clients", CLI_HEADER_ICON);
    waves_create(s_screen, LV_ALIGN_CENTER, 0, SCAN_WAVES_Y_OFS, LV_SYMBOL_WIFI, CLI_STATUS_ICON);
    lv_obj_t *caption = lv_label_create(s_screen);
    lv_label_set_text(caption, "Scanning...");
    lv_obj_set_style_text_color(caption, current_theme.text_main, 0);
    lv_obj_set_style_text_font(caption, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_align(caption, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(caption, LV_ALIGN_CENTER, 0, SCAN_CAPTION_Y_OFS);
    ui_chrome_footer(s_screen, LV_SYMBOL_LEFT "  Back");
  } else if (s_scan_state == SCAN_FAIL) {
    s_menu = menu_component_create(s_screen, "Clients", CLI_HEADER_ICON);
    menu_component_add_item(&s_menu, CLI_STATUS_ICON, "Scan failed (C5?)");
  } else if (s_cli_count == 0) {
    s_menu = menu_component_create(s_screen, "Clients", CLI_HEADER_ICON);
    menu_component_add_item(&s_menu, CLI_STATUS_ICON, "No clients found");
  } else {
    build_map();
  }

  ui_input_set_screen_handler(wifi_client_input, NULL);

  ui_screen_load_owned(&s_screen, s_screen);
}

static void scan_done_cb(void *unused) {
  (void)unused;
  if (ui_current_screen() != SCREEN_WIFI_CLIENTS)
    return;
  build_screen();
  ESP_LOGI(TAG, "client scan finished: state=%d, %d client(s)", (int)s_scan_state, s_cli_count);
}

static void wifi_client_task(void *arg) {
  (void)arg;
  int count = 0;

  wifi_service_start();
  if (client_scanner_start()) {
    uint16_t found = 0;
    client_scanner_record_t *recs = client_scanner_get_results(&found);
    if (recs != NULL) {
      for (uint16_t i = 0; i < found && count < CLI_MAX; i++) {
        memcpy(s_cli_addr[count], recs[i].client_mac, sizeof(s_cli_addr[count]));
        memcpy(s_cli_bssid[count], recs[i].bssid, sizeof(s_cli_bssid[count]));
        s_cli_channel[count] = recs[i].channel;
        s_cli_rssi[count] = recs[i].rssi;
        count++;
      }
    }
    client_scanner_free_results();
  }

  s_cli_count = count;
  derive_aps();
  s_scan_state = SCAN_DONE;
  s_scanning = false;
  ui_async_call(scan_done_cb, NULL);
  vTaskDelete(NULL);
}

static void wifi_client_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  const bool nav = press || (ev->action == INPUT_ACTION_REPEAT);
  const bool map = (s_scan_state == SCAN_DONE && s_cli_count > 0);

  switch (ev->button) {
    case INPUT_BTN_DOWN:
      if (nav) {
        if (map) {
          s_sel = (s_sel + 1) % s_cli_count;
          apply_selection();
        } else {
          menu_component_next(&s_menu);
        }
      }
      break;
    case INPUT_BTN_UP:
      if (nav) {
        if (map) {
          s_sel = (s_sel - 1 + s_cli_count) % s_cli_count;
          apply_selection();
        } else {
          menu_component_prev(&s_menu);
        }
      }
      break;
    case INPUT_BTN_BACK:
      if (press)
        ui_switch_screen(SCREEN_WIFI_MENU);
      break;
    case INPUT_BTN_OK:
    case INPUT_BTN_RIGHT:
      if (press && map)
        open_detail();
      break;
    default:
      break;
  }
}

void ui_wifi_client_open(void) {
  s_scan_state = SCAN_RUNNING;
  s_cli_count = 0;
  s_ap_count = 0;
  s_sel = 0;
  build_screen();

  if (!s_scanning) {
    s_scanning = true;
    if (xTaskCreatePinnedToCore(wifi_client_task,
                                "wifi_cli",
                                TASK_STACK_SIZE,
                                NULL,
                                TASK_PRIORITY,
                                NULL,
                                SYS_CORE_RADIO) != pdPASS) {
      s_scanning = false;
      s_scan_state = SCAN_FAIL;
      build_screen();
    }
  }

  ESP_LOGI(TAG, "Client scan screen opened");
}
