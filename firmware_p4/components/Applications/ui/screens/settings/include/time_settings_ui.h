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

#ifndef TIME_SETTINGS_UI_H
#define TIME_SETTINGS_UI_H

#include "ui_manager.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Open the date & time editor screen. */
void ui_time_open(void);
void ui_time_close(void);
void ui_time_set_return(screen_id_t screen);

#ifdef __cplusplus
}
#endif

#endif // TIME_SETTINGS_UI_H
