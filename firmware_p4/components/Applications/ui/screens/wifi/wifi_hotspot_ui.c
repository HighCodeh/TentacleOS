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

#include "wifi_hotspot_ui.h"

#include <string.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"

#include "led_control.h"
#include "button_ui.h"
#include "sys_prio.h"
#include "ui_chrome.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_semantic.h"
#include "ui_theme.h"
#include "wifi_service.h"
#include "wifi_hotspot_preset.h"

#define TASK_STACK_SIZE 4096
#define REFRESH_MS      250
#define CONTENT_MARGIN  12
#define CONTENT_GAP     8
#define VIEW_COLUMNS    2
#define ACTION_HEIGHT   34
#define STATUS_TOP      30
#define STATUS_DOT      8
#define STATUS_TEXT_X   14
#define DETAIL_TOP      64
#define DETAIL_STEP     26
#define DETAIL_LINE     18
#define WIDE_FIELD_STEP 40

typedef enum {
  WIFI_HOTSPOT_ACTION_TOGGLE,
  WIFI_HOTSPOT_ACTION_ETHERNET,
  WIFI_HOTSPOT_ACTION_COUNT,
} wifi_hotspot_action_t;

static const char *TAG = "HOTSPOT_UI";
static lv_obj_t *s_screen;
static lv_timer_t *s_timer;
static lv_obj_t *s_body;
static lv_obj_t *s_status;
static lv_obj_t *s_status_dot;
static lv_obj_t *s_footer;
static button_ui_t s_actions[WIFI_HOTSPOT_ACTION_COUNT];
static wifi_hotspot_action_t s_selected;
static bool s_is_view_ready;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_requested, s_busy, s_online;
static esp_err_t s_error;

static void input(const input_event_t *event, void *context);

static void apply_task(void *unused) {
  (void)unused;
  for (;;) {
    portENTER_CRITICAL(&s_lock);
    bool requested = s_requested;
    portEXIT_CRITICAL(&s_lock);
    esp_err_t error = requested ? wifi_service_save_ap_config(WIFI_HOTSPOT_PRESET_SSID,
                                                              WIFI_HOTSPOT_PRESET_PASSWORD,
                                                              WIFI_HOTSPOT_PRESET_MAX_CLIENTS,
                                                              WIFI_HOTSPOT_PRESET_IP,
                                                              true)
                                : wifi_service_set_enabled(false);
    portENTER_CRITICAL(&s_lock);
    s_error = error;
    if (error == ESP_OK)
      s_online = requested;
    bool again = s_requested != requested;
    if (!again)
      s_busy = false;
    portEXIT_CRITICAL(&s_lock);
    if (error != ESP_OK) {
      ESP_LOGE(TAG, "Hotspot change failed: %s", esp_err_to_name(error));
      led_signal_error();
    } else {
      ESP_LOGI(TAG, "Hotspot %s", requested ? "enabled" : "disabled");
      led_signal_info();
    }
    if (!again)
      break;
  }
  vTaskDeleteWithCaps(NULL);
}

static void request(bool enabled) {
  portENTER_CRITICAL(&s_lock);
  s_requested = enabled;
  bool start = !s_busy;
  s_busy = true;
  portEXIT_CRITICAL(&s_lock);
  if (start && xTaskCreatePinnedToCoreWithCaps(apply_task,
                                               "ap_ctl",
                                               TASK_STACK_SIZE,
                                               NULL,
                                               SYS_PRIO_SERVICE_LO,
                                               NULL,
                                               SYS_CORE_RADIO,
                                               MALLOC_CAP_SPIRAM) != pdPASS) {
    portENTER_CRITICAL(&s_lock);
    s_busy = false;
    s_error = ESP_ERR_NO_MEM;
    portEXIT_CRITICAL(&s_lock);
    ESP_LOGE(TAG, "Hotspot task allocation failed");
    led_signal_error();
  }
}

