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

#ifndef QM_UI_H
#define QM_UI_H
#include "qm_core.h"
#include "qm_credentials.h"
#include "qm_upload.h"
#include "qm_theme.h"
#include "qm_node.h"
#include "lvgl.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef enum { QM_KEY_LEFT, QM_KEY_RIGHT, QM_KEY_UP, QM_KEY_DOWN, QM_KEY_OK, QM_KEY_BACK } qm_key_t;
typedef enum {
  QM_ACTION_START,
  QM_ACTION_STOP,
  QM_ACTION_PAUSE,
  QM_ACTION_QUIET,
  QM_ACTION_BAUD,
  QM_ACTION_LORA,
  QM_ACTION_LORA_PROFILE,
  QM_ACTION_SDR,
  QM_ACTION_SDR_MODE,
  QM_ACTION_SDR_TUNE,
  QM_ACTION_KEYS_REFRESH,
  QM_ACTION_SDR_DOWN,
  QM_ACTION_SDR_UP,
  QM_ACTION_SDR_STEP,
  QM_ACTION_SDR_GAIN
} qm_action_t;
typedef enum {
  QM_PAGE_WARDRIVE,
  QM_PAGE_DEVICES,
  QM_PAGE_RECON,
  QM_PAGE_HARDWARE,
  QM_PAGE_SETTINGS,
  QM_PAGE_LORA,
  QM_PAGE_SDR,
  QM_PAGE_HOME,
  QM_PAGE_LOGS,
  QM_PAGE_RADIO,
  QM_PAGE_STATS,
  QM_PAGE_NODE,
  QM_PAGE_KEYS,
  QM_PAGE_KEY_EDITOR,
  QM_PAGE_UPLOAD,
  QM_PAGE_SDR_SETTINGS,
  QM_PAGE_THEMES,
  QM_PAGE_NODE_STATUS,
  QM_PAGE_COUNT
} qm_page_t;
typedef enum {
  QM_UPLOAD_LIST_ACTION,
  QM_UPLOAD_START_ACTION,
  QM_UPLOAD_CANCEL_ACTION
} qm_upload_action_t;
typedef bool (*qm_ui_upload_cb_t)(qm_upload_action_t action, uint32_t id, unsigned site);
void qm_ui_upload_handler(qm_ui_upload_cb_t callback);
void qm_ui_upload_status(const qm_upload_view_t *view);
typedef bool (*qm_ui_key_save_cb_t)(qm_credential_t field, const char *value, size_t length);
void qm_ui_credentials(const qm_credentials_status_t *status);
void qm_ui_key_handler(qm_ui_key_save_cb_t callback);
bool qm_ui_is_home(void);
bool qm_ui_is_editing(void);
bool qm_ui_keyboard_text(const char *value);
void qm_ui_keyboard_backspace(void);
void qm_ui_keyboard_save(void);
void qm_ui_open_page(qm_page_t page);
void qm_ui_request_stop(void);
typedef void (*qm_ui_action_cb_t)(qm_action_t action);
typedef bool (*qm_ui_theme_cb_t)(unsigned theme);
typedef bool (*qm_ui_node_cb_t)(unsigned action, unsigned value);
void qm_ui_node_handler(qm_ui_node_cb_t callback);
void qm_ui_node_status(const qm_node_view_t *view);
void qm_ui_theme_handler(qm_ui_theme_cb_t callback);
void qm_ui_theme_status(unsigned theme);
void qm_ui_configure(const qm_ui_palette_t *palette, unsigned pages);
void qm_ui_deinit(void);
void qm_ui_retheme(const qm_ui_palette_t *palette);
bool qm_ui_healthy(void);
bool qm_ui_confirming(void);
void qm_ui_init(qm_ui_action_cb_t action, bool simulated);
void qm_ui_update(const qm_snapshot_t *snapshot, uint32_t now_ms);
void qm_ui_key(qm_key_t key);
bool qm_ui_is_booting(void);
unsigned qm_ui_page(void);
#ifdef __cplusplus
}
#endif
#endif
