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

#include "scripts_ui.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "lvgl.h"

#include "menu_component_ui.h"
#include "notify_ui.h"
#include "msgbox_ui.h"
#include "tos_api.h"
#include "tos_app_ctx.h"
#include "script_runner.h"
#include "ui_manager.h"
#include "ui_chrome.h"
#include "ui_list.h"
#include "ui_scroll.h"
#include "ui_theme.h"

#define SCRIPT_LIST_MAX     16
#define SCRIPT_REFRESH_MS   100
#define SCRIPT_STATUS_LINES 2
#define SCRIPT_ICON         "/assets/icons/developer_board.bin"
#define SCRIPT_PATH_MAX     (sizeof(SCRIPT_RUNNER_DIRECTORY) + SCRIPT_RUNNER_NAME_MAX)

_Static_assert(SCRIPT_LIST_MAX <= MENU_COMP_MAX_ITEMS, "Script list exceeds menu capacity");

static const char *TAG = "SCRIPTS_UI";

static lv_obj_t *s_screen;
static lv_obj_t *s_output;
static lv_obj_t *s_status;
static lv_obj_t *s_output_panel;
static lv_timer_t *s_timer;
EXT_RAM_BSS_ATTR static menu_component_t s_menu;
static char s_files[SCRIPT_LIST_MAX][SCRIPT_RUNNER_NAME_MAX];
static size_t s_count;
static bool s_is_output_view;
static uint32_t s_consent_generation;
EXT_RAM_BSS_ATTR static script_runner_snapshot_t s_snapshot;

static int compare_names(const void *left, const void *right) {
  return strcmp(left, right);
}

static void build_list(void) {
  s_is_output_view = false;
  s_output = NULL;
  s_status = NULL;
  s_output_panel = NULL;
  lv_obj_clean(s_screen);
  s_menu = menu_component_create(s_screen, "SCRIPTS / JS + LUA", SCRIPT_ICON);
  s_count = 0;
  DIR *directory = opendir(SCRIPT_RUNNER_DIRECTORY);
  if (directory != NULL) {
    struct dirent *entry;
    while ((entry = readdir(directory)) != NULL && s_count < SCRIPT_LIST_MAX) {
      if (!script_runner_name_is_valid(entry->d_name))
        continue;
      char path[SCRIPT_PATH_MAX];
      snprintf(path, sizeof(path), "%s/%s", SCRIPT_RUNNER_DIRECTORY, entry->d_name);
      struct stat info;
      if (stat(path, &info) != 0 || !S_ISREG(info.st_mode))
        continue;
      snprintf(s_files[s_count], sizeof(s_files[s_count]), "%s", entry->d_name);
      s_count++;
    }
    closedir(directory);
  }
  qsort(s_files, s_count, sizeof(s_files[0]), compare_names);
  for (size_t i = 0; i < s_count; ++i)
    menu_component_add_file(&s_menu, FILE_ICON_SCRIPT, s_files[i], "JS / Lua");
  if (s_count == 0)
    menu_component_add_item(&s_menu, SCRIPT_ICON, "No .js / .lua in /sdcard/scripts");
  menu_component_set_hint(&s_menu, "OK run/refresh   BACK developer");
}

static void consent_result(bool is_allowed) {
  script_runner_authorize(s_consent_generation, is_allowed);
  s_consent_generation = 0;
}

static void refresh_output(lv_timer_t *timer) {
  (void)timer;
  if (!s_is_output_view || s_output == NULL)
    return;
  script_runner_snapshot(&s_snapshot);
  lv_label_set_text(s_output, s_snapshot.output);
  if (s_snapshot.is_waiting_consent && !msgbox_is_open()) {
    char message[SCRIPT_ENGINE_ERROR_MAX];
    uint32_t caps = s_snapshot.requested_caps;
    snprintf(message,
             sizeof(message),
             "Allow %s for this run?\n%s%s%s%s%s",
             s_snapshot.name,
             caps & TOS_CAP_FS_READ ? "Read SD files\n" : "",
             caps & TOS_CAP_RADIO_RX ? "Receive / scan radios\n" : "",
             caps & TOS_CAP_RADIO_TX ? "Transmit / control radios\n" : "",
             caps & TOS_CAP_HID ? "Send HID keys\n" : "",
             caps & TOS_CAP_UI ? "Control screen / LED\n" : "");
    s_consent_generation = s_snapshot.generation;
    msgbox_open_ex(SCRIPT_ICON, message, "Allow", "Deny", consent_result, false);
  }
  if (s_snapshot.is_waiting_consent)
    lv_label_set_text(s_status, "Awaiting permission  |  BACK cancel");
  else if (s_snapshot.is_running)
    lv_label_set_text(s_status, "Running  |  OK stop  BACK list");
  else if (s_snapshot.result == SCRIPT_ENGINE_OK)
    lv_label_set_text(s_status, "Finished  |  OK/BACK list");
  else if (s_snapshot.result == SCRIPT_ENGINE_STOPPED)
    lv_label_set_text(s_status, "Stopped / time limit  |  OK/BACK list");
  else
    lv_label_set_text_fmt(s_status,
                          "Failed: %s",
                          s_snapshot.error[0] == '\0' ? "execution or memory error"
                                                      : s_snapshot.error);
}

