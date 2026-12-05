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

#include "wardrive_ui.h"
#include "app_registry.h"
#include "ui_manager.h"
#include "ui_chrome.h"
#include "ui_theme.h"
#include "control_skin_ui.h"
#include "lvgl.h"
static lv_obj_t *s_screen;
static control_skin_action_t s_actions[CONTROL_SKIN_FOOTER_ACTIONS];
static void input(const input_event_t *event, void *ctx) {
  (void)ctx;
  if (event->action != INPUT_ACTION_PRESS)
    return;
  if (event->button == INPUT_BTN_BACK)
    ui_switch_screen(SCREEN_WIFI_MENU);
  else if (event->button == INPUT_BTN_OK)
    app_registry_launch("Wardrive");
}
void wardrive_ui_open(void) {
  s_screen = ui_chrome_screen_create();
  ui_chrome_header(s_screen, "Wardrive", NULL);
  lv_obj_t *text = lv_label_create(s_screen);
  lv_label_set_text(text, "USB GPS + Wi-Fi\n\nWardrive.hb\nInstalled on microSD");
  lv_obj_set_style_text_color(text, current_theme.text_main, 0);
  lv_obj_align(text, LV_ALIGN_CENTER, 0, 0);
  control_skin_footer_create(s_screen, s_actions);
  control_skin_action_set(&s_actions[1], CONTROL_GLYPH_OK, "Open");
  control_skin_action_set(&s_actions[2], CONTROL_GLYPH_BACK, "Back");
  ui_input_set_screen_handler(input, NULL);
  ui_screen_load_owned(&s_screen, s_screen);
}
void wardrive_ui_stop(void) {}
