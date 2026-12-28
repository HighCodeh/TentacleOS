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

#ifndef QM_LOGBOOK_H
#define QM_LOGBOOK_H
#include "qm_upload.h"
#include <stdio.h>
#ifdef __cplusplus
extern "C" {
#endif
bool qm_logbook_list(const char *root,uint32_t after,qm_upload_view_t *out);
FILE *qm_logbook_open(const char *root,uint32_t id,qm_log_entry_t *out);
bool qm_logbook_receipt(const char *root,const qm_log_entry_t *file,unsigned site,const qm_upload_wire_t *result);
#ifdef __cplusplus
}
#endif
#endif