static void refresh(lv_timer_t *timer) {
  (void)timer;
  if (!s_is_view_ready)
    return;
  portENTER_CRITICAL(&s_lock);
  bool busy = s_busy, online = s_online;
  esp_err_t error = s_error;
  portEXIT_CRITICAL(&s_lock);
  lv_label_set_text(s_status,
                    s_timer == NULL   ? "Unavailable"
                    : busy            ? "Applying..."
                    : error != ESP_OK ? "Failed - retry"
                    : online          ? "Online"
                                      : "Offline");
  uint32_t color = s_timer == NULL || error != ESP_OK ? UI_COL_DANGER
                   : busy                             ? UI_COL_WARNING
                   : online                           ? UI_COL_SUCCESS
                                                      : UI_COL_WARNING;
  lv_obj_set_style_bg_color(
      s_status_dot, ui_semantic_on_surface(color, current_theme.screen_base), 0);
  button_ui_set_text(&s_actions[WIFI_HOTSPOT_ACTION_TOGGLE],
                     busy     ? "Please wait"
                     : online ? "Stop hotspot"
                              : "Start hotspot");
  for (size_t i = 0; i < WIFI_HOTSPOT_ACTION_COUNT; i++) {
    button_ui_set_selected(&s_actions[i], i == s_selected);
    button_ui_set_dim(&s_actions[i], i == WIFI_HOTSPOT_ACTION_TOGGLE && (busy || s_timer == NULL));
  }
  ui_chrome_footer_set_text(s_footer, "OK select   BACK exit");
}

void ui_wifi_hotspot_stop(void) {
  if (s_timer != NULL) {
    lv_timer_delete(s_timer);
    s_timer = NULL;
  }
  portENTER_CRITICAL(&s_lock);
  bool active = s_requested || s_online;
  portEXIT_CRITICAL(&s_lock);
  if (active)
    request(false);
}

static void deleted(lv_event_t *event) {
  if (lv_event_get_target(event) != s_screen)
    return;
  ui_wifi_hotspot_stop();
  s_screen = NULL;
  s_body = NULL;
  s_status = NULL;
  s_status_dot = NULL;
  s_footer = NULL;
  memset(s_actions, 0, sizeof(s_actions));
  s_is_view_ready = false;
}

static void input(const input_event_t *event, void *context) {
  (void)context;
  bool press = event->action == INPUT_ACTION_PRESS;
  bool nav = press || event->action == INPUT_ACTION_REPEAT;
  if (event->button == INPUT_BTN_BACK && press) {
    ui_switch_screen(SCREEN_WIFI_MENU);
    return;
  }
  if (!s_is_view_ready)
    return;
  if ((event->button == INPUT_BTN_UP || event->button == INPUT_BTN_DOWN) && nav)
    s_selected = s_selected == WIFI_HOTSPOT_ACTION_TOGGLE ? WIFI_HOTSPOT_ACTION_ETHERNET
                                                          : WIFI_HOTSPOT_ACTION_TOGGLE;
  if (event->button == INPUT_BTN_OK && press && s_selected == WIFI_HOTSPOT_ACTION_TOGGLE) {
    portENTER_CRITICAL(&s_lock);
    bool busy = s_busy, enabled = !s_online;
    portEXIT_CRITICAL(&s_lock);
    if (!busy && s_timer != NULL)
      request(enabled);
  }
  if (event->button == INPUT_BTN_OK && press && s_selected == WIFI_HOTSPOT_ACTION_ETHERNET) {
    ui_switch_screen(SCREEN_WIFI_ETHERNET);
    return;
  }
  refresh(NULL);
}

static void action_clicked(lv_event_t *event) {
  s_selected = (wifi_hotspot_action_t)(uintptr_t)lv_event_get_user_data(event);
  input(&(input_event_t){.button = INPUT_BTN_OK, .action = INPUT_ACTION_PRESS}, NULL);
}

static lv_obj_t *make_label(lv_obj_t *parent, const char *text, const lv_font_t *font) {
  lv_obj_t *label = lv_label_create(parent);
  if (label == NULL)
    return NULL;
  lv_label_set_text(label, text);
  lv_obj_set_style_text_font(label, font, 0);
  lv_obj_set_style_text_color(label, current_theme.text_main, 0);
  return label;
}

