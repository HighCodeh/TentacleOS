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

#include "wifi_evil_twin_ui.h"

#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"

#include "evil_twin.h"
#include "led_control.h"
#include "menu_component_ui.h"
#include "spi_protocol.h"
#include "sys_prio.h"
#include "tos_path.h"
#include "tos_storage_paths.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"
#include "waves_ui.h"
#include "wifi_live_scan_ui.h"

static const char *TAG = "WIFI_EVIL_TWIN_UI";
static const char *ET_ICON = "/assets/icons/wifi_tethering.bin";
static const char *HTML_ICON = "/assets/icons/description.bin";

#define ET_AP_MAX         20
#define ET_TMPL_PAGE_SIZE EVIL_TWIN_MAX_TEMPLATES
#define ET_SSID_LEN       33
#define ET_PW_LEN         64
#define ET_STATUS_LEN     48
#define ET_RESULT_LEN     96
#define ET_TITLE_LEN      36
#define ET_HINT_LEN       48
#define ET_PATH_MAX       256
#define ET_POLL_MS        500
#define TASK_STACK_SIZE   8192
#define TASK_PRIORITY     SYS_PRIO_SERVICE_LO
#define ET_MODE_DEFAULT   0
#define ET_MODE_CUSTOM    1
#define ET_THANKS_DEFAULT 0

#define ET_WAVES_Y_OFS      4
#define ET_CAPTION_Y_OFS    64
#define ET_CAPTION_COMPACT  50
#define ET_COMPACT_HEIGHT   260
#define ET_STATUS_TOP_PAD   8
#define ET_SSID_TOP_PAD     28
#define ET_LABEL_WIDTH_PCT  90
#define ET_LABEL_LINE_SPACE 2

typedef enum {
  ET_SCANNING,
  ET_PICK,
  ET_PICK_MODE,
  ET_LOADING_TEMPLATES,
  ET_PICK_INDEX,
  ET_PICK_THANKS,
  ET_ATTACK,
} et_state_t;

static lv_obj_t *s_screen = NULL;
EXT_RAM_BSS_ATTR static menu_component_t s_menu;

static lv_obj_t *s_status_label = NULL;
static lv_obj_t *s_ssid_label = NULL;
static lv_obj_t *s_result_label = NULL;

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

static et_state_t s_state = ET_SCANNING;
static bool s_is_scanning = false;
static bool s_is_scan_cued = false;
static int s_ap_count = 0;
static uint16_t s_ap_page = 0;
static char s_ap_ssids[ET_AP_MAX][ET_SSID_LEN];

static evil_twin_template_catalog_t s_catalog;
static evil_twin_template_catalog_t s_pending_catalog;
static esp_err_t s_pending_err = ESP_OK;
static uint32_t s_pending_gen = 0;
static uint32_t s_tmpl_scan_gen = 0;
static bool s_is_tmpl_scanning = false;
static esp_err_t s_template_list_err = ESP_OK;
static size_t s_index_page = 0;
static size_t s_thanks_page = 0;
static int s_thanks_initial_sel = ET_THANKS_DEFAULT;
static bool s_use_custom = false;
static bool s_has_custom_thanks = false;
static char s_selected_index_name[EVIL_TWIN_TMPL_NAME_MAX];
static char s_selected_thanks_name[EVIL_TWIN_TMPL_NAME_MAX];

static char s_target_ssid[ET_SSID_LEN];
static char s_password[ET_PW_LEN];
static char s_status_text[ET_STATUS_LEN];
static char s_result_text[ET_RESULT_LEN];
static volatile bool s_is_attacking = false;
static volatile bool s_is_stop_requested = false;
static volatile uint32_t s_attack_gen = 0;
static bool s_is_captured = false;
static bool s_is_error = false;
static bool s_is_saved = false;

static void wifi_evil_twin_input(const input_event_t *ev, void *ctx);

static bool template_scan_cancelled(void *context) {
  uint32_t generation = (uint32_t)(uintptr_t)context;
  bool is_cancelled;
  portENTER_CRITICAL(&s_lock);
  is_cancelled = generation != s_tmpl_scan_gen;
  portEXIT_CRITICAL(&s_lock);
  return is_cancelled;
}

