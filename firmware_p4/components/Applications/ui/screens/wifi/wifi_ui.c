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

#include "wifi_ui.h"

#include "esp_attr.h"
#include "esp_log.h"

#include "app_registry.h"
#include "menu_component_ui.h"
#include "notify_ui.h"
#include "ui_chrome.h"
#include "ui_manager.h"

#define OPEN_RECON          (-1)
#define OPEN_TESTS          (-3)
#define OPEN_CAPTIVE_PORTAL (-4)

typedef enum {
  WIFI_VIEW_MAIN,
  WIFI_VIEW_RECON,
  WIFI_VIEW_TESTS,
  WIFI_VIEW_CAPTIVE_PORTAL,
  WIFI_VIEW_COUNT
} wifi_view_t;

typedef struct {
  const char *name;
  const char *icon;
  int target;
} wifi_menu_item_t;

static const char *TAG = "UI_WIFI_MENU";
static lv_obj_t *s_screen;
static EXT_RAM_BSS_ATTR menu_component_t s_menu;
static wifi_view_t s_view;
static int s_selection[WIFI_VIEW_COUNT];

static const wifi_menu_item_t MAIN_ITEMS[] = {
    {"CONNECT TO NETWORK", "/assets/icons/wifi.bin", SCREEN_CONNECT_WIFI},
    {"HOTSPOT", "/assets/icons/wifi_tethering.bin", SCREEN_WIFI_HOTSPOT},
    {"SCAN & RECON", "/assets/icons/wifi_find.bin", OPEN_RECON},
    {"PACKET CAPTURE", "/assets/icons/download.bin", SCREEN_WIFI_PACKETS_MENU},
    {"AUTHORIZED TESTS", "/assets/icons/bolt.bin", OPEN_TESTS},
};
static const wifi_menu_item_t RECON_ITEMS[] = {
    {"WIFI SURVEY", "/assets/icons/wifi_find.bin", SCREEN_WIFI_SCAN_MENU},
    {"CHANNEL ANALYZER", "/assets/icons/graphic_eq.bin", SCREEN_WIFI_CHANNELS},
    {"SIGNAL LOCATOR", "/assets/icons/cell_tower.bin", SCREEN_WIFI_SIGNAL_LOCATOR},
    {"CLIENT INVENTORY", "/assets/icons/devices.bin", SCREEN_WIFI_CLIENTS},
    {"TARGET OBSERVER", "/assets/icons/devices.bin", SCREEN_WIFI_TARGET_CLIENTS},
    {"PROBE OBSERVER", "/assets/icons/wifi_find.bin", SCREEN_WIFI_PROBE_MON},
    {"DEAUTH WATCH", "/assets/icons/monitoring.bin", SCREEN_WIFI_DEAUTH_DETECTOR},
    {"ESP SCAN", "/assets/icons/wifi_find.bin", SCREEN_WIFI_ESP_SCAN},
    {"PORT SCANNER", "/assets/icons/troubleshoot.bin", SCREEN_WIFI_PORT_SCAN},
    {"WARDRIVING GPS", "/assets/icons/wifi_find.bin", SCREEN_WARDRIVE},
    {"SSID NOTEBOOK", "/assets/icons/bookmarks.bin", SCREEN_WIFI_NAMES},
};
static const wifi_menu_item_t TEST_ITEMS[] = {
    {"CAPTIVE PORTAL", "/assets/icons/wifi_tethering.bin", OPEN_CAPTIVE_PORTAL},
    {"DEAUTH & FRAME TESTS", "/assets/icons/bolt.bin", SCREEN_WIFI_ATTACK_MENU},
};
static const wifi_menu_item_t CAPTIVE_PORTAL_ITEMS[] = {
    {"EVIL TWIN", "/assets/icons/wifi_tethering.bin", SCREEN_WIFI_EVIL_TWIN},
    {"COMMON PORTAL", "/assets/icons/wifi_tethering.bin", SCREEN_WIFI_COMMON_PORTAL},
};

#define ITEM_COUNT(items) (sizeof(items) / sizeof((items)[0]))

typedef struct {
  const char *title;
  const char *icon;
  const wifi_menu_item_t *items;
  unsigned count;
} wifi_menu_group_t;

