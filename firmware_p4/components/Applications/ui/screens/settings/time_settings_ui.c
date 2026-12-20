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

#include "time_settings_ui.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "lvgl.h"

#include "control_skin_ui.h"
#include "led_control.h"
#include "menu_component_ui.h"
#include "notify_ui.h"
#include "sys_time.h"
#include "time_sync.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"

#define TIME_ICON         "/assets/icons/timer.bin"
#define YEAR_MIN          2025
#define YEAR_MAX          2099
#define FIELD_YEAR        0
#define FIELD_MONTH       1
#define FIELD_DAY         2
#define FIELD_HOUR        3
#define FIELD_MIN         4
#define FIELD_COUNT       5
#define CARD_MARGIN       12
#define CARD_PADDING      10
#define CARD_ROW_GAP      6
#define REFRESH_MS        250U
#define CLOCK_TEXT_LENGTH 19U
#define DATE_TEXT_LENGTH  10U
#define TIME_TEXT_OFFSET  11U
#define ACTION_AUTO       0
#define ACTION_REGION     1
#define ACTION_ZONE       2
#define ACTION_SYNC       3
#define ACTION_MANUAL     4
#define ACTION_RELOAD     5
#define MAIN_ACTION_COUNT 6

typedef enum { PAGE_MAIN, PAGE_REGION, PAGE_ZONE, PAGE_MANUAL, PAGE_COUNT } time_ui_page_t;

static const char *TAG = "TIME_SETTINGS_UI";
static lv_obj_t *s_screen;
static lv_timer_t *s_timer;
static EXT_RAM_BSS_ATTR menu_component_t s_menu;
static lv_obj_t *s_fields[FIELD_COUNT];
static lv_obj_t *s_wkday;
static lv_obj_t *s_minus;
static lv_obj_t *s_plus;
static lv_obj_t *s_save;
static lv_obj_t *s_clock;
static lv_obj_t *s_date;
static lv_obj_t *s_status;
static lv_obj_t *s_action_labels[MAIN_ACTION_COUNT];
static struct tm s_tm;
static int s_focus;
static int s_main_selection;
static time_ui_page_t s_page;
static screen_id_t s_return = SCREEN_SETTINGS;
static screen_id_t s_next_return = SCREEN_SETTINGS;
static uint32_t s_generation;
static uint32_t s_ticket;
static bool s_is_ready;
static time_sync_preferences_t s_preferences;
static uint8_t s_choices[TIME_ZONE_COUNT];

static void build(time_ui_page_t page);
static void input(const input_event_t *event, void *context);
static void clicked(lv_event_t *event);
static void refresh(lv_timer_t *timer);
static void activate(int selection);
static void report(esp_err_t result);
static void manual_save(void);

static void str_upper(char *s) {
  for (; *s != '\0'; s++)
    if (*s >= 'a' && *s <= 'z')
      *s = (char)(*s - 'a' + 'A');
}

static int days_in_month(int year, int mon0) {
  static const int base[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (mon0 == 1) {
    bool leap = (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0));
    return leap ? 29 : 28;
  }
  return base[mon0];
}

static void clamp_day(void) {
  int dim = days_in_month(s_tm.tm_year + 1900, s_tm.tm_mon);
  if (s_tm.tm_mday > dim)
    s_tm.tm_mday = dim;
  if (s_tm.tm_mday < 1)
    s_tm.tm_mday = 1;
}

