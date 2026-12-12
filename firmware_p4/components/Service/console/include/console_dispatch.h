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

#ifndef CONSOLE_DISPATCH_H
#define CONSOLE_DISPATCH_H

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Linker ABI: guards SDK REPL and Companion calls without modifying the SDK.
esp_err_t __wrap_esp_console_run(const char *cmdline, int *cmd_ret);

#ifdef __cplusplus
}
#endif

#endif