static const wifi_menu_group_t GROUPS[WIFI_VIEW_COUNT] = {
    {"WI-FI", "/assets/icons/wifi.bin", MAIN_ITEMS, ITEM_COUNT(MAIN_ITEMS)},
    {"SCAN & RECON", "/assets/icons/wifi_find.bin", RECON_ITEMS, ITEM_COUNT(RECON_ITEMS)},
    {"AUTHORIZED TESTS", "/assets/icons/bolt.bin", TEST_ITEMS, ITEM_COUNT(TEST_ITEMS)},
    {"CAPTIVE PORTAL",
     "/assets/icons/wifi_tethering.bin",
     CAPTIVE_PORTAL_ITEMS,
     ITEM_COUNT(CAPTIVE_PORTAL_ITEMS)},
};

static void open_view(wifi_view_t view);

static void wifi_menu_input(const input_event_t *event, void *context) {
  (void)context;
  bool press = event->action == INPUT_ACTION_PRESS;
  bool nav = press || event->action == INPUT_ACTION_REPEAT;
  if (event->button == INPUT_BTN_DOWN && nav)
    menu_component_next(&s_menu);
  else if (event->button == INPUT_BTN_UP && nav)
    menu_component_prev(&s_menu);
  else if (event->button == INPUT_BTN_BACK && press) {
    if (s_view == WIFI_VIEW_MAIN)
      ui_switch_screen(SCREEN_MENU);
    else if (s_view == WIFI_VIEW_CAPTIVE_PORTAL)
      open_view(WIFI_VIEW_TESTS);
    else
      open_view(WIFI_VIEW_MAIN);
  } else if ((event->button == INPUT_BTN_OK || event->button == INPUT_BTN_RIGHT) && press) {
    int selected = menu_component_get_selected(&s_menu);
    if (selected < 0 || selected >= (int)GROUPS[s_view].count)
      return;
    s_selection[s_view] = selected;
    int target = GROUPS[s_view].items[selected].target;
    if (target == OPEN_RECON)
      open_view(WIFI_VIEW_RECON);
    else if (target == OPEN_TESTS)
      open_view(WIFI_VIEW_TESTS);
    else if (target == OPEN_CAPTIVE_PORTAL)
      open_view(WIFI_VIEW_CAPTIVE_PORTAL);
    else if (target == SCREEN_WARDRIVE)
      app_registry_launch("Wardrive");
    else
      ui_switch_screen((screen_id_t)target);
  }
}

static void deleted(lv_event_t *event) {
  if (lv_event_get_target(event) == s_screen)
    s_screen = NULL;
}

static void open_view(wifi_view_t view) {
  lv_obj_t *next = ui_chrome_screen_create();
  if (next == NULL)
    goto cleanup;
  const wifi_menu_group_t *group = &GROUPS[view];
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  s_screen = next;
  s_menu = menu_component_create(next, group->title, group->icon);
  if (s_menu.screen == NULL)
    goto cleanup;
  for (unsigned i = 0; i < group->count; ++i) {
    if (view == WIFI_VIEW_MAIN && (i == 0 || i == 2))
      menu_component_add_section(&s_menu, i == 0 ? "Connectivity" : "Tools");
    if (menu_component_add_item(&s_menu, group->items[i].icon, group->items[i].name) == NULL)
      goto cleanup;
  }
  menu_component_select(&s_menu, s_selection[view]);
  s_view = view;
  lv_obj_add_event_cb(next, deleted, LV_EVENT_DELETE, NULL);
  ui_input_set_screen_handler(wifi_menu_input, NULL);
  ui_screen_load_owned(&s_screen, next);
  return;
cleanup:
  if (next != NULL) {
    if (s_screen == next)
      s_screen = NULL;
    lv_obj_delete(next);
  }
  ESP_LOGE(TAG, "Cannot allocate Wi-Fi menu");
  notify(NOTIFY_WARNING, "Wi-Fi menu unavailable");
  if (s_screen == NULL)
    ui_switch_screen(SCREEN_MENU);
}

void ui_wifi_menu_open(void) {
  wifi_view_t view = WIFI_VIEW_MAIN;
  screen_id_t from = ui_current_screen();
  for (unsigned group = WIFI_VIEW_RECON; group < WIFI_VIEW_COUNT; ++group)
    for (unsigned i = 0; i < GROUPS[group].count; ++i)
      if (GROUPS[group].items[i].target == (int)from)
        view = (wifi_view_t)group;
  open_view(view);
}