void ui_wifi_hotspot_open(void) {
  ui_wifi_hotspot_stop();
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  s_is_view_ready = false;
  s_selected = WIFI_HOTSPOT_ACTION_TOGGLE;
  ui_input_set_screen_handler(input, NULL);
  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL)
    goto cleanup;
  lv_obj_add_event_cb(s_screen, deleted, LV_EVENT_DELETE, NULL);
  bool was_status_enabled = ui_chrome_status_enabled();
  ui_chrome_set_status_enabled(true);
  ui_chrome_set_breadcrumb_root("HOTSPOT");
  lv_obj_t *header = ui_chrome_header(s_screen, "HOTSPOT", "/assets/icons/wifi_tethering.bin");
  ui_chrome_set_status_enabled(was_status_enabled);
  if (header == NULL)
    goto cleanup;
  s_footer = ui_chrome_footer(s_screen, "OK select   BACK exit");
  if (s_footer == NULL)
    goto cleanup;

  const bool is_wide = ui_screen_w() > ui_screen_h();
  const int32_t width = ui_screen_w() - VIEW_COLUMNS * CONTENT_MARGIN;
  const int32_t height =
      ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H - VIEW_COLUMNS * CONTENT_GAP;
  const int32_t column_width = (width - CONTENT_GAP) / VIEW_COLUMNS;
  s_body = lv_obj_create(s_screen);
  if (s_body == NULL)
    goto cleanup;
  lv_obj_remove_style_all(s_body);
  lv_obj_remove_flag(s_body, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(s_body, width, height);
  lv_obj_set_pos(s_body, CONTENT_MARGIN, UI_CHROME_HEADER_H + CONTENT_GAP);

  lv_obj_t *network = make_label(s_body, WIFI_HOTSPOT_PRESET_SSID, &lv_font_montserrat_16);
  s_status = make_label(s_body, "Offline", &lv_font_montserrat_14);
  s_status_dot = lv_obj_create(s_body);
  if (network == NULL || s_status == NULL || s_status_dot == NULL)
    goto cleanup;
  lv_obj_set_width(network, is_wide ? column_width : width);
  lv_label_set_long_mode(network, LV_LABEL_LONG_SCROLL_CIRCULAR);
  lv_obj_set_pos(s_status, STATUS_TEXT_X, STATUS_TOP);
  lv_obj_remove_style_all(s_status_dot);
  lv_obj_set_size(s_status_dot, STATUS_DOT, STATUS_DOT);
  lv_obj_set_pos(s_status_dot, 0, STATUS_TOP + CONTENT_GAP / VIEW_COLUMNS);
  lv_obj_set_style_radius(s_status_dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(s_status_dot, LV_OPA_COVER, 0);

  const char *titles[] = {"Security", "Gateway"};
  const char *values[] = {WIFI_HOTSPOT_PRESET_PASSWORD[0] ? "WPA2-PSK" : "Open",
                          WIFI_HOTSPOT_PRESET_IP};
  for (size_t i = 0; i < sizeof(titles) / sizeof(titles[0]); i++) {
    lv_obj_t *title = make_label(s_body, titles[i], &lv_font_montserrat_12);
    lv_obj_t *value = make_label(s_body, values[i], &lv_font_montserrat_14);
    if (title == NULL || value == NULL)
      goto cleanup;
    lv_obj_set_style_text_color(title, current_theme.text_secondary, 0);
    int32_t top = is_wide ? (int32_t)i * WIDE_FIELD_STEP : DETAIL_TOP + (int32_t)i * DETAIL_STEP;
    lv_obj_set_pos(title, is_wide ? column_width + CONTENT_GAP : 0, top);
    lv_obj_set_width(value, column_width);
    lv_obj_set_pos(value, column_width + CONTENT_GAP, top + (is_wide ? DETAIL_LINE : 0));
    lv_obj_set_style_text_align(value, is_wide ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_RIGHT, 0);
  }

  for (size_t i = 0; i < WIFI_HOTSPOT_ACTION_COUNT; i++) {
    s_actions[i] =
        button_ui_create(s_body,
                         is_wide ? column_width : width,
                         ACTION_HEIGHT,
                         i == WIFI_HOTSPOT_ACTION_TOGGLE ? "Start hotspot" : "USB Ethernet",
                         NULL,
                         NULL);
    if (s_actions[i].obj == NULL)
      goto cleanup;
    int32_t top = height - ACTION_HEIGHT;
    if (!is_wide && i == WIFI_HOTSPOT_ACTION_ETHERNET)
      top -= ACTION_HEIGHT + CONTENT_GAP;
    lv_obj_set_pos(s_actions[i].obj,
                   is_wide && i == WIFI_HOTSPOT_ACTION_TOGGLE ? column_width + CONTENT_GAP : 0,
                   top);
    lv_obj_add_event_cb(s_actions[i].obj, action_clicked, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
  }
  s_is_view_ready = true;
  s_timer = lv_timer_create(refresh, REFRESH_MS, NULL);
  if (s_timer == NULL) {
    ESP_LOGE(TAG, "Hotspot refresh allocation failed");
    led_signal_error();
  }
  refresh(NULL);
  ui_screen_load_owned(&s_screen, s_screen);
  return;

cleanup:
  ESP_LOGE(TAG, "Hotspot view allocation failed");
  led_signal_error();
  if (s_body != NULL) {
    lv_obj_delete(s_body);
    s_body = NULL;
  }
  if (s_footer != NULL)
    ui_chrome_footer_set_text(s_footer, "Unavailable   BACK exit");
  if (s_screen != NULL)
    ui_screen_load_owned(&s_screen, s_screen);
}
