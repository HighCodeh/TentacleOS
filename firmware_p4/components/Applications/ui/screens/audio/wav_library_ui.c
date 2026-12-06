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

#include "wav_library_ui.h"

#include "esp_attr.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "st7789.h"

#include "ui_chrome.h"
#include "ui_list.h"
#include "ui_feedback.h"
#include "mp3_player_ui.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"
#include "ui_scroll.h"
#include "wav_player_ui.h"

#define SDCARD_ROOT "/sdcard"
#define ASSETS_ROOT "/assets"
#define MAX_TRACKS  64
#define PATH_LEN    192
#define NAME_LEN    56
#define MAX_DEPTH   3
#define HDR_ICON    "/assets/icons/graphic_eq.bin"

#define EMPTY_MSG "No music on SD card"
#define EMPTY_SUB "Add tracks and reopen"

#define NAME_DISP 48
#define EXT_BUF   8

#define DUR_BASE_S 120
#define DUR_STEP_S 17
#define DUR_BUF    8

#define HINT_TEXT "OK play    BACK exit"

static lv_obj_t *s_screen = NULL;
static lv_obj_t *s_list = NULL;
static lv_obj_t *s_rows[MAX_TRACKS];

EXT_RAM_BSS_ATTR static char s_paths[MAX_TRACKS][PATH_LEN];
EXT_RAM_BSS_ATTR static char s_names[MAX_TRACKS][NAME_LEN];
static int s_count = 0;
static int s_sel = 0;
static bool s_resume = false;
static bool s_empty = false;

static bool is_playable(const char *name) {
  const char *dot = strrchr(name, '.');
  return dot != NULL && (strcasecmp(dot, ".wav") == 0 || strcasecmp(dot, ".mp3") == 0);
}

static bool name_is_mp3(const char *name) {
  const char *dot = strrchr(name, '.');
  return dot != NULL && strcasecmp(dot, ".mp3") == 0;
}

static void scan_dir(const char *dir, int depth) {
  if (depth > MAX_DEPTH || s_count >= MAX_TRACKS)
    return;
  DIR *d = opendir(dir);
  if (d == NULL)
    return;
  struct dirent *ent;
  while ((ent = readdir(d)) != NULL && s_count < MAX_TRACKS) {
    const char *dn = ent->d_name;
    if (dn[0] == '.')
      continue;
    if (strlen(dir) + 1 + strlen(dn) >= PATH_LEN)
      continue;
    char full[PATH_LEN];
    strlcpy(full, dir, sizeof(full));
    strlcat(full, "/", sizeof(full));
    strlcat(full, dn, sizeof(full));
    if (ent->d_type == DT_DIR) {
      scan_dir(full, depth + 1);
    } else if (is_playable(dn)) {
      strncpy(s_paths[s_count], full, PATH_LEN - 1);
      s_paths[s_count][PATH_LEN - 1] = '\0';
      strncpy(s_names[s_count], dn, NAME_LEN - 1);
      s_names[s_count][NAME_LEN - 1] = '\0';
      s_count++;
    }
  }
  closedir(d);
}

static void scan_wavs(void) {
  s_count = 0;
  scan_dir(SDCARD_ROOT, 0);
  scan_dir(ASSETS_ROOT, 0);
}

int ui_wav_library_count(void) {
  return s_count;
}

const char *ui_wav_library_path(int i) {
  if (i < 0 || i >= s_count)
    return NULL;
  return s_paths[i];
}

const char *ui_wav_library_name(int i) {
  if (i < 0 || i >= s_count)
    return NULL;
  return s_names[i];
}

void ui_wav_library_set_selected(int i) {
  if (i >= 0 && i < s_count)
    s_sel = i;
}

bool ui_wav_library_is_mp3(int i) {
  if (i < 0 || i >= s_count)
    return false;
  return name_is_mp3(s_paths[i]);
}

void ui_player_play_index(int i, int return_screen) {
  if (s_count <= 0)
    return;
  i = ((i % s_count) + s_count) % s_count;
  s_sel = i;
  s_resume = true;
  if (name_is_mp3(s_paths[i])) {
    ui_mp3_player_set_path(s_paths[i]);
    ui_mp3_player_set_index(i);
    ui_mp3_player_set_return(return_screen);
    ui_switch_screen(SCREEN_MP3_PLAYER);
  } else {
    ui_wav_player_set_path(s_paths[i]);
    ui_wav_player_set_index(i);
    ui_wav_player_set_return(return_screen);
    ui_switch_screen(SCREEN_WAV_PLAYER);
  }
}

