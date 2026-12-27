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

#ifndef CMD_RFID_NATIVE_H
#define CMD_RFID_NATIVE_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Synchronous checks only. Asynchronous jobs already signal their own errors. */
bool cmd_rfid_native_report_idle_high(bool is_idle_high);
/* Returns -1 for legacy diagnostic subcommands. */
int cmd_rfid_native_run(int argc, char **argv);
void cmd_rfid_native_help(void);
/* REPL task only. Stop the console's active LF radio or library job. */
bool cmd_rfid_native_interrupt(void);

#ifdef __cplusplus
}
#endif
#endif