static void field_adjust(int delta) {
  switch (s_focus) {
    case FIELD_YEAR: {
      int y = s_tm.tm_year + 1900 + delta;
      if (y < YEAR_MIN)
        y = YEAR_MAX;
      if (y > YEAR_MAX)
        y = YEAR_MIN;
      s_tm.tm_year = y - 1900;
      clamp_day();
      break;
    }
    case FIELD_MONTH:
      s_tm.tm_mon += delta;
      if (s_tm.tm_mon < 0)
        s_tm.tm_mon = 11;
      if (s_tm.tm_mon > 11)
        s_tm.tm_mon = 0;
      clamp_day();
      break;
    case FIELD_DAY: {
      int dim = days_in_month(s_tm.tm_year + 1900, s_tm.tm_mon);
      s_tm.tm_mday += delta;
      if (s_tm.tm_mday < 1)
        s_tm.tm_mday = dim;
      if (s_tm.tm_mday > dim)
        s_tm.tm_mday = 1;
      break;
    }
    case FIELD_HOUR:
      s_tm.tm_hour += delta;
      if (s_tm.tm_hour < 0)
        s_tm.tm_hour = 23;
      if (s_tm.tm_hour > 23)
        s_tm.tm_hour = 0;
      break;
    case FIELD_MIN:
      s_tm.tm_min += delta;
      if (s_tm.tm_min < 0)
        s_tm.tm_min = 59;
      if (s_tm.tm_min > 59)
        s_tm.tm_min = 0;
      break;
    default:
      break;
  }
}

static void update_display(void) {
  char buf[16];
  snprintf(buf, sizeof(buf), "%04d", s_tm.tm_year + 1900);
  lv_label_set_text(s_fields[FIELD_YEAR], buf);
  snprintf(buf, sizeof(buf), "%02d", s_tm.tm_mon + 1);
  lv_label_set_text(s_fields[FIELD_MONTH], buf);
  snprintf(buf, sizeof(buf), "%02d", s_tm.tm_mday);
  lv_label_set_text(s_fields[FIELD_DAY], buf);
  snprintf(buf, sizeof(buf), "%02d", s_tm.tm_hour);
  lv_label_set_text(s_fields[FIELD_HOUR], buf);
  snprintf(buf, sizeof(buf), "%02d", s_tm.tm_min);
  lv_label_set_text(s_fields[FIELD_MIN], buf);

  for (int i = 0; i < FIELD_COUNT; i++) {
    bool sel = (i == s_focus);
    lv_obj_set_style_text_color(
        s_fields[i], sel ? current_theme.border_accent : current_theme.text_main, 0);
    lv_obj_set_style_border_width(s_fields[i], sel ? 2 : 0, 0);
  }

  struct tm t = s_tm;
  t.tm_sec = 0;
  t.tm_isdst = 0;
  timegm(&t);
  char wk[16];
  if (strftime(wk, sizeof(wk), "%A", &t) == 0)
    wk[0] = '\0';
  str_upper(wk);
  lv_label_set_text(s_wkday, wk);
}

static lv_obj_t *make_field(lv_obj_t *parent, const lv_font_t *font) {
  lv_obj_t *l = lv_label_create(parent);
  if (l == NULL)
    return NULL;
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, current_theme.text_main, 0);
  lv_obj_set_style_border_color(l, current_theme.border_accent, 0);
  lv_obj_set_style_border_side(l, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_border_width(l, 0, 0);
  lv_obj_set_style_pad_left(l, 3, 0);
  lv_obj_set_style_pad_right(l, 3, 0);
  lv_obj_set_style_pad_bottom(l, 2, 0);
  return l;
}

static bool make_sep(lv_obj_t *parent, const char *txt, const lv_font_t *font) {
  lv_obj_t *l = lv_label_create(parent);
  if (l == NULL)
    return false;
  lv_label_set_text(l, txt);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, current_theme.text_secondary, 0);
  return true;
}

static lv_obj_t *make_row(lv_obj_t *parent) {
  lv_obj_t *row = lv_obj_create(parent);
  if (row == NULL)
    return NULL;
  lv_obj_remove_style_all(row);
  lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(row, 4, 0);
  return row;
}

void ui_time_set_return(screen_id_t screen) {
  if (screen >= 0 && screen < SCREEN_COUNT && screen != SCREEN_TIME)
    s_next_return = screen;
}

