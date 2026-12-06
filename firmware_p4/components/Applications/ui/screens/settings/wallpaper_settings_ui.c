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

#include "wallpaper_settings_ui.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "esp_attr.h"
#include "esp_log.h"
#include "led_control.h"
#include "menu_component_ui.h"
#include "notify_ui.h"
#include "tos_config.h"
#include "ui_chrome.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"
#include "wallpaper_view.h"
#define WALLPAPER_DIR   "/sdcard/wallpapers"
#define FILES_MAX       128
#define FILE_NAME_BYTES 224
#define PAGE_ROWS       16
#define PREVIEW_POLL_MS 100
#define STATUS_PAD      12
#define DIM_STEP        10
#define DIM_LIMIT       80
#define ROW_SOURCE      0
#define ROW_PICK        1
#define ROW_FIT         2
#define ROW_DIM         3
#define ROW_MOTION      4
#define ROW_PREVIEW     5
#define ROW_APPLY       6
static const char *TAG = "WALLPAPER_SETTINGS";
static const char *const SOURCES[] = {"Theme", "Octobit", "SD file"};
static lv_obj_t *s_screen, *s_status;
static menu_component_t s_menu;
static wallpaper_view_t *s_preview;
static lv_timer_t *s_poll;
static tos_wallpaper_config_t s_draft;
static bool s_has_draft;
static int s_count, s_page, s_last_row;
EXT_RAM_BSS_ATTR static char s_files[FILES_MAX][FILE_NAME_BYTES];
typedef enum {
  WALLPAPER_CONFIG,
  WALLPAPER_FILES,
  WALLPAPER_PREVIEW,
  WALLPAPER_MODE_COUNT
} wallpaper_mode_t;
static wallpaper_mode_t s_mode, s_preview_return;
static void rebuild(void);
static int compare_files(const void *left, const void *right) {
  return strcasecmp(left, right);
}
static void scan(void) {
  s_count = 0;
  s_page = 0;
  DIR *directory = opendir(WALLPAPER_DIR);
  if (directory == NULL)
    return;
  struct dirent *entry;
  while ((entry = readdir(directory)) != NULL && s_count < FILES_MAX) {
    if (entry->d_name[0] == '.' || strlen(entry->d_name) >= FILE_NAME_BYTES ||
        !wallpaper_view_supports(entry->d_name))
      continue;
    char path[TOS_WALLPAPER_PATH_SIZE];
    snprintf(path, sizeof(path), "%s/%s", WALLPAPER_DIR, entry->d_name);
    struct stat status;
    if (stat(path, &status) != 0 || !S_ISREG(status.st_mode))
      continue;
    strlcpy(s_files[s_count++], entry->d_name, FILE_NAME_BYTES);
  }
  closedir(directory);
  qsort(s_files, s_count, FILE_NAME_BYTES, compare_files);
}
void ui_wallpaper_settings_close(void) {
  if (s_poll != NULL) {
    lv_timer_delete(s_poll);
    s_poll = NULL;
  }
  wallpaper_view_destroy(s_preview);
  s_preview = NULL;
  s_status = NULL;
}
static void deleted(lv_event_t *event) {
  if (lv_event_get_target(event) == s_screen) {
    ui_wallpaper_settings_close();
    s_screen = NULL;
  }
}
static void preview_status(lv_timer_t *timer) {
  (void)timer;
  if (s_status == NULL)
    return;
  const char *text =
      wallpaper_view_ready(s_preview)
          ? ""
          : (wallpaper_view_failed(s_preview) ? "Cannot open this file" : "Loading...");
  lv_label_set_text(s_status, text);
}
static void apply(void) {
  if (s_draft.kind == TOS_WALLPAPER_FILE && !wallpaper_view_ready(s_preview)) {
    s_preview_return = s_mode;
    s_mode = WALLPAPER_PREVIEW;
    rebuild();
    return;
  }
  esp_err_t error = tos_config_set_wallpaper(&s_draft);
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Save failed: %s", esp_err_to_name(error));
    led_signal_warning();
    notify(NOTIFY_WARNING, "Cannot save to microSD");
    return;
  }
  ESP_LOGI(TAG, "Wallpaper saved (kind=%d)", s_draft.kind);
  led_signal_info();
  s_has_draft = false;
  ui_switch_screen(SCREEN_HOME);
  notify(NOTIFY_SAVED, "Wallpaper applied");
}
static void input(const input_event_t *event, void *context) {
  (void)context;
  bool press = event->action == INPUT_ACTION_PRESS;
  bool nav = press || event->action == INPUT_ACTION_REPEAT;
  if (press && event->button == INPUT_BTN_BACK) {
    if (s_mode == WALLPAPER_PREVIEW)
      s_mode = s_preview_return;
    else if (s_mode == WALLPAPER_FILES)
      s_mode = WALLPAPER_CONFIG;
    else {
      s_has_draft = false;
      ui_switch_screen(SCREEN_DISPLAY_SETTINGS);
      return;
    }
    rebuild();
    return;
  }
  if (s_mode == WALLPAPER_PREVIEW) {
    if (press && event->button == INPUT_BTN_OK) {
      if (wallpaper_view_ready(s_preview))
        apply();
      else
        notify(NOTIFY_WARNING,
               wallpaper_view_failed(s_preview) ? "Choose another file" : "Still loading");
    }
    return;
  }
  if (nav && event->button == INPUT_BTN_UP) {
    menu_component_prev(&s_menu);
    return;
  }
  if (nav && event->button == INPUT_BTN_DOWN) {
    menu_component_next(&s_menu);
    return;
  }
  int selected = menu_component_get_selected(&s_menu);
  if (s_mode == WALLPAPER_FILES) {
    if (nav && (event->button == INPUT_BTN_LEFT || event->button == INPUT_BTN_RIGHT)) {
      int pages = (s_count + PAGE_ROWS - 1) / PAGE_ROWS;
      if (pages > 1) {
        s_page = (s_page + pages + (event->button == INPUT_BTN_RIGHT ? 1 : -1)) % pages;
        rebuild();
      }
    } else if (press && event->button == INPUT_BTN_OK && selected >= 0 &&
               selected + s_page * PAGE_ROWS < s_count) {
      snprintf(s_draft.path,
               sizeof(s_draft.path),
               "%s/%s",
               WALLPAPER_DIR,
               s_files[selected + s_page * PAGE_ROWS]);
      s_draft.kind = TOS_WALLPAPER_FILE;
      s_preview_return = WALLPAPER_FILES;
      s_mode = WALLPAPER_PREVIEW;
      rebuild();
    }
    return;
  }
  s_last_row = selected;
  int direction = event->button == INPUT_BTN_LEFT ? -1 : 1;
  bool change = nav && (event->button == INPUT_BTN_LEFT || event->button == INPUT_BTN_RIGHT);
  if ((change || (press && event->button == INPUT_BTN_OK)) && selected == ROW_SOURCE) {
    s_draft.kind = (s_draft.kind + 3 + direction) % 3;
    rebuild();
  } else if ((change || (press && event->button == INPUT_BTN_OK)) && selected == ROW_FIT) {
    s_draft.fit = !s_draft.fit;
    rebuild();
  } else if (change && selected == ROW_DIM) {
    s_draft.dim += direction * DIM_STEP;
    if (s_draft.dim < 0)
      s_draft.dim = 0;
    if (s_draft.dim > DIM_LIMIT)
      s_draft.dim = DIM_LIMIT;
    rebuild();
  } else if (press && event->button == INPUT_BTN_OK) {
    if (selected == ROW_MOTION) {
      s_draft.motion = !s_draft.motion;
      rebuild();
    } else if (selected == ROW_PICK) {
      scan();
      s_mode = WALLPAPER_FILES;
      rebuild();
    } else if (selected == ROW_PREVIEW) {
      s_preview_return = WALLPAPER_CONFIG;
      s_mode = WALLPAPER_PREVIEW;
      rebuild();
    } else if (selected == ROW_APPLY)
      apply();
  }
}
static void rebuild(void) {
  ui_wallpaper_settings_close();
  if (s_screen != NULL) {
    lv_obj_delete(s_screen);
    s_screen = NULL;
  }
  s_screen = lv_obj_create(NULL);
  if (s_screen == NULL)
    return;
  lv_obj_add_event_cb(s_screen, deleted, LV_EVENT_DELETE, NULL);
  lv_obj_remove_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_pad_all(s_screen, 0, 0);
  lv_obj_set_style_bg_color(s_screen, current_theme.screen_base, 0);
  lv_obj_set_style_bg_opa(s_screen, LV_OPA_COVER, 0);
  if (s_mode == WALLPAPER_PREVIEW) {
    s_preview = wallpaper_view_create(s_screen, &s_draft);
    ui_chrome_set_breadcrumb_root("");
    lv_obj_t *header = ui_chrome_header(s_screen, "PREVIEW", NULL);
    lv_obj_set_style_bg_color(header, current_theme.screen_base, 0);
    lv_obj_set_style_bg_opa(header, LV_OPA_COVER, 0);
    ui_chrome_footer(s_screen, "OK Apply   BACK Cancel");
    s_status = lv_label_create(s_screen);
    lv_obj_set_width(s_status, ui_screen_w() - 2 * STATUS_PAD);
    lv_obj_set_style_text_font(s_status, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(s_status, current_theme.text_main, 0);
    lv_obj_set_style_text_align(s_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_status, LV_ALIGN_BOTTOM_MID, 0, -UI_CHROME_FOOTER_H - STATUS_PAD);
    s_poll = lv_timer_create(preview_status, PREVIEW_POLL_MS, NULL);
    preview_status(NULL);
  } else if (s_mode == WALLPAPER_FILES) {
    char title[32];
    snprintf(title,
             sizeof(title),
             "WALLPAPERS %d/%d",
             s_page + 1,
             s_count ? (s_count + PAGE_ROWS - 1) / PAGE_ROWS : 1);
    s_menu = menu_component_create(s_screen, title, "/assets/icons/folder.bin");
    for (int i = s_page * PAGE_ROWS; i < s_count && i < (s_page + 1) * PAGE_ROWS; ++i)
      menu_component_add_file(&s_menu, FILE_ICON_IMAGE, s_files[i], "Wallpaper");
    if (s_count == 0) {
      lv_obj_t *empty = lv_label_create(s_screen);
      lv_label_set_text(empty, "Copy PNG, JPG, GIF or HWP\nto /wallpapers on microSD");
      lv_obj_set_style_text_font(empty, &lv_font_montserrat_12, 0);
      lv_obj_set_style_text_color(empty, current_theme.text_main, 0);
      lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_center(empty);
    }
    menu_component_set_hint(&s_menu, "LEFT/RIGHT Page   OK Preview   BACK Return");
  } else {
    s_menu = menu_component_create(s_screen, "WALLPAPER", "/assets/icons/display_settings.bin");
    menu_component_add_selector(&s_menu, NULL, "Background", SOURCES[s_draft.kind]);
    const char *filename = strrchr(s_draft.path, '/');
    menu_component_add_selector(&s_menu,
                                "/assets/icons/folder.bin",
                                "File",
                                filename != NULL ? filename + 1 : "Choose from microSD");
    menu_component_add_selector(&s_menu, NULL, "Fit", s_draft.fit ? "Fit inside" : "Fill screen");
    char dim[8];
    snprintf(dim, sizeof(dim), "%d%%", s_draft.dim);
    menu_component_add_selector(&s_menu, NULL, "Darken", dim);
    menu_component_add_toggle(&s_menu, NULL, "Animation", s_draft.motion);
    menu_component_add_item(&s_menu, NULL, "Preview");
    menu_component_add_item(&s_menu, NULL, "Apply to Home");
    menu_component_select(&s_menu, s_last_row);
    menu_component_set_hint(&s_menu, "LEFT/RIGHT Change   OK Open   BACK Cancel");
  }
  ui_input_set_screen_handler(input, NULL);
  ui_screen_load_owned(&s_screen, s_screen);
}
void ui_wallpaper_settings_open(void) {
  if (!s_has_draft) {
    s_draft = g_config_screen.wallpaper;
    s_mode = WALLPAPER_CONFIG;
    s_last_row = 0;
    s_has_draft = true;
  }
  rebuild();
}