static void split_name(const char *full, char *base, size_t bn, char *ext, size_t en) {
  const char *dot = strrchr(full, '.');
  if (dot != NULL && dot != full) {
    size_t blen = (size_t)(dot - full);
    if (blen >= bn)
      blen = bn - 1;
    memcpy(base, full, blen);
    base[blen] = '\0';
    size_t j = 0;
    for (const char *p = dot + 1; *p != '\0' && j + 1 < en; p++) {
      char c = *p;
      if (c >= 'a' && c <= 'z')
        c = (char)(c - 32);
      ext[j++] = c;
    }
    ext[j] = '\0';
  } else {
    snprintf(base, bn, "%s", full);
    ext[0] = '\0';
  }
}

static void style_row(int i, bool is_selected) {
  ui_list_row_focus(s_rows[i], is_selected);
}

static void update_selection(void) {
  for (int i = 0; i < s_count; i++)
    style_row(i, i == s_sel);
  if (s_list != NULL && s_sel >= 0 && s_sel < s_count && s_rows[s_sel] != NULL) {
    lv_obj_update_layout(s_list);
    ui_scroll_reveal(s_rows[s_sel]);
  }
}

static void build_list(void) {
  s_list = ui_list_create(s_screen);
  for (int i = 0; i < s_count; ++i) {
    char name[NAME_DISP];
    char extension[EXT_BUF];
    split_name(s_names[i], name, sizeof(name), extension, sizeof(extension));
    ui_list_entry_t entry = {.title = name, .detail = extension, .icon = FILE_ICON_AUDIO};
    ui_list_row_t row = ui_list_row_create(s_list, &entry);
    s_rows[i] = row.root;
  }
  update_selection();
}

static void play_selected(void) {
  if (s_count <= 0 || s_sel < 0 || s_sel >= s_count)
    return;
  ui_feedback(UI_FB_SELECT);
  ui_player_play_index(s_sel, SCREEN_PLAYER);
}

static void wav_library_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  const bool nav = press || (ev->action == INPUT_ACTION_REPEAT);

  switch (ev->button) {
    case INPUT_BTN_BACK:
      if (press)
        ui_switch_screen(SCREEN_MENU);
      break;
    case INPUT_BTN_DOWN:
      if (nav && !s_empty && s_sel < s_count - 1) {
        s_sel++;
        update_selection();
        ui_feedback(UI_FB_NAV);
      }
      break;
    case INPUT_BTN_UP:
      if (nav && !s_empty && s_sel > 0) {
        s_sel--;
        update_selection();
        ui_feedback(UI_FB_NAV);
      }
      break;
    case INPUT_BTN_OK:
      if (press && !s_empty)
        play_selected();
      break;
    default:
      break;
  }
}

void ui_wav_library_open(void) {
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }
  s_list = NULL;

  if (!s_resume) {
    scan_wavs();
    s_sel = 0;
  }
  s_resume = false;

  s_screen = ui_chrome_screen_create();

  if (s_count <= 0) {
    s_empty = true;
    ui_chrome_header(s_screen, "PLAYER", HDR_ICON);
    ui_list_empty_create(s_screen, EMPTY_MSG, EMPTY_SUB, FILE_ICON_AUDIO);
    ui_chrome_footer(s_screen, "BACK exit");
  } else {
    s_empty = false;
    if (s_sel < 0)
      s_sel = 0;
    if (s_sel >= s_count)
      s_sel = s_count - 1;

    // Track count folded into the title: the header's right edge now belongs to
    // the shared status cluster, so a separate right-aligned label would collide.
    char title[24];
    snprintf(title, sizeof(title), "PLAYER (%d)", s_count);
    ui_chrome_header(s_screen, title, HDR_ICON);

    build_list();
    ui_chrome_footer(s_screen, HINT_TEXT);
  }

  ui_input_set_screen_handler(wav_library_input, NULL);

  ui_screen_load_owned(&s_screen, s_screen);
}
