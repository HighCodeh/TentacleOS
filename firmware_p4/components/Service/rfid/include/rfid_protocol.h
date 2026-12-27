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

#ifndef RFID_PROTOCOL_H
#define RFID_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "lf_rfid_rmt.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RFID_PROTOCOL_DATA_MAX    32U
#define RFID_PROTOCOL_NAME_MAX    20U
#define RFID_PROTOCOL_LABEL_SIZE  40U
#define RFID_PROTOCOL_BRIEF_SIZE  40U
#define RFID_PROTOCOL_FRAME_MAX   32768U
#define RFID_PROTOCOL_REPORT_SIZE 384U

typedef enum {
  RFID_PROTOCOL_EM4100,
  RFID_PROTOCOL_EM4100_32,
  RFID_PROTOCOL_EM4100_16,
  RFID_PROTOCOL_ELECTRA,
  RFID_PROTOCOL_H10301,
  RFID_PROTOCOL_IDTECK,
  RFID_PROTOCOL_INDALA26,
  RFID_PROTOCOL_INDALA224,
  RFID_PROTOCOL_IO_PROX_XSF,
  RFID_PROTOCOL_AWID,
  RFID_PROTOCOL_FDX_A,
  RFID_PROTOCOL_FDX_B,
  RFID_PROTOCOL_HID_GENERIC,
  RFID_PROTOCOL_HID_EX_GENERIC,
  RFID_PROTOCOL_PYRAMID,
  RFID_PROTOCOL_VIKING,
  RFID_PROTOCOL_JABLOTRON,
  RFID_PROTOCOL_PARADOX,
  RFID_PROTOCOL_PAC_STANLEY,
  RFID_PROTOCOL_KERI,
  RFID_PROTOCOL_GALLAGHER,
  RFID_PROTOCOL_NEXWATCH,
  RFID_PROTOCOL_SECURAKEY,
  RFID_PROTOCOL_GPROXII,
  RFID_PROTOCOL_NORALSY,
  RFID_PROTOCOL_INSTA_FOB,
  RFID_PROTOCOL_COUNT,
  RFID_PROTOCOL_ASK = 253,
  RFID_PROTOCOL_PSK = 254,
  RFID_PROTOCOL_AUTO = 255,
} rfid_protocol_id_t;

typedef struct {
  rfid_protocol_id_t protocol;
  uint8_t length;
  uint8_t data[RFID_PROTOCOL_DATA_MAX];
} rfid_protocol_record_t;

typedef struct {
  const char *name;
  uint8_t data_size;
  uint8_t confirmations;
  bool has_ask;
  bool has_psk;
} rfid_protocol_info_t;

typedef enum {
  RFID_PROGRAM_T5577 = 0,
  RFID_PROGRAM_EM4305,
  RFID_PROGRAM_COUNT,
} rfid_program_target_t;

typedef struct {
  rfid_program_target_t target;
  union {
    struct {
      uint32_t block[8];
      uint32_t count;
      uint8_t mask;
    } t5577;
    struct {
      uint32_t word[16];
      uint16_t mask;
    } em4305;
  };
} rfid_program_plan_t;

typedef struct rfid_protocol_decoder rfid_protocol_decoder_t;

typedef bool (*rfid_protocol_cancel_cb_t)(void *context);
typedef struct {
  const rfid_protocol_record_t *record;
  lf_rfid_rmt_pulse_t *pulses;
  size_t capacity;
  rfid_protocol_cancel_cb_t is_cancelled;
  void *context;
} rfid_protocol_encode_request_t;

esp_err_t rfid_protocol_encode_controlled(const rfid_protocol_encode_request_t *request,
                                          size_t *out_count);
const rfid_protocol_info_t *rfid_protocol_info(rfid_protocol_id_t protocol);
/* Human-readable family and name. Persist the canonical name from rfid_protocol_info(). */
esp_err_t rfid_protocol_label(rfid_protocol_id_t protocol, char *out_label, size_t capacity);
esp_err_t rfid_protocol_find(const char *name, rfid_protocol_id_t *out_protocol);
esp_err_t rfid_protocol_validate(const rfid_protocol_record_t *record);
/* A single format description without an identifier or record bytes. */
esp_err_t
rfid_protocol_brief(const rfid_protocol_record_t *record, char *out_text, size_t capacity);
// POLL v5 compatibility. The FDX-B number requires the animal flag.
esp_err_t
rfid_protocol_summary(const rfid_protocol_record_t *record, char *out_text, size_t capacity);
// Use the same FDX-B number as Details. A '?' marks a clear additional block flag.
esp_err_t rfid_protocol_display_summary(const rfid_protocol_record_t *record,
                                        char *out_text,
                                        size_t capacity);
/* Stored fields only, without a calculated layout or another RF operation. */
esp_err_t rfid_protocol_describe_record(const rfid_protocol_record_t *record,
                                        char *out_text,
                                        size_t capacity);
esp_err_t
rfid_protocol_describe(const rfid_protocol_record_t *record, char *out_text, size_t capacity);
/* Plans only. No chip data or configuration values are returned. */
esp_err_t
rfid_protocol_describe_layout(rfid_protocol_id_t protocol, char *out_text, size_t capacity);
esp_err_t rfid_protocol_decoder_create(rfid_protocol_id_t protocol,
                                       rfid_protocol_decoder_t **out_decoder);
void rfid_protocol_decoder_free(rfid_protocol_decoder_t *decoder);
esp_err_t rfid_protocol_decoder_reset(rfid_protocol_decoder_t *decoder);
bool rfid_protocol_decoder_has_candidate(const rfid_protocol_decoder_t *decoder);
esp_err_t rfid_protocol_decoder_feed(rfid_protocol_decoder_t *decoder,
                                     const lf_rfid_rmt_pulse_t *pulse,
                                     rfid_protocol_record_t *out_record);
esp_err_t rfid_protocol_encode(const rfid_protocol_record_t *record,
                               lf_rfid_rmt_pulse_t *out_pulses,
                               size_t capacity,
                               size_t *out_count);
esp_err_t rfid_protocol_validate_plan(const rfid_program_plan_t *plan);
esp_err_t rfid_protocol_program(const rfid_protocol_record_t *record,
                                rfid_program_target_t target,
                                rfid_program_plan_t *out_plan);

#ifdef __cplusplus
}
#endif
#endif
