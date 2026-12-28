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

#ifndef QM_CONSOLE_H
#define QM_CONSOLE_H
#include <stdbool.h>
#include <stdint.h>
#include "qm_credentials.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
  bool control, help, open;
  uint16_t length;
  uint8_t payload[QM_KEY_MAX_BYTES + 2];
} qm_console_request_t;
/* argv includes quartermaster at index zero; errors never echo arguments. */
bool qm_console_parse(int argc, char *const argv[], qm_console_request_t *out);
const char *qm_console_help(void);
#ifdef __cplusplus
}
#endif
#endif