static bool show_output(void) {
  s_is_output_view = false;
  s_output = s_status = s_output_panel = NULL;
  lv_obj_clean(s_screen);
  s_menu = (menu_component_t){0};
  if (ui_chrome_header(s_screen, "SCRIPT OUTPUT", SCRIPT_ICON) == NULL ||
      ui_chrome_footer(s_screen, "UP/DOWN scroll  OK stop  BACK list") == NULL)
    goto cleanup;
  lv_obj_t *body = ui_list_create(s_screen);
  if (body == NULL)
    goto cleanup;
  lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE);
  s_status = lv_label_create(body);
  if (s_status == NULL)
    goto cleanup;
  lv_obj_set_size(
      s_status, LV_PCT(100), SCRIPT_STATUS_LINES * lv_font_get_line_height(&lv_font_montserrat_12));
  lv_label_set_long_mode(s_status, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_font(s_status, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(s_status, current_theme.text_secondary, 0);
  lv_label_set_text(s_status, "Starting...");
  s_output_panel = lv_obj_create(body);
  if (s_output_panel == NULL)
    goto cleanup;
  ui_list_style(s_output_panel);
  lv_obj_set_width(s_output_panel, LV_PCT(100));
  lv_obj_set_height(s_output_panel, 0);
  lv_obj_set_flex_grow(s_output_panel, 1);
  s_output = lv_label_create(s_output_panel);
  if (s_output == NULL)
    goto cleanup;
  lv_obj_set_width(s_output, LV_PCT(100));
  lv_obj_set_height(s_output, LV_SIZE_CONTENT);
  lv_label_set_long_mode(s_output, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_font(s_output, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(s_output, current_theme.text_main, 0);
  lv_label_set_text(s_output, "");
  s_is_output_view = true;
  return true;

cleanup:
  ESP_LOGE(TAG, "Cannot allocate script output view");
  lv_obj_clean(s_screen);
  s_output = s_status = s_output_panel = NULL;
  notify(NOTIFY_WARNING, "Script output unavailable");
  return false;
}

static void scripts_input(const input_event_t *event, void *ctx) {
  (void)ctx;
  bool is_press = event->action == INPUT_ACTION_PRESS;
  bool is_navigation = is_press || event->action == INPUT_ACTION_REPEAT;
  if (s_is_output_view) {
    if (is_navigation && (event->button == INPUT_BTN_UP || event->button == INPUT_BTN_DOWN)) {
      ui_scroll_move(s_output_panel,
                     event->button == INPUT_BTN_UP ? -UI_SCROLL_STEP : UI_SCROLL_STEP);
    } else if (is_press && event->button == INPUT_BTN_BACK) {
      script_runner_stop();
      build_list();
    } else if (is_press && event->button == INPUT_BTN_OK) {
      script_runner_snapshot(&s_snapshot);
      if (s_snapshot.is_running)
        script_runner_stop();
      else
        build_list();
    }
    return;
  }
  if (is_navigation && event->button == INPUT_BTN_DOWN)
    menu_component_next(&s_menu);
  else if (is_navigation && event->button == INPUT_BTN_UP)
    menu_component_prev(&s_menu);
  else if (is_press && event->button == INPUT_BTN_BACK)
    ui_switch_screen(SCREEN_DEV_MENU);
  else if (is_press && event->button == INPUT_BTN_OK) {
    int selected = menu_component_get_selected(&s_menu);
    if (s_count == 0) {
      build_list();
      return;
    }
    if (selected < 0 || (size_t)selected >= s_count)
      return;
    if (!show_output()) {
      build_list();
      return;
    }
    esp_err_t error = script_runner_start(s_files[selected]);
    if (error != ESP_OK) {
      ESP_LOGW(TAG, "Script start failed: %s", esp_err_to_name(error));
      notify(NOTIFY_WARNING, "Script busy or unable to start");
      build_list();
      return;
    }
    refresh_output(NULL);
  }
}

static void screen_deleted(lv_event_t *event) {
  if (lv_event_get_target(event) != s_screen)
    return;
  if (ui_current_screen() != SCREEN_APP_RUNNING || !script_runner_has_display())
    ui_scripts_stop();
  if (s_timer != NULL) {
    lv_timer_del(s_timer);
    s_timer = NULL;
  }
  s_output = NULL;
  s_status = NULL;
  s_output_panel = NULL;
  s_screen = NULL;
}

void ui_scripts_open(void) {
  if (s_screen != NULL)
    lv_obj_del(s_screen);
  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL)
    goto cleanup;
  lv_obj_add_event_cb(s_screen, screen_deleted, LV_EVENT_DELETE, NULL);
  build_list();
  s_timer = lv_timer_create(refresh_output, SCRIPT_REFRESH_MS, NULL);
  if (s_timer == NULL)
    goto cleanup;
  ui_input_set_screen_handler(scripts_input, NULL);
  ui_screen_load_owned(&s_screen, s_screen);
  return;

cleanup:
  ESP_LOGE(TAG, "Cannot allocate scripts screen");
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  notify(NOTIFY_WARNING, "Scripts unavailable");
  ui_switch_screen(SCREEN_DEV_MENU);
}

void ui_scripts_stop(void) {
  if (s_timer != NULL) {
    lv_timer_delete(s_timer);
    s_timer = NULL;
  }
  if (s_consent_generation != 0 && msgbox_is_open()) {
    msgbox_close();
    s_consent_generation = 0;
  }
  if (!script_runner_has_display() || tos_app_ctx_current() == NULL)
    script_runner_stop();
}