static size_t template_page_count(void) {
  if (s_catalog.count == 0)
    return 1;
  return (s_catalog.count + ET_TMPL_PAGE_SIZE - 1U) / ET_TMPL_PAGE_SIZE;
}

static size_t page_item_count(size_t page) {
  size_t start = page * ET_TMPL_PAGE_SIZE;
  if (start >= s_catalog.count)
    return 0;
  size_t remaining = s_catalog.count - start;
  return (remaining > ET_TMPL_PAGE_SIZE) ? ET_TMPL_PAGE_SIZE : remaining;
}

static void screen_deleted_cb(lv_event_t *ev) {
  if (lv_event_get_target(ev) != s_screen)
    return;
  s_screen = NULL;
  s_status_label = NULL;
  s_ssid_label = NULL;
  s_result_label = NULL;
}

static void refresh_attack_labels(void) {
  if (s_status_label != NULL) {
    lv_label_set_text(s_status_label, s_status_text);
    lv_obj_set_style_text_color(
        s_status_label, s_is_error ? current_theme.border_accent : current_theme.text_main, 0);
  }
  if (s_result_label != NULL) {
    lv_label_set_text(s_result_label, s_result_text);
    lv_color_t color =
        (s_is_captured || s_is_error) ? current_theme.border_accent : current_theme.border_inactive;
    lv_obj_set_style_text_color(s_result_label, color, 0);
  }
}

