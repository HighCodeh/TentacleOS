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

#ifndef RFID_MENU_UI_H
#define RFID_MENU_UI_H

#include <stdbool.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Open the RFID menu and check the microSD library asynchronously without RF. */
void ui_rfid_menu_open(void);

/** @brief Open a library entry or inspect an archive entry from Files without starting RF. */
bool ui_rfid_menu_open_file(const char *folder, const char *entry, bool is_archive);

/** @brief Apply the shared extended alphabet to labels with non-ASCII text. */
void ui_rfid_menu_apply_text_font(lv_obj_t *root, const char *text);

/** @brief Detach the screen and request asynchronous cleanup of its pending operation. */
void ui_rfid_menu_stop(void);

#ifdef __cplusplus
}
#endif

#endif // RFID_MENU_UI_H
