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

#ifndef HOME_UI_H
#define HOME_UI_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Open the home screen. */
void ui_home_open(void);
/** @brief Stop the Home refresh timer before leaving the screen. */
void ui_home_close(void);
/** @brief Pause decorative work while dimmed/asleep; call under the LVGL lock. */
void ui_home_set_idle(bool is_idle);

#ifdef __cplusplus
}
#endif

#endif // HOME_UI_H
