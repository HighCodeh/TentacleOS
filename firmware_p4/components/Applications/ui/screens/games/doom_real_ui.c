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

#include "doom_real_ui.h"

#include "esp_log.h"

#include "doom_highboy.h"
#include "notify_ui.h"
#include "ui_chrome.h"
#include "ui_list.h"
#include "ui_liveness.h"
#include "ui_manager.h"

static const char *TAG = "DOOM_UI";

void ui_doom_real_open(void) {
  lv_obj_t *screen = ui_chrome_screen_create();
  if (screen == NULL)
    goto cleanup;
  if (ui_chrome_header(screen, "DOOM", NULL) == NULL ||
      ui_list_empty_create(screen, "Loading DOOM", "/sdcard/doom/doom1.wad", FILE_ICON_FILE) ==
          NULL)
    goto cleanup;

  ui_screen_load(screen);
  // The engine takes direct panel ownership after this loading screen settles.
  highboy_doom_start(ui_render_beat_kick);
  return;

cleanup:
  if (screen != NULL)
    lv_obj_delete(screen);
  ESP_LOGE(TAG, "Cannot create loading screen");
  notify(NOTIFY_WARNING, "DOOM screen unavailable");
  ui_switch_screen(SCREEN_GAMES_MENU);
}