void ui_time_open(void) {
  s_return = s_next_return;
  s_next_return = SCREEN_SETTINGS;
  s_main_selection = 0;
  s_ticket = 0;
  (void)time_sync_start();
  build(PAGE_MAIN);
}

void ui_time_close(void) {
  s_is_ready = false;
  ++s_generation;
  if (s_timer != NULL) {
    lv_timer_delete(s_timer);
    s_timer = NULL;
  }
  s_clock = NULL;
  s_date = NULL;
  s_status = NULL;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font) {
  lv_obj_t *object = lv_label_create(parent);
  if (object == NULL)
    return NULL;
  lv_obj_set_width(object, LV_PCT(100));
  lv_label_set_long_mode(object, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_font(object, font, 0);
  lv_obj_set_style_text_color(object, current_theme.text_main, 0);
  lv_label_set_text(object, text);
  return object;
}

static bool add_action(const char *name) {
  lv_obj_t *row = menu_component_add_item(&s_menu, NULL, name);
  if (row == NULL ||
      lv_obj_add_event_cb(row, clicked, LV_EVENT_SHORT_CLICKED, (void *)(uintptr_t)s_generation) ==
          NULL)
    return false;
  if (s_page == PAGE_MAIN) {
    for (uint32_t index = 0; index < lv_obj_get_child_count(row); ++index) {
      lv_obj_t *child = lv_obj_get_child(row, index);
      if (lv_obj_check_type(child, &lv_label_class)) {
        s_action_labels[s_menu.item_count - 1] = child;
        break;
      }
    }
  }
  return true;
}

static bool build_overview(void) {
  lv_obj_t *hero = lv_obj_create(s_menu.items_cont);
  if (hero == NULL)
    return false;
  lv_obj_set_width(hero, LV_PCT(100));
  lv_obj_set_height(hero, LV_SIZE_CONTENT);
  lv_obj_remove_flag(hero, LV_OBJ_FLAG_SCROLLABLE);
  control_skin_surface_init(hero, ui_screen_h());
  lv_obj_set_style_pad_all(hero, CARD_PADDING, 0);
  lv_obj_set_style_pad_row(hero, CARD_ROW_GAP, 0);
  lv_obj_set_flex_flow(hero, LV_FLEX_FLOW_COLUMN);
#if LV_FONT_MONTSERRAT_24
  const lv_font_t *clock_font = &lv_font_montserrat_24;
#else
  const lv_font_t *clock_font = &lv_font_montserrat_16;
#endif
  s_clock = label(hero, "--:--:--", clock_font);
  s_date = label(hero, "Local time", &lv_font_montserrat_14);
  s_status = label(hero, "Reading clock settings...", &lv_font_montserrat_14);
  if (s_clock == NULL || s_date == NULL || s_status == NULL)
    return false;
  lv_obj_set_style_text_color(s_clock, current_theme.border_accent, 0);
  lv_obj_set_style_text_color(s_status, current_theme.text_secondary, 0);
  return add_action("Automatic NTP") && add_action("Region") && add_action("Time zone") &&
         add_action("Synchronize now") && add_action("Set UTC manually") &&
         add_action("Reload settings");
}

static bool build_manual(void) {
  time_t now = sys_time_now();
  gmtime_r(&now, &s_tm);
  s_focus = 0;
  ui_chrome_header(s_screen, "SET UTC", TIME_ICON);
  ui_chrome_footer(s_screen, "OK Save   BACK");
  lv_obj_t *card = lv_obj_create(s_screen);
  if (card == NULL)
    return false;
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(card, ui_screen_w() - 2 * CARD_MARGIN, LV_SIZE_CONTENT);
  lv_obj_align(card, LV_ALIGN_CENTER, 0, (UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H) / 2);
  control_skin_surface_init(card, ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H);
  lv_obj_set_style_pad_all(card, CARD_PADDING, 0);
  lv_obj_set_style_pad_row(card, CARD_ROW_GAP, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_t *row = make_row(card);
  if (row == NULL)
    return false;
  s_fields[FIELD_YEAR] = make_field(row, &lv_font_montserrat_16);
  if (!make_sep(row, "-", &lv_font_montserrat_16))
    return false;
  s_fields[FIELD_MONTH] = make_field(row, &lv_font_montserrat_16);
  if (!make_sep(row, "-", &lv_font_montserrat_16))
    return false;
  s_fields[FIELD_DAY] = make_field(row, &lv_font_montserrat_16);
  s_wkday = lv_label_create(card);
  if (s_wkday == NULL)
    return false;
  lv_obj_set_style_text_font(s_wkday, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(s_wkday, current_theme.text_secondary, 0);
  row = make_row(card);
  if (row == NULL)
    return false;
  s_fields[FIELD_HOUR] = make_field(row, &lv_font_montserrat_16);
  if (!make_sep(row, ":", &lv_font_montserrat_16))
    return false;
  s_fields[FIELD_MIN] = make_field(row, &lv_font_montserrat_16);
  for (size_t index = 0; index < FIELD_COUNT; ++index) {
    if (s_fields[index] == NULL)
      return false;
    lv_obj_add_flag(s_fields[index], LV_OBJ_FLAG_CLICKABLE);
    if (lv_obj_add_event_cb(
            s_fields[index], clicked, LV_EVENT_SHORT_CLICKED, (void *)(uintptr_t)s_generation) ==
        NULL)
      return false;
  }
  row = make_row(card);
  if (row == NULL)
    return false;
  lv_obj_t **buttons[] = {&s_minus, &s_plus, &s_save};
  const char *names[] = {"-", "+", "Save"};
  for (size_t index = 0; index < sizeof(buttons) / sizeof(buttons[0]); ++index) {
    *buttons[index] = lv_button_create(row);
    if (*buttons[index] == NULL)
      return false;
    lv_obj_set_style_bg_color(*buttons[index], current_theme.border_accent, 0);
    lv_obj_t *text = lv_label_create(*buttons[index]);
    if (text == NULL)
      return false;
    lv_label_set_text(text, names[index]);
    lv_obj_set_style_text_color(text, current_theme.screen_base, 0);
    if (lv_obj_add_event_cb(
            *buttons[index], clicked, LV_EVENT_SHORT_CLICKED, (void *)(uintptr_t)s_generation) ==
        NULL)
      return false;
  }
  update_display();
  return true;
}

static void build(time_ui_page_t page) {
  ui_time_close();
  s_page = page;
  ui_input_set_screen_handler(input, NULL);
  lv_obj_t *root = ui_chrome_screen_create();
  if (root == NULL)
    goto failure;
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  s_screen = root;
  if (page == PAGE_MANUAL) {
    if (!build_manual())
      goto failure;
  } else {
    const char *title = page == PAGE_REGION ? "REGION"
                        : page == PAGE_ZONE ? "TIME ZONE"
                                            : "DATE & TIME";
    s_menu = menu_component_create(root, title, TIME_ICON);
    if (s_menu.screen == NULL)
      goto failure;
    if (page == PAGE_MAIN) {
      if (!build_overview())
        goto failure;
    } else {
      size_t count = page == PAGE_REGION ? TIME_REGION_COUNT : TIME_ZONE_COUNT;
      for (size_t index = 0; index < count; ++index) {
        if (page == PAGE_ZONE && TIME_ZONES[index].region != s_preferences.region && index != 0)
          continue;
        int choice = s_menu.item_count;
        s_choices[choice] = (uint8_t)index;
        if (!add_action(page == PAGE_REGION ? TIME_REGIONS[index].name : TIME_ZONES[index].name))
          goto failure;
      }
    }
    menu_component_select(&s_menu, page == PAGE_MAIN ? s_main_selection : 0);
    menu_component_set_hint(&s_menu, "OK Select   BACK");
  }
  s_timer = lv_timer_create(refresh, REFRESH_MS, (void *)(uintptr_t)s_generation);
  if (s_timer == NULL)
    goto failure;
  s_is_ready = true;
  ui_screen_load_owned(&s_screen, root);
  refresh(s_timer);
  return;

failure:
  ESP_LOGE(TAG, "Cannot allocate date and time screen");
  led_signal_error();
  if (root != NULL) {
    lv_obj_clean(root);
    lv_obj_t *error =
        label(root, "Unable to open Date & time.\nBACK to return", &lv_font_montserrat_14);
    if (error != NULL)
      lv_obj_center(error);
    ui_screen_load_owned(&s_screen, root);
  }
}

static void refresh(lv_timer_t *timer) {
  if (!s_is_ready || (uintptr_t)lv_timer_get_user_data(timer) != s_generation ||
      s_screen != lv_screen_active() || ui_current_screen() != SCREEN_TIME)
    return;
  time_sync_snapshot_t state;
  time_sync_snapshot(&state);
  if (s_page != PAGE_MAIN)
    return;
  if (state.is_ready) {
    s_preferences = state.preferences;
    if (strlen(state.local_time) == CLOCK_TEXT_LENGTH) {
      lv_label_set_text(s_clock, state.local_time + TIME_TEXT_OFFSET);
      char date[DATE_TEXT_LENGTH + 1] = {0};
      memcpy(date, state.local_time, DATE_TEXT_LENGTH);
      lv_label_set_text(s_date, date);
    }
  }
  const char *status = state.is_synchronized ? "Clock synchronized" : "Clock needs synchronization";
  if (!state.is_ready)
    status = state.is_busy ? "Loading settings..." : "Settings unavailable. Use Reload.";
  else if (state.is_busy)
    status = "Applying clock request...";
  else if (s_ticket != 0 && state.completed_ticket == s_ticket && state.error != ESP_OK)
    status = "Request failed. Settings retained.";
  else if (state.preferences.is_automatic && !state.is_connected)
    status =
        state.is_synchronized ? "Clock set - waiting for Wi-Fi" : "Connect Wi-Fi to synchronize";
  else if (state.preferences.is_automatic && state.network_error != ESP_OK)
    status = "Waiting for an NTP reply...";
  lv_label_set_text(s_status, status);
  char text[TIME_ZONE_NAME_MAX + 24];
  snprintf(text, sizeof(text), "Automatic NTP: %s", state.preferences.is_automatic ? "On" : "Off");
  if (strcmp(lv_label_get_text(s_action_labels[ACTION_AUTO]), text) != 0)
    lv_label_set_text(s_action_labels[ACTION_AUTO], text);
  snprintf(text, sizeof(text), "Region: %s", TIME_REGIONS[state.preferences.region].name);
  if (strcmp(lv_label_get_text(s_action_labels[ACTION_REGION]), text) != 0)
    lv_label_set_text(s_action_labels[ACTION_REGION], text);
  snprintf(text, sizeof(text), "Time zone: %s", TIME_ZONES[state.preferences.zone].name);
  if (strcmp(lv_label_get_text(s_action_labels[ACTION_ZONE]), text) != 0)
    lv_label_set_text(s_action_labels[ACTION_ZONE], text);
}

static void report(esp_err_t result) {
  if (result != ESP_OK) {
    notify(NOTIFY_WARNING,
           result == ESP_ERR_INVALID_STATE ? "Clock busy or unavailable" : "Clock request failed");
    ESP_LOGW(TAG, "Clock request rejected: %s", esp_err_to_name(result));
    led_signal_warning();
  }
}

static void activate(int selection) {
  time_sync_snapshot_t state;
  time_sync_snapshot(&state);
  if (state.is_busy || (!state.is_ready && !(s_page == PAGE_MAIN && selection == ACTION_RELOAD)))
    return;
  esp_err_t result = ESP_OK;
  if (s_page == PAGE_MAIN) {
    s_main_selection = selection;
    s_preferences = state.preferences;
    switch (selection) {
      case ACTION_AUTO:
        s_preferences.is_automatic = !s_preferences.is_automatic;
        result = time_sync_save(&s_preferences, &s_ticket);
        break;
      case ACTION_REGION:
        build(PAGE_REGION);
        return;
      case ACTION_ZONE:
        build(PAGE_ZONE);
        return;
      case ACTION_SYNC:
        result = time_sync_request(&s_ticket);
        break;
      case ACTION_MANUAL:
        build(PAGE_MANUAL);
        return;
      case ACTION_RELOAD:
        result = time_sync_reload(&s_ticket);
        break;
      default:
        return;
    }
  } else if (selection >= 0 && selection < s_menu.item_count) {
    if (s_page == PAGE_REGION)
      s_preferences.region = s_choices[selection];
    else
      s_preferences.zone = s_choices[selection];
    result = time_sync_save(&s_preferences, &s_ticket);
    if (result == ESP_OK)
      build(PAGE_MAIN);
  }
  report(result);
}

static void manual_save(void) {
  struct tm value = s_tm;
  value.tm_sec = 0;
  value.tm_isdst = 0;
  time_t epoch = timegm(&value);
  esp_err_t result = time_sync_manual(epoch, &s_ticket);
  report(result);
  if (result == ESP_OK)
    build(PAGE_MAIN);
}

static void input(const input_event_t *event, void *context) {
  (void)context;
  if (event == NULL || ui_current_screen() != SCREEN_TIME)
    return;
  bool press = event->action == INPUT_ACTION_PRESS;
  bool navigate = press || event->action == INPUT_ACTION_REPEAT;
  if (press && event->button == INPUT_BTN_BACK) {
    if (s_page != PAGE_MAIN && s_is_ready)
      build(PAGE_MAIN);
    else
      ui_switch_screen(s_return);
    return;
  }
  if (!s_is_ready || s_screen != lv_screen_active() || !navigate)
    return;
  if (s_page == PAGE_MANUAL) {
    if (press && event->button == INPUT_BTN_OK) {
      manual_save();
      return;
    }
    if (event->button == INPUT_BTN_LEFT)
      s_focus = (s_focus + FIELD_COUNT - 1) % FIELD_COUNT;
    else if (event->button == INPUT_BTN_RIGHT)
      s_focus = (s_focus + 1) % FIELD_COUNT;
    else if (event->button == INPUT_BTN_UP)
      field_adjust(1);
    else if (event->button == INPUT_BTN_DOWN)
      field_adjust(-1);
    update_display();
  } else if (press && event->button == INPUT_BTN_OK) {
    activate(menu_component_get_selected(&s_menu));
  } else if (event->button == INPUT_BTN_UP) {
    menu_component_prev(&s_menu);
  } else if (event->button == INPUT_BTN_DOWN) {
    menu_component_next(&s_menu);
  }
}

static void clicked(lv_event_t *event) {
  if (!s_is_ready || (uintptr_t)lv_event_get_user_data(event) != s_generation ||
      s_screen != lv_screen_active() || ui_current_screen() != SCREEN_TIME)
    return;
  lv_obj_t *target = lv_event_get_target(event);
  if (s_page == PAGE_MANUAL) {
    if (target == s_save) {
      manual_save();
      return;
    }
    if (target == s_minus || target == s_plus) {
      field_adjust(target == s_plus ? 1 : -1);
      update_display();
      return;
    }
    for (int index = 0; index < FIELD_COUNT; ++index) {
      if (target == s_fields[index]) {
        s_focus = index;
        field_adjust(1);
        update_display();
        return;
      }
    }
  } else {
    for (int index = 0; index < s_menu.item_count; ++index) {
      if (target == s_menu.items[index]) {
        menu_component_select(&s_menu, index);
        activate(index);
        return;
      }
    }
  }
}
