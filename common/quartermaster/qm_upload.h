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

#ifndef QM_UPLOAD_H
#define QM_UPLOAD_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#define QM_UPLOAD_RECEIPT_BYTES 64U
#define QM_UPLOAD_JSON_DEPTH 12U
#define QM_UPLOAD_JSON_MEMBERS 128U
#define QM_UPLOAD_CHUNK 224U
#define QM_UPLOAD_KEY_BYTES 257U
#define QM_UPLOAD_REPLY_BYTES 4096U
#define QM_LOG_PAGE_SIZE 4U
#define QM_UPLOAD_LIMIT (40U * 1024U * 1024U)
#define QM_WARDRIFT_LIMIT (10U * 1024U * 1024U)
typedef enum {QM_SITE_WIGLE, QM_SITE_WDGWARS, QM_SITE_WARDRIFT, QM_SITE_COUNT} qm_site_t;
typedef enum {QM_UPLOAD_IDLE, QM_UPLOAD_PREPARING, QM_UPLOAD_CONNECTING, QM_UPLOAD_SENDING,
 QM_UPLOAD_RECEIPT, QM_UPLOAD_ACCEPTED, QM_UPLOAD_DUPLICATE, QM_UPLOAD_FAILED,
 QM_UPLOAD_CANCELLED, QM_UPLOAD_STATE_COUNT} qm_upload_state_t;
typedef enum {QM_UPLOAD_OK, QM_UPLOAD_NETWORK, QM_UPLOAD_CLOCK, QM_UPLOAD_CONNECTION,
 QM_UPLOAD_AUTH, QM_UPLOAD_RATE, QM_UPLOAD_SIZE, QM_UPLOAD_REJECTED, QM_UPLOAD_REPLY,
 QM_UPLOAD_TIMEOUT, QM_UPLOAD_STORAGE, QM_UPLOAD_KEYS, QM_UPLOAD_BUSY,
 QM_UPLOAD_UNCERTAIN, QM_UPLOAD_ERROR_COUNT} qm_upload_error_t;
typedef struct __attribute__((packed)) {uint32_t token, file_id, bytes; uint8_t site;} qm_upload_begin_t;
typedef struct __attribute__((packed)) {uint32_t token, offset; uint16_t length; uint8_t field; uint8_t data[QM_UPLOAD_CHUNK];} qm_upload_chunk_t;
typedef struct __attribute__((packed)) {uint32_t token, accepted, sent; uint16_t http_status;
 uint8_t state, error, active; char receipt[QM_UPLOAD_RECEIPT_BYTES];} qm_upload_wire_t;
typedef struct {uint32_t id, bytes, modified; uint8_t delivered;} qm_log_entry_t;
typedef struct {qm_log_entry_t logs[QM_LOG_PAGE_SIZE];uint8_t count;bool more,listing;
 uint32_t cursor;uint8_t list_error;qm_upload_wire_t upload;uint32_t file_id,total;
 uint8_t site,owner;bool busy;} qm_upload_view_t;
const char *qm_upload_site(unsigned site);
const char *qm_upload_url(unsigned site);
const char *qm_upload_state(unsigned state);
const char *qm_upload_error(unsigned error);
bool qm_upload_finished(unsigned state);
void qm_upload_reply(unsigned site, unsigned status, const char *body, size_t length, qm_upload_wire_t *out);
bool qm_upload_json_bounded(const char *body, size_t length);
bool qm_upload_receipt_valid(const char *value);
void qm_upload_wipe(void *bytes,size_t length);
#ifdef __cplusplus
}
#endif
#endif
