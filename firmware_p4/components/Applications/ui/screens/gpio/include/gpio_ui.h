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

#ifndef UI_GPIO_H
#define UI_GPIO_H

#ifdef __cplusplus
extern "C" {
#endif

/** Open the external header controls for input, output, PWM and high impedance. */
void ui_gpio_open(void);
/** Stop polling and restore changed pins before navigation. Safe to call repeatedly. */
void ui_gpio_close(void);

#ifdef __cplusplus
}
#endif

#endif // UI_GPIO_H
