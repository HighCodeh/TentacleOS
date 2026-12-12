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

// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.

#ifndef NFC_MFC_DUMP_H
#define NFC_MFC_DUMP_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "highboy_nfc_compat.h"
#include "highboy_nfc_error.h"
#include "highboy_nfc_types.h"

#define NFC_MFC1K_SECTORS        16
#define NFC_MFC1K_BLOCKS         64
#define NFC_MFC_BLOCK_SIZE       16
#define NFC_MFC_KEY_SIZE         6
#define NFC_MFC_MAX_SECTORS      40
#define NFC_MFC_MAX_BLOCKS       256
#define NFC_MFC_PATH_MAX         128
#define NFC_MFC_DUMP_PAGE_BLOCKS 4U

typedef enum {
  NFC_MFC_DUMP_PHASE_KEYS,
  NFC_MFC_DUMP_PHASE_BLOCKS,
  NFC_MFC_DUMP_PHASE_SAVE,
} nfc_mfc_dump_phase_t;

typedef struct {
  nfc_mfc_dump_phase_t phase;
  int sector;
  int blocks_read;
  int keys_found;
  int total_blocks;
  int sector_count;
} nfc_mfc_dump_progress_t;

typedef struct {
  hb_nfc_err_t err;
  int total_blocks;
  int sector_count;
  uint8_t blocks[NFC_MFC_MAX_BLOCKS][NFC_MFC_BLOCK_SIZE];
  bool block_read[NFC_MFC_MAX_BLOCKS];
  uint8_t key_a[NFC_MFC_MAX_SECTORS][NFC_MFC_KEY_SIZE];
  uint8_t key_b[NFC_MFC_MAX_SECTORS][NFC_MFC_KEY_SIZE];
  bool key_a_found[NFC_MFC_MAX_SECTORS];
  bool key_b_found[NFC_MFC_MAX_SECTORS];
  int blocks_read;
  int sectors_complete;
  int keys_a_found;
  int keys_b_found;
  bool cancelled;
  bool saved;
  bool emulation_ready;
  char bin_path[NFC_MFC_PATH_MAX];
  char keys_path[NFC_MFC_PATH_MAX];
  char nfc_path[NFC_MFC_PATH_MAX];
} nfc_mfc_dump_result_t;

typedef bool (*nfc_mfc_dump_cancel_cb_t)(void *ctx);
typedef void (*nfc_mfc_dump_progress_cb_t)(const nfc_mfc_dump_progress_t *progress, void *ctx);

typedef struct {
  nfc_mfc_dump_cancel_cb_t cancel;
  nfc_mfc_dump_progress_cb_t progress;
  void *context;
} nfc_mfc_dump_callbacks_t;

/* Classic geometry, including 4K sectors 32..39 (16 blocks each). */
int nfc_mfc_dump_first_block(int sector);
int nfc_mfc_dump_sector_blocks(int sector);
int nfc_mfc_dump_block_sector(int block);

/* Read-only view of a stable result. Unknown bytes are ??, including unknown keys.
 * Page count is ceil(total_blocks / NFC_MFC_DUMP_PAGE_BLOCKS). No allocation or RF. */
esp_err_t nfc_mfc_dump_format_page(const nfc_mfc_dump_result_t *dump,
                                   size_t page,
                                   char *out,
                                   size_t capacity);

/* Reads Mini, 1K or 4K. Cancellation retains verified blocks and cached keys. */
hb_nfc_err_t nfc_mfc_dump_read(nfc_iso14443a_data_t *card,
                               const nfc_mfc_dump_callbacks_t *callbacks,
                               nfc_mfc_dump_result_t *out);

/**
 * @brief Read a MIFARE Classic 1K using cached/dictionary keys only.
 *
 * This routine never sends a write command and never runs nested attacks. It
 * owns the RF poller for the duration of the operation and always turns the
 * field off before returning.
 */
hb_nfc_err_t nfc_mfc_dump_read_1k(nfc_iso14443a_data_t *card,
                                  nfc_mfc_dump_cancel_cb_t cancel_cb,
                                  nfc_mfc_dump_progress_cb_t progress_cb,
                                  void *ctx,
                                  nfc_mfc_dump_result_t *out);

/**
 * @brief Save a complete or partial Classic profile without overwriting files.
 *
 * A raw binary is emitted only when every block and both keys are known.
 * Known keys are reconstructed into each sector trailer. Complete profiles
 * and partial profiles produce a Flipper .nfc file; unknown bytes are ??.
 * Holds the SD access lease through completion; unavailable storage is retryable.
 */
esp_err_t nfc_mfc_dump_save(const nfc_iso14443a_data_t *card, nfc_mfc_dump_result_t *dump);

#ifdef __cplusplus
}
#endif

#endif // NFC_MFC_DUMP_H