static void build_screen(void) {
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }
  s_status_label = NULL;
  s_ssid_label = NULL;
  s_result_label = NULL;

  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL) {
    ESP_LOGE(TAG, "Failed to allocate Evil Twin screen");
    led_signal_error();
    return;
  }
  lv_obj_add_event_cb(s_screen, screen_deleted_cb, LV_EVENT_DELETE, NULL);

  s_menu = (menu_component_t){0};

  int32_t caption_y = (lv_display_get_vertical_resolution(NULL) <= ET_COMPACT_HEIGHT)
                          ? ET_CAPTION_COMPACT
                          : ET_CAPTION_Y_OFS;

  if (s_state == ET_SCANNING) {
    ui_chrome_header(s_screen, "EVIL TWIN", ET_ICON);
    waves_create(s_screen, LV_ALIGN_CENTER, 0, ET_WAVES_Y_OFS, LV_SYMBOL_WIFI, ET_ICON);
    lv_obj_t *cap = lv_label_create(s_screen);
    lv_label_set_text(cap, "Scanning APs...");
    lv_obj_set_style_text_color(cap, current_theme.text_main, 0);
    lv_obj_set_style_text_font(cap, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_align(cap, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(cap, LV_ALIGN_CENTER, 0, caption_y);
    ui_chrome_footer(s_screen, LV_SYMBOL_LEFT "  Back");
  } else if (s_state == ET_LOADING_TEMPLATES) {
    ui_chrome_header(s_screen, "LOGIN HTML", HTML_ICON);
    waves_create(s_screen, LV_ALIGN_CENTER, 0, ET_WAVES_Y_OFS, NULL, HTML_ICON);
    lv_obj_t *cap = lv_label_create(s_screen);
    lv_label_set_text(cap, "Loading templates...");
    lv_obj_set_style_text_color(cap, current_theme.text_main, 0);
    lv_obj_set_style_text_font(cap, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_align(cap, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(cap, LV_ALIGN_CENTER, 0, caption_y);
    ui_chrome_footer(s_screen, "BACK: Cancel");
  } else if (s_state == ET_PICK) {
    s_menu = menu_component_create(s_screen, "EVIL TWIN", ET_ICON);
    if (s_ap_count == 0) {
      menu_component_add_item(&s_menu, ET_ICON, "No networks found");
      menu_component_set_hint(&s_menu, "BACK exit");
    } else {
      for (int i = 0; i < s_ap_count; i++)
        menu_component_add_item(&s_menu, ET_ICON, s_ap_ssids[i]);
      menu_component_set_hint(&s_menu, "LEFT/RIGHT page | OK select | BACK");
    }
  } else if (s_state == ET_PICK_MODE) {
    s_menu = menu_component_create(s_screen, "PORTAL HTML", HTML_ICON);
    menu_component_add_item(&s_menu, ET_ICON, "Default (C5 Flash)");
    menu_component_add_item(&s_menu, HTML_ICON, "Custom (microSD)");
    menu_component_select(&s_menu, s_use_custom ? ET_MODE_CUSTOM : ET_MODE_DEFAULT);
    menu_component_set_hint(&s_menu, "OK select   BACK networks");
  } else if (s_state == ET_PICK_INDEX) {
    size_t pages = template_page_count();
    if (s_index_page >= pages)
      s_index_page = 0;
    char title[ET_TITLE_LEN];
    if (pages > 1)
      snprintf(
          title, sizeof(title), "LOGIN HTML %u/%u", (unsigned)(s_index_page + 1), (unsigned)pages);
    else
      snprintf(title, sizeof(title), "LOGIN HTML");

    s_menu = menu_component_create(s_screen, title, HTML_ICON);
    if (s_template_list_err != ESP_OK) {
      const char *msg = (s_template_list_err == ESP_ERR_NOT_FOUND)       ? "Templates dir missing"
                        : (s_template_list_err == ESP_ERR_NO_MEM)        ? "Out of memory"
                        : (s_template_list_err == ESP_ERR_INVALID_STATE) ? "SD scan busy, retry"
                                                                         : "SD card unavailable";
      menu_component_add_item(&s_menu, HTML_ICON, msg);
      menu_component_set_hint(&s_menu, "BACK mode");
    } else if (s_catalog.count == 0) {
      const char *empty_msg =
          (s_catalog.skipped_html_count > 0) ? "No valid UTF-8 .html" : "No .html files found";
      menu_component_add_item(&s_menu, HTML_ICON, empty_msg);
      char hint[ET_HINT_LEN];
      if (s_catalog.skipped_html_count > 0)
        snprintf(hint,
                 sizeof(hint),
                 "%u invalid skipped   BACK",
                 (unsigned)s_catalog.skipped_html_count);
      else
        snprintf(hint, sizeof(hint), "Add UTF-8 .html in SD   BACK");
      menu_component_set_hint(&s_menu, hint);
    } else {
      size_t start = s_index_page * ET_TMPL_PAGE_SIZE;
      size_t items = page_item_count(s_index_page);
      for (size_t i = 0; i < items; ++i)
        menu_component_add_file(&s_menu, FILE_ICON_FILE, s_catalog.names[start + i], "Login");
      char hint[ET_HINT_LEN];
      if (pages > 1)
        snprintf(hint,
                 sizeof(hint),
                 "L/R page | OK next%s",
                 s_catalog.is_truncated ? " (catalog truncated)" : "");
      else if (s_catalog.skipped_html_count > 0)
        snprintf(hint,
                 sizeof(hint),
                 "OK next | %u invalid skipped",
                 (unsigned)s_catalog.skipped_html_count);
      else
        snprintf(hint, sizeof(hint), "OK next   BACK mode");
      menu_component_set_hint(&s_menu, hint);
    }
  } else if (s_state == ET_PICK_THANKS) {
    size_t pages = template_page_count();
    if (s_thanks_page >= pages)
      s_thanks_page = 0;
    char title[ET_TITLE_LEN];
    if (pages > 1)
      snprintf(title,
               sizeof(title),
               "THANKS HTML %u/%u",
               (unsigned)(s_thanks_page + 1),
               (unsigned)pages);
    else
      snprintf(title, sizeof(title), "THANK-YOU HTML");

    s_menu = menu_component_create(s_screen, title, HTML_ICON);
    menu_component_add_item(&s_menu, ET_ICON, "Default (C5 Flash)");
    size_t start = s_thanks_page * ET_TMPL_PAGE_SIZE;
    size_t items = page_item_count(s_thanks_page);
    for (size_t i = 0; i < items; ++i)
      menu_component_add_file(&s_menu, FILE_ICON_FILE, s_catalog.names[start + i], "Thanks");
    int sel = s_thanks_initial_sel;
    if (sel < 0 || (size_t)sel > items)
      sel = ET_THANKS_DEFAULT;
    menu_component_select(&s_menu, sel);
    s_thanks_initial_sel = ET_THANKS_DEFAULT;
    menu_component_set_hint(&s_menu,
                            (pages > 1) ? "L/R page | OK start | BACK" : "OK start   BACK login");
  } else {
    ui_chrome_header(s_screen, "EVIL TWIN", ET_ICON);

    s_status_label = lv_label_create(s_screen);
    lv_label_set_text(s_status_label, s_status_text);
    lv_obj_set_style_text_color(s_status_label, current_theme.text_main, 0);
    lv_obj_set_style_text_font(s_status_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_align(s_status_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_status_label, LV_ALIGN_TOP_MID, 0, UI_CHROME_HEADER_H + ET_STATUS_TOP_PAD);

    s_ssid_label = lv_label_create(s_screen);
    lv_label_set_text_fmt(s_ssid_label, "SSID: %s", s_target_ssid);
    lv_obj_set_style_text_color(s_ssid_label, current_theme.border_accent, 0);
    lv_obj_set_style_text_font(s_ssid_label, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_align(s_ssid_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(s_ssid_label, LV_PCT(ET_LABEL_WIDTH_PCT));
    lv_label_set_long_mode(s_ssid_label, LV_LABEL_LONG_DOT);
    lv_obj_align(s_ssid_label, LV_ALIGN_TOP_MID, 0, UI_CHROME_HEADER_H + ET_SSID_TOP_PAD);

    waves_create(s_screen, LV_ALIGN_CENTER, 0, ET_WAVES_Y_OFS, NULL, NULL);

    s_result_label = lv_label_create(s_screen);
    lv_obj_set_style_text_font(s_result_label, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_align(s_result_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(s_result_label, ET_LABEL_LINE_SPACE, 0);
    lv_obj_set_width(s_result_label, LV_PCT(ET_LABEL_WIDTH_PCT));
    lv_label_set_long_mode(s_result_label, LV_LABEL_LONG_WRAP);
    lv_obj_align(s_result_label, LV_ALIGN_CENTER, 0, caption_y);

    refresh_attack_labels();

    ui_chrome_footer(s_screen, "BACK: Stop");
  }

  ui_input_set_screen_handler(wifi_evil_twin_input, NULL);
  ui_screen_load_owned(&s_screen, s_screen);
}

static void scan_done_cb(void *unused) {
  (void)unused;
  if (ui_current_screen() != SCREEN_WIFI_EVIL_TWIN)
    return;
  s_state = ET_PICK;
  build_screen();
  if (s_ap_count > 0 && !s_is_scan_cued) {
    s_is_scan_cued = true;
    ui_feedback(UI_FB_READ);
  }
}

static void ap_scan_task(void *arg) {
  (void)arg;

  int n = 0;
  wifi_live_scan_status_t status;
  wifi_live_scan_get_status(&status);
  uint16_t count = status.count;
  for (uint16_t i = s_ap_page * ET_AP_MAX;
       i < count && i < (s_ap_page + 1) * ET_AP_MAX && n < ET_AP_MAX;
       i++) {
    wifi_ap_record_t record;
    if (wifi_live_scan_get_record(i, &record) != ESP_OK)
      continue;
    // Cloning is by SSID, so skip hidden networks (masked as a placeholder).
    if (record.ssid[0] == '\0' || strcmp((const char *)record.ssid, "[rede oculta]") == 0)
      continue;
    strncpy(s_ap_ssids[n], (const char *)record.ssid, ET_SSID_LEN - 1);
    s_ap_ssids[n][ET_SSID_LEN - 1] = '\0';
    n++;
  }

  s_ap_count = n;
  s_is_scanning = false;
  scan_done_cb(NULL);
}

static void templates_loaded_cb(void *unused) {
  (void)unused;

  evil_twin_template_catalog_t loaded = {0};
  esp_err_t err = ESP_OK;
  uint32_t gen = 0;
  uint32_t current_gen = 0;

  portENTER_CRITICAL(&s_lock);
  loaded = s_pending_catalog;
  memset(&s_pending_catalog, 0, sizeof(s_pending_catalog));
  err = s_pending_err;
  gen = s_pending_gen;
  current_gen = s_tmpl_scan_gen;
  portEXIT_CRITICAL(&s_lock);

  if (ui_current_screen() != SCREEN_WIFI_EVIL_TWIN || s_state != ET_LOADING_TEMPLATES ||
      gen != current_gen) {
    evil_twin_catalog_free(&loaded);
    return;
  }

  evil_twin_catalog_free(&s_catalog);
  s_catalog = loaded;
  s_template_list_err = err;
  s_index_page = 0;
  s_state = ET_PICK_INDEX;
  build_screen();
}

static void template_scan_task(void *arg) {
  uint32_t my_gen = (uint32_t)(uintptr_t)arg;
  evil_twin_template_catalog_t local = {0};
  evil_twin_template_catalog_t discarded = {0};
  evil_twin_catalog_options_t options = {
      .dir_path = NULL,
      .capacity = EVIL_TWIN_CATALOG_MAX,
      .is_cancelled = template_scan_cancelled,
      .cancel_context = (void *)(uintptr_t)my_gen,
  };

  esp_err_t err = evil_twin_catalog_load_with_options(&options, &local);

  portENTER_CRITICAL(&s_lock);
  bool still_valid = (my_gen == s_tmpl_scan_gen);
  if (still_valid) {
    discarded = s_pending_catalog;
    s_pending_catalog = local;
    memset(&local, 0, sizeof(local));
    s_pending_err = err;
    s_pending_gen = my_gen;
  }
  s_is_tmpl_scanning = false;
  portEXIT_CRITICAL(&s_lock);

  evil_twin_catalog_free(&discarded);
  evil_twin_catalog_free(&local);

  if (still_valid)
    ui_async_call(templates_loaded_cb, NULL);

  vTaskDelete(NULL);
}

static void cancel_template_scan(void) {
  evil_twin_template_catalog_t discarded = {0};
  portENTER_CRITICAL(&s_lock);
  s_tmpl_scan_gen++;
  discarded = s_pending_catalog;
  memset(&s_pending_catalog, 0, sizeof(s_pending_catalog));
  portEXIT_CRITICAL(&s_lock);
  evil_twin_catalog_free(&discarded);
}

static void open_custom_templates(void) {
  evil_twin_catalog_free(&s_catalog);
  s_index_page = 0;

  portENTER_CRITICAL(&s_lock);
  bool busy = s_is_tmpl_scanning;
  uint32_t gen = 0;
  if (!busy) {
    s_is_tmpl_scanning = true;
    gen = ++s_tmpl_scan_gen;
  }
  portEXIT_CRITICAL(&s_lock);

  if (busy) {
    s_template_list_err = ESP_ERR_INVALID_STATE;
    s_state = ET_PICK_INDEX;
    build_screen();
    return;
  }

  s_template_list_err = ESP_OK;
  s_state = ET_LOADING_TEMPLATES;
  build_screen();

  if (xTaskCreatePinnedToCore(template_scan_task,
                              "et_tmpl_scan",
                              TASK_STACK_SIZE,
                              (void *)(uintptr_t)gen,
                              TASK_PRIORITY,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    portENTER_CRITICAL(&s_lock);
    s_is_tmpl_scanning = false;
    portEXIT_CRITICAL(&s_lock);
    ESP_LOGE(TAG, "Failed to create template scan task");
    led_signal_error();
    s_template_list_err = ESP_ERR_NO_MEM;
    s_state = ET_PICK_INDEX;
    build_screen();
  }
}

static void attack_status_cb(void *unused) {
  (void)unused;
  if (ui_current_screen() != SCREEN_WIFI_EVIL_TWIN || s_state != ET_ATTACK)
    return;
  refresh_attack_labels();
}

static void password_ready_cb(void *unused) {
  (void)unused;
  if (ui_current_screen() != SCREEN_WIFI_EVIL_TWIN || s_state != ET_ATTACK)
    return;
  refresh_attack_labels();
  ui_feedback(UI_FB_READ);
}

static void set_attack_state(const char *status, const char *result, bool is_error) {
  strncpy(s_status_text, status, sizeof(s_status_text) - 1);
  s_status_text[sizeof(s_status_text) - 1] = '\0';
  strncpy(s_result_text, result, sizeof(s_result_text) - 1);
  s_result_text[sizeof(s_result_text) - 1] = '\0';
  s_is_error = is_error;
}

static void attack_task(void *arg) {
  (void)arg;
  const uint32_t gen = s_attack_gen;

  (void)evil_twin_clear_templates(SPI_WIFI_EVIL_TWIN_TMPL_ALL);

  if (s_use_custom) {
    char index_path[ET_PATH_MAX];
    if (tos_path_join(
            TOS_PATH_CAPTIVE_TMPL, s_selected_index_name, index_path, sizeof(index_path)) !=
            ESP_OK ||
        !evil_twin_upload_template_slot(index_path, SPI_WIFI_EVIL_TWIN_TMPL_INDEX)) {
      ESP_LOGE(TAG, "Failed to upload login template: %s", s_selected_index_name);
      led_signal_error();
      set_attack_state("Upload failed", "Could not load login HTML. BACK to retry.", true);
      ui_async_call(attack_status_cb, NULL);
      s_is_attacking = false;
      vTaskDelete(NULL);
      return;
    }

    if (s_has_custom_thanks) {
      char thanks_path[ET_PATH_MAX];
      if (tos_path_join(
              TOS_PATH_CAPTIVE_TMPL, s_selected_thanks_name, thanks_path, sizeof(thanks_path)) !=
              ESP_OK ||
          !evil_twin_upload_template_slot(thanks_path, SPI_WIFI_EVIL_TWIN_TMPL_THANKS)) {
        ESP_LOGE(TAG, "Failed to upload thank-you template: %s", s_selected_thanks_name);
        (void)evil_twin_clear_templates(SPI_WIFI_EVIL_TWIN_TMPL_ALL);
        led_signal_error();
        set_attack_state("Upload failed", "Could not load thanks HTML. BACK to retry.", true);
        ui_async_call(attack_status_cb, NULL);
        s_is_attacking = false;
        vTaskDelete(NULL);
        return;
      }
    }
  }

  if (s_is_stop_requested || s_attack_gen != gen) {
    (void)evil_twin_clear_templates(SPI_WIFI_EVIL_TWIN_TMPL_ALL);
    s_is_attacking = false;
    vTaskDelete(NULL);
    return;
  }

  evil_twin_reset_capture();
  evil_twin_start_attack(s_target_ssid);

  set_attack_state("Broadcasting...",
                   s_use_custom ? "Custom HTML active. Waiting..." : "Waiting for password...",
                   false);
  ui_async_call(attack_status_cb, NULL);

  bool captured = false;
  while (!s_is_stop_requested && s_attack_gen == gen) {
    if (!captured && evil_twin_has_password()) {
      evil_twin_get_last_password(s_password, sizeof(s_password));
      if (s_password[0] != '\0') {
        s_is_saved = (evil_twin_save_password(s_password) == ESP_OK);
        s_is_captured = true;
        captured = true;
        snprintf(s_result_text,
                 sizeof(s_result_text),
                 "Password: %s\n%s",
                 s_password,
                 s_is_saved ? "Saved to SD" : "SD save failed");
        strncpy(s_status_text, "Captured!", sizeof(s_status_text) - 1);
        s_status_text[sizeof(s_status_text) - 1] = '\0';
        s_is_error = !s_is_saved;
        ui_async_call(password_ready_cb, NULL);
      }
    }
    vTaskDelay(pdMS_TO_TICKS(ET_POLL_MS));
  }

  evil_twin_stop_attack();
  s_is_attacking = false;
  vTaskDelete(NULL);
}

static void start_attack(void) {
  s_is_captured = false;
  s_is_error = false;
  s_is_saved = false;
  s_password[0] = '\0';
  s_state = ET_ATTACK;

  if (s_is_attacking) {
    s_is_stop_requested = true;
    s_attack_gen++;
    set_attack_state("Busy", "Stopping previous session. Retry.", true);
    build_screen();
    return;
  }

  s_is_stop_requested = false;
  s_attack_gen++;
  if (s_use_custom) {
    set_attack_state("Uploading HTML...", s_selected_index_name, false);
  } else {
    set_attack_state("Starting...", "Default C5 HTML", false);
  }
  build_screen();

  s_is_attacking = true;
  if (xTaskCreatePinnedToCore(
          attack_task, "evil_twin", TASK_STACK_SIZE, NULL, TASK_PRIORITY, NULL, SYS_CORE_RADIO) !=
      pdPASS) {
    s_is_attacking = false;
    ESP_LOGE(TAG, "Failed to create Evil Twin task");
    led_signal_error();
    set_attack_state("Start failed", "Out of memory. BACK to exit.", true);
    refresh_attack_labels();
    return;
  }
  ui_feedback(UI_FB_SELECT);
}

static void wifi_evil_twin_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  const bool nav = press || (ev->action == INPUT_ACTION_REPEAT);

  switch (ev->button) {
    case INPUT_BTN_DOWN:
      if (nav && s_state != ET_SCANNING && s_state != ET_LOADING_TEMPLATES && s_state != ET_ATTACK)
        menu_component_next(&s_menu);
      break;
    case INPUT_BTN_UP:
      if (nav && s_state != ET_SCANNING && s_state != ET_LOADING_TEMPLATES && s_state != ET_ATTACK)
        menu_component_prev(&s_menu);
      break;
    case INPUT_BTN_BACK:
      if (!press)
        break;
      if (s_state == ET_PICK_THANKS) {
        s_state = ET_PICK_INDEX;
        build_screen();
      } else if (s_state == ET_LOADING_TEMPLATES) {
        cancel_template_scan();
        s_state = ET_PICK_MODE;
        build_screen();
      } else if (s_state == ET_PICK_INDEX) {
        s_state = ET_PICK_MODE;
        build_screen();
      } else if (s_state == ET_PICK_MODE) {
        s_state = ET_PICK;
        build_screen();
      } else {
        ui_wifi_evil_twin_stop();
        ESP_LOGI(TAG, "evil-twin screen closed");
        ui_switch_screen(SCREEN_WIFI_MENU);
      }
      break;
    case INPUT_BTN_LEFT:
    case INPUT_BTN_RIGHT:
      if (!press)
        break;
      if (s_state == ET_PICK &&
          wifi_live_scan_ui_change_page(&s_ap_page, ET_AP_MAX, ev->button == INPUT_BTN_RIGHT)) {
        ap_scan_task(NULL);
      } else if (s_state == ET_PICK_INDEX && s_template_list_err == ESP_OK && s_catalog.count > 0) {
        size_t pages = template_page_count();
        if (pages > 1) {
          if (ev->button == INPUT_BTN_RIGHT)
            s_index_page = (s_index_page + 1U) % pages;
          else
            s_index_page = (s_index_page == 0) ? (pages - 1U) : (s_index_page - 1U);
          build_screen();
        }
      } else if (s_state == ET_PICK_THANKS && s_catalog.count > 0) {
        size_t pages = template_page_count();
        if (pages > 1) {
          if (ev->button == INPUT_BTN_RIGHT)
            s_thanks_page = (s_thanks_page + 1U) % pages;
          else
            s_thanks_page = (s_thanks_page == 0) ? (pages - 1U) : (s_thanks_page - 1U);
          s_thanks_initial_sel = ET_THANKS_DEFAULT;
          build_screen();
        }
      }
      break;
    case INPUT_BTN_OK:
      if (!press)
        break;
      if (s_state == ET_PICK && s_ap_count > 0) {
        int sel = menu_component_get_selected(&s_menu);
        if (sel >= 0 && sel < s_ap_count) {
          strncpy(s_target_ssid, s_ap_ssids[sel], ET_SSID_LEN - 1);
          s_target_ssid[ET_SSID_LEN - 1] = '\0';
          s_state = ET_PICK_MODE;
          build_screen();
        }
      } else if (s_state == ET_PICK_MODE) {
        int sel = menu_component_get_selected(&s_menu);
        if (sel == ET_MODE_DEFAULT) {
          s_use_custom = false;
          s_has_custom_thanks = false;
          start_attack();
        } else if (sel == ET_MODE_CUSTOM) {
          open_custom_templates();
        }
      } else if (s_state == ET_PICK_INDEX && s_template_list_err == ESP_OK && s_catalog.count > 0) {
        int sel = menu_component_get_selected(&s_menu);
        size_t idx = s_index_page * ET_TMPL_PAGE_SIZE + (size_t)sel;
        if (sel >= 0 && idx < s_catalog.count) {
          strncpy(s_selected_index_name, s_catalog.names[idx], EVIL_TWIN_TMPL_NAME_MAX - 1);
          s_selected_index_name[EVIL_TWIN_TMPL_NAME_MAX - 1] = '\0';
          int paired =
              evil_twin_find_paired_thanks(s_selected_index_name, s_catalog.names, s_catalog.count);
          if (paired >= 0) {
            s_thanks_page = (size_t)paired / ET_TMPL_PAGE_SIZE;
            s_thanks_initial_sel = (int)((size_t)paired % ET_TMPL_PAGE_SIZE) + 1;
          } else {
            s_thanks_page = 0;
            s_thanks_initial_sel = ET_THANKS_DEFAULT;
          }
          s_state = ET_PICK_THANKS;
          build_screen();
        }
      } else if (s_state == ET_PICK_THANKS) {
        int sel = menu_component_get_selected(&s_menu);
        s_use_custom = true;
        if (sel == ET_THANKS_DEFAULT) {
          s_has_custom_thanks = false;
          s_selected_thanks_name[0] = '\0';
        } else if (sel > 0) {
          size_t idx = s_thanks_page * ET_TMPL_PAGE_SIZE + (size_t)(sel - 1);
          if (idx >= s_catalog.count)
            break;
          s_has_custom_thanks = true;
          strncpy(s_selected_thanks_name, s_catalog.names[idx], EVIL_TWIN_TMPL_NAME_MAX - 1);
          s_selected_thanks_name[EVIL_TWIN_TMPL_NAME_MAX - 1] = '\0';
        } else {
          break;
        }
        start_attack();
      }
      break;
    default:
      break;
  }
}

void ui_wifi_evil_twin_stop(void) {
  if (s_is_scanning) {
    s_is_scanning = false;
    wifi_live_scan_ui_close();
  }
  cancel_template_scan();
  evil_twin_catalog_free(&s_catalog);
  s_attack_gen++;
  if (s_is_attacking) {
    s_is_stop_requested = true;
  }
}

void ui_wifi_evil_twin_open(void) {
  ui_wifi_evil_twin_stop();

  s_state = ET_SCANNING;
  s_ap_count = 0;
  s_ap_page = 0;
  s_is_scan_cued = false;
  s_is_captured = false;
  s_is_error = false;
  s_is_saved = false;
  s_use_custom = false;
  s_has_custom_thanks = false;
  s_selected_index_name[0] = '\0';
  s_selected_thanks_name[0] = '\0';
  s_index_page = 0;
  s_thanks_page = 0;
  s_thanks_initial_sel = ET_THANKS_DEFAULT;
  s_template_list_err = ESP_OK;
  s_status_text[0] = '\0';
  s_result_text[0] = '\0';
  build_screen();

  s_is_scanning = true;
  if (wifi_live_scan_ui_open(SPI_WIFI_BAND_DUAL, ap_scan_task, NULL) != ESP_OK) {
    s_is_scanning = false;
    s_state = ET_PICK;
    s_ap_count = 0;
    s_ap_page = 0;
    build_screen();
  }
}
