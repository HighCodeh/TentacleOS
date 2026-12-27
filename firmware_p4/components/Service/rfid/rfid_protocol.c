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

#include "rfid_protocol.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "rfid_config.h"
#include "protocols/rfid_country.h"
#include "protocols/rfid_protocol_internal.h"

#define CONTEXT_ALIGNMENT        16U
#define MAX_CONTEXT_BYTES        32768U
#define MAX_INPUT_DURATION_US    200000U
#define ENCODER_BATCH_PULSES     128U
#define T5577_OTP                (UINT32_C(1) << 8U)
#define T5577_RESTRICTED_BITS    (RFID_T5577_PWD | RFID_T5577_AOR | T5577_OTP)
#define EM4305_LAYOUT_BITS       0x0003C3FFU
#define FDX_NATIONAL_BITS        38U
#define FDX_COUNTRY_BITS         10U
#define FDX_EXTRA_FLAG           48U
#define FDX_RUDI_FLAG            49U
#define FDX_VISUAL_BIT           50U
#define FDX_VISUAL_BITS          3U
#define FDX_RFU_BIT              53U
#define FDX_RFU_BITS             2U
#define FDX_USER_BIT             55U
#define FDX_USER_BITS            5U
#define FDX_TEMP_BIT             64U
#define FDX_TEMP_PARITY          72U
#define FDX_TEMP_RESERVED        73U
#define FDX_TEMP_RESERVED_BITS   3U
#define FDX_TEMP_BASE_F          74U
#define FDX_TEMP_STEPS_PER_F     5U
#define FDX_TEMP_STEPS_PER_C     9U
#define FREEZING_F               32U
#define HUNDREDTHS               100U
#define FDX_A_VALUE_MASK         0x7FU
#define TEMP_TEXT_SIZE           24U
#define COUNTRY_CODES_LENGTH     6
#define T5577_MODULATION_MASK    0x0001F000U
#define T5577_RATE_SHIFT         18U
#define T5577_RATE_MASK          7U
#define T5577_EXTENDED_RATE_MASK 63U
#define T5577_EXTENDED_RATE_STEP 2U
#define T5577_LAST_BLOCK         7U
#define EM4305_LAST_USER_WORD    13U
#define EM4305_CONFIG_WORD       4U
#define EM4305_CODE_MASK         0x3C0U
#define MEMORY_CELL_BITS         32U
#define TARGET_TEXT_SIZE         24U
#define FDX_ANIMAL_FLAG          63U
#define FDX_REPLACEMENT_BIT      60U
#define FDX_REPLACEMENT_BITS     3U
#define BITS_PER_BYTE            8U
#define HID_PROX_BITS            44U
#define HID_PROX_SHORT_HEADER    6U
#define HID_PROX_FIXED_BITS      37U
#define HID_PROX_MIN_BITS        26U
#define SECURAKEY_PREFIX_BITS    16U
#define SECURAKEY_SHORT_FRAME    64U
#define NORALSY_YEAR_START       44U
#define NORALSY_YEAR_SIZE        8U
#define INDALA26_PADDING         3U
#define INDALA224_PREFIX_BITS    29U
#define INDALA224_PHASE_CHANGE   (UINT32_C(1) << (INDALA224_PREFIX_BITS - 1U))
#define GPROXII_HEADER_BITS      6U
#define GPROXII_HEADER           0x3EU
#define GPROXII_MARKER_PERIOD    5U
#define GPROXII_BODY_BITS        90U
#define NORALSY_CENTURY_PIVOT    0x60U
#define DECIMAL_NIBBLE_MAX       9U
#define NIBBLE_SIZE              4U
#define NIBBLE_MASK              0x0FU
#define NEXWATCH_MODE_START      40U
#define NEXWATCH_PAYLOAD_BYTE    1U
#define AWID_STORED_PADDING      6U
#define IDTECK_PREFIX            "IDTK"
#define INSTAFOB_HEADER          0x00107060U
#define INSTAFOB_HEADER_BITS     32U

struct rfid_protocol_decoder {
  rfid_protocol_id_t selected;
  uint8_t repeats[RFID_PROTOCOL_COUNT];
  uint8_t previous[RFID_PROTOCOL_COUNT][RFID_PROTOCOL_DATA_MAX];
  void *states[RFID_PROTOCOL_COUNT];
};

typedef struct {
  uint32_t t5577_config;
  uint32_t em4305_config;
  unsigned blocks;
  unsigned words;
  unsigned divisor;
} rfid_layout_t;

typedef struct {
  const char *family;
  uint16_t frame_bits;
  const char *detail;
} rfid_format_t;

typedef enum {
  RFID_DESCRIPTION_BRIEF,
  RFID_DESCRIPTION_SUMMARY,
  RFID_DESCRIPTION_DISPLAY,
  RFID_DESCRIPTION_DETAILS,
  RFID_DESCRIPTION_COUNT,
} rfid_description_t;

static const char *TAG = "RFID_PROTOCOL";
// Frame lengths describe one encoded unit, without repetitions or a sequence terminator.
static const rfid_format_t s_formats[] = {
    [RFID_PROTOCOL_EM4100] = {"EM-Micro", 64, "Variant  EM4100/64"},
    [RFID_PROTOCOL_EM4100_32] = {"EM-Micro", 64, "Variant  EM4100/32"},
    [RFID_PROTOCOL_EM4100_16] = {"EM-Micro", 64, "Variant  EM4100/16"},
    [RFID_PROTOCOL_ELECTRA] = {"Electra", 128, "Epilogue  24 stored bits"},
    [RFID_PROTOCOL_H10301] = {"HID", 96, "Format  26 bits"},
    [RFID_PROTOCOL_IDTECK] = {"IDTECK", 64, NULL},
    [RFID_PROTOCOL_INDALA26] = {"Motorola", 64, "Format  26 bits"},
    [RFID_PROTOCOL_INDALA224] = {"Motorola", 224, "Variant  Extended"},
    [RFID_PROTOCOL_IO_PROX_XSF] = {"Kantech", 64, NULL},
    [RFID_PROTOCOL_AWID] = {"AWID", 96, NULL},
    [RFID_PROTOCOL_FDX_A] = {"FECAVA", 96, NULL},
    [RFID_PROTOCOL_FDX_B] = {"ISO", 128, NULL},
    [RFID_PROTOCOL_HID_GENERIC] = {"Generic", 96, NULL},
    [RFID_PROTOCOL_HID_EX_GENERIC] = {"Generic", 192, "Variant  HID Extended"},
    [RFID_PROTOCOL_PYRAMID] = {"Farpointe", 128, NULL},
    [RFID_PROTOCOL_VIKING] = {"Viking", 64, "Frame check  XOR"},
    [RFID_PROTOCOL_JABLOTRON] = {"Jablotron", 64, "Frame check  Checksum"},
    [RFID_PROTOCOL_PARADOX] = {"Paradox", 96, "Format  Paradox Prox"},
    [RFID_PROTOCOL_PAC_STANLEY] = {"PAC / Stanley", 128, "Check  Parity and XOR"},
    [RFID_PROTOCOL_KERI] = {"Keri", 64, "Payload  28 bits"},
    [RFID_PROTOCOL_GALLAGHER] = {"Gallagher", 96, "Frame check  CRC-8"},
    [RFID_PROTOCOL_NEXWATCH] = {"Honeywell", 96, NULL},
    [RFID_PROTOCOL_SECURAKEY] = {"Securakey", 96, NULL},
    [RFID_PROTOCOL_GPROXII] = {"Guardall", 96, "Payload  90 framed bits"},
    [RFID_PROTOCOL_NORALSY] = {"Noralsy", 96, NULL},
    [RFID_PROTOCOL_INSTA_FOB] = {"Hillman Group", 224, NULL},
};
_Static_assert(RFID_COUNT_OF(s_formats) == RFID_PROTOCOL_COUNT, "Missing LF format");
static const rfid_protocol_ops_t *const OPS[RFID_PROTOCOL_COUNT] = {
    &rfid_ops_em4100,      &rfid_ops_em4100_32,      &rfid_ops_em4100_16,   &rfid_ops_electra,
    &rfid_ops_h10301,      &rfid_ops_idteck,         &rfid_ops_indala26,    &rfid_ops_indala224,
    &rfid_ops_io_prox_xsf, &rfid_ops_awid,           &rfid_ops_fdx_a,       &rfid_ops_fdx_b,
    &rfid_ops_hid_generic, &rfid_ops_hid_ex_generic, &rfid_ops_pyramid,     &rfid_ops_viking,
    &rfid_ops_jablotron,   &rfid_ops_paradox,        &rfid_ops_pac_stanley, &rfid_ops_keri,
    &rfid_ops_gallagher,   &rfid_ops_nexwatch,       &rfid_ops_securakey,   &rfid_ops_gproxii,
    &rfid_ops_noralsy,     &rfid_ops_insta_fob,
};

static bool is_protocol(rfid_protocol_id_t protocol);
static bool accepts(rfid_protocol_id_t selection, rfid_protocol_id_t id);
static uint64_t field_lsb(const uint8_t *data, size_t start, size_t width);
static size_t aligned_size(size_t bytes);
static const char *encoding_name(uint32_t configuration);
static esp_err_t calculate_layout(const rfid_protocol_record_t *record, rfid_layout_t *out_layout);
static esp_err_t short_description(const rfid_protocol_record_t *record,
                                   char *out_text,
                                   size_t capacity,
                                   rfid_description_t description);
static int describe_format(const rfid_protocol_record_t *record,
                           char *out_text,
                           size_t size,
                           rfid_description_t description);
static uint64_t fdx_a_id(const rfid_protocol_record_t *record);
static int
describe_animal(const uint8_t *data, char *out_text, size_t size, rfid_description_t description);
static int describe_fields(const rfid_protocol_record_t *record, char *out_text, size_t size);
static unsigned hid_format_bits(const uint8_t *data);
static bool is_rkkth(const uint8_t *data);
static void *create_encoder(const rfid_protocol_record_t *record, bool snapshot);

const rfid_protocol_info_t *rfid_protocol_info(rfid_protocol_id_t protocol) {
  return is_protocol(protocol) ? &OPS[protocol]->info : NULL;
}

esp_err_t rfid_protocol_label(rfid_protocol_id_t protocol, char *out_label, size_t capacity) {
  if (out_label == NULL || !capacity)
    return ESP_ERR_INVALID_ARG;
  out_label[0] = '\0';
  const rfid_protocol_info_t *info = rfid_protocol_info(protocol);
  if (!info)
    return ESP_ERR_INVALID_ARG;
  const char *family = s_formats[protocol].family;
  bool has_prefix = protocol != RFID_PROTOCOL_PAC_STANLEY && strcasecmp(family, info->name) != 0;
  int length = has_prefix ? snprintf(out_label, capacity, "%s %s", family, info->name)
                          : snprintf(out_label, capacity, "%s", info->name);
  if (length <= 0 || (size_t)length >= capacity) {
    out_label[0] = '\0';
    return ESP_ERR_INVALID_SIZE;
  }
  return ESP_OK;
}

esp_err_t rfid_protocol_find(const char *name, rfid_protocol_id_t *out_protocol) {
  if (name == NULL || out_protocol == NULL)
    return ESP_ERR_INVALID_ARG;
  for (uint8_t id = 0; id < RFID_PROTOCOL_COUNT; id++) {
    if (strcmp(name, OPS[id]->info.name) == 0) {
      *out_protocol = id;
      return ESP_OK;
    }
  }
  return ESP_ERR_NOT_FOUND;
}

esp_err_t rfid_protocol_validate(const rfid_protocol_record_t *record) {
  if (record == NULL || !is_protocol(record->protocol) ||
      record->length != OPS[record->protocol]->info.data_size) {
    return ESP_ERR_INVALID_ARG;
  }
  return ESP_OK;
}

esp_err_t
rfid_protocol_brief(const rfid_protocol_record_t *record, char *out_text, size_t capacity) {
  return short_description(record, out_text, capacity, RFID_DESCRIPTION_BRIEF);
}

esp_err_t
rfid_protocol_summary(const rfid_protocol_record_t *record, char *out_text, size_t capacity) {
  return short_description(record, out_text, capacity, RFID_DESCRIPTION_SUMMARY);
}

esp_err_t rfid_protocol_display_summary(const rfid_protocol_record_t *record,
                                        char *out_text,
                                        size_t capacity) {
  return short_description(record, out_text, capacity, RFID_DESCRIPTION_DISPLAY);
}

esp_err_t rfid_protocol_describe_record(const rfid_protocol_record_t *record,
                                        char *out_text,
                                        size_t capacity) {
  if (out_text == NULL || capacity == 0)
    return ESP_ERR_INVALID_ARG;
  out_text[0] = '\0';
  if (rfid_protocol_validate(record) != ESP_OK)
    return ESP_ERR_INVALID_ARG;
  const rfid_protocol_info_t *info = &OPS[record->protocol]->info;
  const char *mode = info->has_ask ? (info->has_psk ? "ASK / PSK" : "ASK") : "PSK";
  const rfid_format_t *format = &s_formats[record->protocol];
  unsigned frame_bits = format->frame_bits;
  if (record->protocol == RFID_PROTOCOL_SECURAKEY && is_rkkth(record->data)) {
    frame_bits = SECURAKEY_SHORT_FRAME;
  }
  int written = snprintf(out_text,
                         capacity,
                         "Protocol  %s\nFamily  %s\nReceiver  %s\nStored  %u bits"
                         "\nFrame  %u bits\nConfirmations  %u",
                         info->name,
                         format->family,
                         mode,
                         record->length * BITS_PER_BYTE,
                         frame_bits,
                         info->confirmations);
  if (written < 0 || (size_t)written >= capacity)
    goto overflow;
  size_t offset = (size_t)written;
  written = describe_fields(record, out_text + offset, capacity - offset);
  if (written >= 0 && (size_t)written < capacity - offset)
    return ESP_OK;
overflow:
  out_text[0] = '\0';
  return ESP_ERR_INVALID_SIZE;
}

esp_err_t
rfid_protocol_describe(const rfid_protocol_record_t *record, char *out_text, size_t capacity) {
  esp_err_t error = rfid_protocol_describe_record(record, out_text, capacity);
  if (error != ESP_OK)
    return error;
  size_t offset = strlen(out_text);
  rfid_layout_t layout;
  error = calculate_layout(record, &layout);
  if (error != ESP_OK) {
    out_text[0] = '\0';
    return error;
  }
  char em_layout[TARGET_TEXT_SIZE] = "unsupported";
  if (layout.words)
    snprintf(em_layout, sizeof(em_layout), "%u words", layout.words);
  int written =
      snprintf(out_text + offset,
               capacity - offset,
               "\nCalculated layout\nT5577  %u blocks\nCoding  %s\nRate  RF/%u\nEM4305  %s",
               layout.blocks,
               encoding_name(layout.t5577_config),
               layout.divisor,
               em_layout);
  if (written >= 0 && (size_t)written < capacity - offset)
    return ESP_OK;
  out_text[0] = '\0';
  return ESP_ERR_INVALID_SIZE;
}

esp_err_t
rfid_protocol_describe_layout(rfid_protocol_id_t protocol, char *out_text, size_t capacity) {
  if (out_text == NULL || !capacity)
    return ESP_ERR_INVALID_ARG;
  out_text[0] = '\0';
  const rfid_protocol_info_t *info = rfid_protocol_info(protocol);
  if (info == NULL)
    return ESP_ERR_INVALID_ARG;
  // A layout depends on the format alone. Keep record bytes out of this operation.
  rfid_protocol_record_t example = {.protocol = protocol, .length = info->data_size};
  rfid_layout_t layout;
  esp_err_t error = calculate_layout(&example, &layout);
  if (error != ESP_OK)
    return error;
  const char *protection = "\nBlank tags only\nLocks  Unknown\nPassword  Unsupported";
  if (protocol == RFID_PROTOCOL_SECURAKEY) {
    rfid_layout_t full;
    example.data[0] = 1;
    error = calculate_layout(&example, &full);
    if (error != ESP_OK)
      return error;
    if (!layout.words || !full.words)
      return ESP_ERR_INVALID_RESPONSE;
    int written = snprintf(out_text,
                           capacity,
                           "Plan  %s\nNo tag accessed\nT5577  Page 0\nConfig  Block 0"
                           "\nRKKTH  Blocks 1-%u\nRKKT  Blocks 1-%u\n%s  RF/%u"
                           "\nBlock 7  Unused\nEM4305  Plan\nConfig  Word 4"
                           "\nRKKTH  Words 5-%u\nRKKT  Words 5-%u\nManchester  RF/%u"
                           "\nRF/40  330 pF only\nW14-15  Untouched%s",
                           info->name,
                           layout.blocks - 1U,
                           full.blocks - 1U,
                           encoding_name(layout.t5577_config),
                           layout.divisor,
                           EM4305_CONFIG_WORD + layout.words - 1U,
                           EM4305_CONFIG_WORD + full.words - 1U,
                           (unsigned)RFID_EM4305_GET_BITRATE(layout.em4305_config),
                           protection);
    if (written > 0 && (size_t)written < capacity)
      return ESP_OK;
    goto overflow;
  }
  unsigned last = layout.blocks - 1U;
  int length = snprintf(out_text,
                        capacity,
                        "Plan  %s\nNo tag accessed\nT5577  Page 0\nConfig  Block 0"
                        "\nData  Blocks 1-%u\nUsed  %u of %u bits\n%s  RF/%u"
                        "\nBlock 7  %s\nPassword slot  %s",
                        info->name,
                        last,
                        last * MEMORY_CELL_BITS,
                        T5577_LAST_BLOCK * MEMORY_CELL_BITS,
                        encoding_name(layout.t5577_config),
                        layout.divisor,
                        last == T5577_LAST_BLOCK ? "In use" : "Unused",
                        last == T5577_LAST_BLOCK ? "Conflict" : "Not used");
  if (length < 0 || (size_t)length >= capacity)
    goto overflow;
  size_t left = capacity - (size_t)length;
  char *tail = out_text + length;
  if (layout.words) {
    unsigned used = layout.words - 1U;
    unsigned available = EM4305_LAST_USER_WORD - EM4305_CONFIG_WORD;
    bool is_manchester =
        (layout.em4305_config & EM4305_CODE_MASK) == RFID_EM4305_MODULATION_MANCHESTER;
    length = snprintf(tail,
                      left,
                      "\nEM4305  Plan\nConfig  Word 4\nData  Words 5-%u"
                      "\nUsed  %u of %u bits\n%s  RF/%u\nW14-15  Untouched%s",
                      EM4305_CONFIG_WORD + used,
                      used * MEMORY_CELL_BITS,
                      available * MEMORY_CELL_BITS,
                      is_manchester ? "Manchester" : "Biphase",
                      (unsigned)RFID_EM4305_GET_BITRATE(layout.em4305_config),
                      protection);
  } else {
    length = snprintf(tail, left, "\nEM4305  Unsupported%s", protection);
  }
  if (length >= 0 && (size_t)length < left)
    return ESP_OK;
overflow:
  out_text[0] = '\0';
  return ESP_ERR_INVALID_SIZE;
}

esp_err_t rfid_protocol_decoder_create(rfid_protocol_id_t protocol,
                                       rfid_protocol_decoder_t **out_decoder) {
  if (out_decoder == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_decoder = NULL;
  if (!is_protocol(protocol) && protocol != RFID_PROTOCOL_AUTO && protocol != RFID_PROTOCOL_ASK &&
      protocol != RFID_PROTOCOL_PSK)
    return ESP_ERR_INVALID_ARG;
  size_t total = aligned_size(sizeof(rfid_protocol_decoder_t));
  for (uint8_t id = 0; id < RFID_PROTOCOL_COUNT; id++) {
    if (accepts(protocol, id)) {
      total += aligned_size(OPS[id]->state_size);
    }
  }
  if (total > MAX_CONTEXT_BYTES)
    return ESP_ERR_INVALID_SIZE;
  rfid_protocol_decoder_t *decoder =
      heap_caps_calloc(1, total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (decoder == NULL) {
    ESP_LOGE(TAG, "Decoder state allocation failed");
    return ESP_ERR_NO_MEM;
  }
  decoder->selected = protocol;
  uint8_t *next = (uint8_t *)decoder + aligned_size(sizeof(*decoder));
  for (uint8_t id = 0; id < RFID_PROTOCOL_COUNT; id++) {
    if (accepts(protocol, id)) {
      decoder->states[id] = next;
      next += aligned_size(OPS[id]->state_size);
    }
  }
  rfid_protocol_decoder_reset(decoder);
  *out_decoder = decoder;
  return ESP_OK;
}

void rfid_protocol_decoder_free(rfid_protocol_decoder_t *decoder) {
  free(decoder);
}

esp_err_t rfid_protocol_decoder_reset(rfid_protocol_decoder_t *decoder) {
  if (decoder == NULL)
    return ESP_ERR_INVALID_ARG;
  memset(decoder->repeats, 0, sizeof(decoder->repeats));
  memset(decoder->previous, 0, sizeof(decoder->previous));
  for (uint8_t id = 0; id < RFID_PROTOCOL_COUNT; id++) {
    if (decoder->states[id] != NULL) {
      memset(decoder->states[id], 0, OPS[id]->state_size);
      OPS[id]->initialize(decoder->states[id]);
      OPS[id]->reset(decoder->states[id]);
    }
  }
  return ESP_OK;
}

bool rfid_protocol_decoder_has_candidate(const rfid_protocol_decoder_t *decoder) {
  if (decoder == NULL)
    return false;
  for (uint8_t id = 0; id < RFID_PROTOCOL_COUNT; id++) {
    if (decoder->repeats[id] != 0)
      return true;
  }
  return false;
}

esp_err_t rfid_protocol_decoder_feed(rfid_protocol_decoder_t *decoder,
                                     const lf_rfid_rmt_pulse_t *pulse,
                                     rfid_protocol_record_t *out_record) {
  if (decoder == NULL || pulse == NULL || out_record == NULL || pulse->duration_us == 0 ||
      pulse->duration_us > MAX_INPUT_DURATION_US) {
    return ESP_ERR_INVALID_ARG;
  }
  for (uint8_t id = 0; id < RFID_PROTOCOL_COUNT; id++) {
    const rfid_protocol_ops_t *ops = OPS[id];
    if (decoder->states[id] == NULL ||
        !ops->feed(decoder->states[id], pulse->level, pulse->duration_us))
      continue;
    const uint8_t *data = ops->data(decoder->states[id]);
    if (decoder->repeats[id] != 0 &&
        memcmp(decoder->previous[id], data, ops->info.data_size) == 0) {
      if (decoder->repeats[id] < ops->info.confirmations)
        decoder->repeats[id]++;
    } else {
      memcpy(decoder->previous[id], data, ops->info.data_size);
      decoder->repeats[id] = 1;
    }
    if (decoder->repeats[id] == ops->info.confirmations) {
      memset(out_record, 0, sizeof(*out_record));
      out_record->protocol = id;
      out_record->length = ops->info.data_size;
      memcpy(out_record->data, data, out_record->length);
      return ESP_OK;
    }
  }
  return ESP_ERR_NOT_FOUND;
}

esp_err_t rfid_protocol_encode(const rfid_protocol_record_t *record,
                               lf_rfid_rmt_pulse_t *out_pulses,
                               size_t capacity,
                               size_t *out_count) {
  const rfid_protocol_encode_request_t request = {
      .record = record, .pulses = out_pulses, .capacity = capacity};
  return rfid_protocol_encode_controlled(&request, out_count);
}

esp_err_t rfid_protocol_encode_controlled(const rfid_protocol_encode_request_t *request,
                                          size_t *out_count) {
  if (out_count != NULL)
    *out_count = 0;
  if (request == NULL)
    return ESP_ERR_INVALID_ARG;
  const rfid_protocol_record_t *record = request->record;
  lf_rfid_rmt_pulse_t *out_pulses = request->pulses;
  size_t capacity = request->capacity;
  if (out_count != NULL)
    *out_count = 0;
  if (rfid_protocol_validate(record) != ESP_OK || out_pulses == NULL || out_count == NULL ||
      capacity == 0 || capacity > RFID_PROTOCOL_FRAME_MAX)
    return ESP_ERR_INVALID_ARG;
  const rfid_protocol_ops_t *ops = OPS[record->protocol];
  void *state = create_encoder(record, true);
  if (state == NULL)
    return ESP_ERR_NO_MEM;
  esp_err_t error = ESP_ERR_INVALID_RESPONSE;
  if (!ops->encode(state))
    goto cleanup;
  uint8_t *snapshot = (uint8_t *)state + aligned_size(ops->state_size);
  memcpy(snapshot, state, ops->state_size);
  size_t span = 1;
  size_t period = 0;
  bool has_cycle = false;
  for (size_t searched = 0; searched < RFID_PROTOCOL_FRAME_MAX * 4U; searched++) {
    (void)ops->next(state);
    period++;
    if (memcmp(snapshot, state, ops->state_size) == 0) {
      has_cycle = true;
      break;
    }
    if (period == span) {
      memcpy(snapshot, state, ops->state_size);
      span *= 2U;
      period = 0;
    }
    if (searched % ENCODER_BATCH_PULSES == 0) {
      vTaskDelay(1);
      if (request->is_cancelled && request->is_cancelled(request->context)) {
        error = ESP_ERR_INVALID_STATE;
        goto cleanup;
      }
    }
  }
  if (!has_cycle || period > capacity) {
    error = ESP_ERR_INVALID_SIZE;
    goto cleanup;
  }
  if (ops->rewind_period)
    ops->rewind_period(state);
  size_t written = 0;
  while (written < period) {
    rfid_symbol_t symbol = ops->next(state);
    if (symbol.cycles == 0 || symbol.cycles > MAX_INPUT_DURATION_US / RFID_CARRIER_CYCLE_US) {
      goto cleanup;
    }
    out_pulses[written++] = (lf_rfid_rmt_pulse_t){
        .level = symbol.level, .duration_us = symbol.cycles * RFID_CARRIER_CYCLE_US};
    if (written % ENCODER_BATCH_PULSES == 0) {
      vTaskDelay(1);
      if (request->is_cancelled && request->is_cancelled(request->context)) {
        error = ESP_ERR_INVALID_STATE;
        goto cleanup;
      }
    }
  }
  *out_count = written;
  error = ESP_OK;
cleanup:
  free(state);
  return error;
}

esp_err_t rfid_protocol_validate_plan(const rfid_program_plan_t *plan) {
  if (plan == NULL)
    return ESP_ERR_INVALID_ARG;
  if (plan->target == RFID_PROGRAM_T5577) {
    uint32_t config = plan->t5577.block[0];
    unsigned last = (config >> RFID_T5577_MAXBLOCK_SHIFT) & T5577_LAST_BLOCK;
    if (!last || plan->t5577.count != last + 1U || plan->t5577.mask ||
        (config & T5577_RESTRICTED_BITS)) {
      return ESP_ERR_INVALID_ARG;
    }
    return ESP_OK;
  }
  if (plan->target != RFID_PROGRAM_EM4305)
    return ESP_ERR_INVALID_ARG;
  uint32_t config = plan->em4305.word[EM4305_CONFIG_WORD];
  unsigned last = (config >> RFID_EM4305_MAXBLOCK_SHIFT) & NIBBLE_MASK;
  unsigned encoding = config & EM4305_CODE_MASK;
  if ((config & ~EM4305_LAYOUT_BITS) || last < RFID_EM4305_FIRST_USER_BLOCK ||
      last > EM4305_LAST_USER_WORD || !rfid_config_supports_rate(RFID_EM4305_GET_BITRATE(config)) ||
      plan->em4305.mask != (1U << (last + 1U)) - (1U << EM4305_CONFIG_WORD) ||
      (encoding != RFID_EM4305_MODULATION_MANCHESTER &&
       encoding != RFID_EM4305_MODULATION_BIPHASE)) {
    return ESP_ERR_INVALID_ARG;
  }
  return ESP_OK;
}

esp_err_t rfid_protocol_program(const rfid_protocol_record_t *record,
                                rfid_program_target_t target,
                                rfid_program_plan_t *out_plan) {
  if (rfid_protocol_validate(record) != ESP_OK || out_plan == NULL ||
      (unsigned)target >= RFID_PROGRAM_COUNT)
    return ESP_ERR_INVALID_ARG;
  memset(out_plan, 0, sizeof(*out_plan));
  out_plan->target = target;
  void *state = create_encoder(record, false);
  if (state == NULL)
    return ESP_ERR_NO_MEM;
  esp_err_t error =
      OPS[record->protocol]->program(state, out_plan) ? ESP_OK : ESP_ERR_NOT_SUPPORTED;
  free(state);
  if (error == ESP_OK &&
      (out_plan->target != target || rfid_protocol_validate_plan(out_plan) != ESP_OK)) {
    error = ESP_ERR_INVALID_RESPONSE;
  }
  if (error != ESP_OK)
    memset(out_plan, 0, sizeof(*out_plan));
  return error;
}

static bool is_protocol(rfid_protocol_id_t protocol) {
  return (unsigned)protocol < RFID_PROTOCOL_COUNT;
}
static bool accepts(rfid_protocol_id_t selection, rfid_protocol_id_t id) {
  return selection == RFID_PROTOCOL_AUTO || selection == id ||
         (selection == RFID_PROTOCOL_ASK && OPS[id]->info.has_ask) ||
         (selection == RFID_PROTOCOL_PSK && OPS[id]->info.has_psk);
}

static uint64_t field_lsb(const uint8_t *data, size_t start, size_t width) {
  uint64_t value = 0;
  for (size_t i = 0; i < width; i++) {
    if (rfid_bits_get_bit(data, start + i))
      value |= UINT64_C(1) << i;
  }
  return value;
}
static esp_err_t calculate_layout(const rfid_protocol_record_t *record, rfid_layout_t *out_layout) {
  static const uint8_t rates[] = {8, 16, 32, 40, 50, 64, 100, 128};
  rfid_program_plan_t plan;
  esp_err_t error = rfid_protocol_program(record, RFID_PROGRAM_T5577, &plan);
  if (error != ESP_OK)
    return error;
  uint32_t config = plan.t5577.block[0];
  unsigned rate_code = config >> T5577_RATE_SHIFT;
  *out_layout = (rfid_layout_t){
      .t5577_config = config,
      .blocks = plan.t5577.count,
      .divisor = (config & RFID_T5577_X_MODE)
                     ? T5577_EXTENDED_RATE_STEP * ((rate_code & T5577_EXTENDED_RATE_MASK) + 1U)
                     : rates[rate_code & T5577_RATE_MASK],
  };
  error = rfid_protocol_program(record, RFID_PROGRAM_EM4305, &plan);
  if (error == ESP_ERR_NOT_SUPPORTED)
    return ESP_OK;
  if (error != ESP_OK)
    return error;
  config = plan.em4305.word[EM4305_CONFIG_WORD];
  unsigned last = (config >> RFID_EM4305_MAXBLOCK_SHIFT) & NIBBLE_MASK;
  out_layout->em4305_config = config;
  out_layout->words = last - EM4305_CONFIG_WORD + 1U;
  return ESP_OK;
}

static const char *encoding_name(uint32_t configuration) {
  switch (configuration & T5577_MODULATION_MASK) {
    case RFID_T5577_MODULATION_DIRECT:
      return "Direct";
    case RFID_T5577_MODULATION_PSK1:
      return "PSK1";
    case RFID_T5577_MODULATION_PSK2:
      return "PSK2";
    case RFID_T5577_MODULATION_FSK2a:
      return "FSK2a";
    case RFID_T5577_MODULATION_MANCHESTER:
      return "Manchester";
    case RFID_T5577_MODULATION_BIPHASE:
      return "Biphase";
    case RFID_T5577_MODULATION_DIPHASE:
      return "Diphase";
    default:
      return "Unknown";
  }
}

static esp_err_t short_description(const rfid_protocol_record_t *record,
                                   char *out_text,
                                   size_t capacity,
                                   rfid_description_t description) {
  if (out_text == NULL || !capacity)
    return ESP_ERR_INVALID_ARG;
  out_text[0] = '\0';
  if (rfid_protocol_validate(record) != ESP_OK)
    return ESP_ERR_INVALID_ARG;
  int length = describe_format(record, out_text, capacity, description);
  if (length <= 0 || (size_t)length >= capacity || (size_t)length >= RFID_PROTOCOL_BRIEF_SIZE) {
    out_text[0] = '\0';
    return ESP_ERR_INVALID_SIZE;
  }
  return ESP_OK;
}

static uint64_t fdx_a_id(const rfid_protocol_record_t *record) {
  uint64_t id = 0;
  for (uint8_t i = 0; i < record->length; i++) {
    id = (id << BITS_PER_BYTE) | (record->data[i] & FDX_A_VALUE_MASK);
  }
  return id;
}

static int describe_format(const rfid_protocol_record_t *record,
                           char *out_text,
                           size_t size,
                           rfid_description_t description) {
  const uint8_t *data = record->data;
  const char *detail = s_formats[record->protocol].detail;
  if (detail)
    return snprintf(out_text, size, "%s", detail);
  switch (record->protocol) {
    case RFID_PROTOCOL_FDX_A: {
      bool has_error = false;
      for (uint8_t i = 0; i < record->length; i++) {
        has_error |= rfid_bits_test_parity_32(data[i], RFID_PARITY_ODD);
      }
      const char *parity = has_error ? "Invalid" : "OK";
      if (description == RFID_DESCRIPTION_SUMMARY || description == RFID_DESCRIPTION_DISPLAY) {
        return snprintf(out_text,
                        size,
                        "ID %010llX  Odd parity %s",
                        (unsigned long long)fdx_a_id(record),
                        parity);
      }
      return snprintf(out_text, size, "Odd parity  %s", parity);
    }
    case RFID_PROTOCOL_FDX_B:
      return describe_animal(data, out_text, size, description);
    case RFID_PROTOCOL_IO_PROX_XSF:
      return snprintf(out_text, size, "Version  %u", (unsigned)data[1]);
    case RFID_PROTOCOL_HID_GENERIC:
    case RFID_PROTOCOL_AWID:
    case RFID_PROTOCOL_PYRAMID: {
      unsigned bits =
          record->protocol == RFID_PROTOCOL_HID_GENERIC ? hid_format_bits(data) : data[0];
      bool is_known = bits != 0;
      if (record->protocol == RFID_PROTOCOL_AWID)
        is_known = rfid_awid_has_format(bits);
      if (record->protocol == RFID_PROTOCOL_PYRAMID)
        is_known = bits == RFID_PYRAMID_FORMAT_BITS;
      if (!is_known)
        return snprintf(out_text, size, "Format  Unknown");
      return snprintf(out_text, size, "Format  %u bits", bits);
    }
    case RFID_PROTOCOL_IDTECK:
      return snprintf(out_text,
                      size,
                      "IDTECK header  %s",
                      memcmp(data, IDTECK_PREFIX, sizeof(IDTECK_PREFIX) - 1U) == 0 ? "OK"
                                                                                   : "Invalid");
    case RFID_PROTOCOL_INSTA_FOB:
      return snprintf(out_text,
                      size,
                      "Block header  %s",
                      rfid_bits_get_bits_32(data, 0, INSTAFOB_HEADER_BITS) == INSTAFOB_HEADER
                          ? "OK"
                          : "Invalid");
    case RFID_PROTOCOL_NEXWATCH:
      return snprintf(out_text,
                      size,
                      "Mode  %u",
                      (unsigned)rfid_bits_get_bits(data, NEXWATCH_MODE_START, NIBBLE_SIZE));
    case RFID_PROTOCOL_SECURAKEY:
      if (is_rkkth(data))
        return snprintf(out_text, size, "Format  RKKTH");
      return snprintf(out_text, size, "Format  RKKT %s", data[0] ? "32-bit" : "26-bit");
    case RFID_PROTOCOL_NORALSY: {
      unsigned year = rfid_bits_get_bits(data, NORALSY_YEAR_START, BITS_PER_BYTE);
      if ((year & NIBBLE_MASK) > DECIMAL_NIBBLE_MAX || (year >> NIBBLE_SIZE) > DECIMAL_NIBBLE_MAX) {
        return snprintf(out_text, size, "Year  Unknown");
      }
      return snprintf(
          out_text, size, "Year  %s%02X", year > NORALSY_CENTURY_PIVOT ? "19" : "20", year);
    }
    default:
      return 0;
  }
}

static int
describe_animal(const uint8_t *data, char *out_text, size_t size, rfid_description_t description) {
  unsigned code = (unsigned)field_lsb(data, FDX_NATIONAL_BITS, FDX_COUNTRY_BITS);
  const char *country = code < RFID_COUNT_OF(s_country_labels) ? s_country_labels[code] : NULL;
  unsigned sample = (unsigned)field_lsb(data, FDX_TEMP_BIT, BITS_PER_BYTE);
  bool has_extra = rfid_bits_get_bit(data, FDX_EXTRA_FLAG);
  bool is_animal = rfid_bits_get_bit(data, FDX_ANIMAL_FLAG);
  bool show_id = description == RFID_DESCRIPTION_DISPLAY ||
                 (description == RFID_DESCRIPTION_SUMMARY && is_animal);
  char temperature[TEMP_TEXT_SIZE] = "Unavailable";
  bool has_temperature = rfid_bits_test_parity_32(sample, RFID_PARITY_ODD) ==
                             rfid_bits_get_bit(data, FDX_TEMP_PARITY) &&
                         field_lsb(data, FDX_TEMP_RESERVED, FDX_TEMP_RESERVED_BITS) == 0;
  // Momentum interprets the code independently of the data block flag. Mark that case.
  bool is_unmarked = has_temperature && !has_extra && description != RFID_DESCRIPTION_BRIEF;
  if (has_temperature && (has_extra || is_unmarked)) {
    unsigned steps = (FDX_TEMP_BASE_F - FREEZING_F) * FDX_TEMP_STEPS_PER_F + sample;
    unsigned value = (steps * HUNDREDTHS + FDX_TEMP_STEPS_PER_C / 2U) / FDX_TEMP_STEPS_PER_C;
    unsigned fahrenheit =
        FDX_TEMP_BASE_F * HUNDREDTHS + sample * (HUNDREDTHS / FDX_TEMP_STEPS_PER_F);
    snprintf(temperature,
             sizeof(temperature),
             show_id ? "%u.%02uC/%u.%02uF" : "%u.%02u C / %u.%02u F",
             value / HUNDREDTHS,
             value % HUNDREDTHS,
             fahrenheit / HUNDREDTHS,
             fahrenheit % HUNDREDTHS);
  }
  const char *marker = is_unmarked ? "?" : "";
  if (show_id) {
    // Leave room for the marker at the four-digit country limit.
    const char *unknown = is_unmarked ? "N/A" : "No ISO";
    return snprintf(out_text,
                    size,
                    "%03u-%012llu %.*s %s%s",
                    code,
                    (unsigned long long)field_lsb(data, 0, FDX_NATIONAL_BITS),
                    COUNTRY_CODES_LENGTH,
                    country ? country : unknown,
                    temperature,
                    marker);
  }
  if (description != RFID_DESCRIPTION_DETAILS) {
    if (!country)
      return snprintf(out_text, size, "%03u Unknown  %s%s", code, temperature, marker);
    return snprintf(out_text,
                    size,
                    "%03u %.*s  %s%s",
                    code,
                    COUNTRY_CODES_LENGTH,
                    country,
                    temperature,
                    marker);
  }
  return snprintf(out_text,
                  size,
                  "\nCountry  %03u  %s\nID  %03u-%012llu\nAnimal  %s\nExtra data  %s\n%s  %s"
                  "\nVisual digit  %u\nReplacement  %u\nUser info  %02X\nRUDI  %u   RFU  %u",
                  code,
                  country != NULL ? country : "Unknown",
                  code,
                  (unsigned long long)field_lsb(data, 0, FDX_NATIONAL_BITS),
                  is_animal ? "Yes" : "No",
                  has_extra ? "Yes" : "No",
                  is_unmarked ? "Temp code" : "Temp",
                  temperature,
                  (unsigned)field_lsb(data, FDX_VISUAL_BIT, FDX_VISUAL_BITS),
                  (unsigned)field_lsb(data, FDX_REPLACEMENT_BIT, FDX_REPLACEMENT_BITS),
                  (unsigned)field_lsb(data, FDX_USER_BIT, FDX_USER_BITS),
                  (unsigned)rfid_bits_get_bit(data, FDX_RUDI_FLAG),
                  (unsigned)field_lsb(data, FDX_RFU_BIT, FDX_RFU_BITS));
}

static int describe_fields(const rfid_protocol_record_t *record, char *out_text, size_t size) {
  const uint8_t *data = record->data;
  if (record->protocol == RFID_PROTOCOL_FDX_B) {
    return describe_animal(data, out_text, size, RFID_DESCRIPTION_DETAILS);
  }
  char detail[RFID_PROTOCOL_BRIEF_SIZE];
  if (rfid_protocol_brief(record, detail, sizeof(detail)) != ESP_OK)
    return -1;
  switch (record->protocol) {
    case RFID_PROTOCOL_INDALA26:
    case RFID_PROTOCOL_HID_EX_GENERIC:
    case RFID_PROTOCOL_PARADOX: {
      unsigned padding =
          record->protocol == RFID_PROTOCOL_INDALA26 ? INDALA26_PADDING : NIBBLE_SIZE;
      unsigned start = record->length * BITS_PER_BYTE - padding;
      return snprintf(out_text,
                      size,
                      "\n%s\nPadding  %u bits\nZero padding  %s",
                      detail,
                      padding,
                      rfid_bits_get_bits(data, start, padding) ? "Invalid" : "OK");
    }
    case RFID_PROTOCOL_INDALA224:
      return snprintf(out_text,
                      size,
                      "\n%s\nPhase prefix  %s",
                      detail,
                      rfid_bits_get_bits_32(data, 0, INDALA224_PREFIX_BITS) ==
                              INDALA224_PHASE_CHANGE
                          ? "OK"
                          : "Invalid");
    case RFID_PROTOCOL_KERI:
      return snprintf(out_text,
                      size,
                      "\n%s\nStart bit  %s",
                      detail,
                      rfid_bits_get_bit(data, 0) ? "OK" : "Invalid");
    case RFID_PROTOCOL_GPROXII: {
      bool has_header = rfid_bits_get_bits(data, 0, GPROXII_HEADER_BITS) == GPROXII_HEADER;
      rfid_bits_span_t body = {GPROXII_HEADER_BITS, GPROXII_BODY_BITS};
      bool has_markers = rfid_bits_test_parity(data, body, RFID_MARKER_ZERO, GPROXII_MARKER_PERIOD);
      return snprintf(out_text,
                      size,
                      "\n%s\nHeader  %s\nZero markers  %s",
                      detail,
                      has_header ? "OK" : "Invalid",
                      has_markers ? "OK" : "Invalid");
    }
    case RFID_PROTOCOL_FDX_A:
      return snprintf(
          out_text, size, "\nID  %010llX\n%s", (unsigned long long)fdx_a_id(record), detail);
    case RFID_PROTOCOL_IO_PROX_XSF:
      return snprintf(out_text, size, "\n%s\nFrame check  Checksum", detail);
    case RFID_PROTOCOL_PYRAMID:
      return snprintf(out_text, size, "\n%s\nFrame check  CRC-8", detail);
    case RFID_PROTOCOL_HID_GENERIC:
    case RFID_PROTOCOL_AWID: {
      bool is_awid = record->protocol == RFID_PROTOCOL_AWID;
      unsigned padding = is_awid ? AWID_STORED_PADDING : NIBBLE_SIZE;
      unsigned start = record->length * BITS_PER_BYTE - padding;
      return snprintf(out_text,
                      size,
                      "\n%s%s\nZero padding  %s",
                      detail,
                      is_awid ? "\nFrame check  Odd parity" : "",
                      rfid_bits_get_bits(data, start, padding) ? "Invalid" : "OK");
    }
    case RFID_PROTOCOL_NEXWATCH:
      return snprintf(out_text,
                      size,
                      "\n%s\nReserved byte  %s\nParity  %s",
                      detail,
                      data[0] ? "Invalid" : "OK",
                      rfid_nexwatch_has_parity(data + NEXWATCH_PAYLOAD_BYTE) ? "OK" : "Invalid");
    case RFID_PROTOCOL_NORALSY: {
      rfid_noralsy_checks_t checks = rfid_noralsy_check(data);
      return snprintf(out_text,
                      size,
                      "\n%s\nHeader  %s\nBody XOR  %s\nFrame XOR  %s",
                      detail,
                      checks.has_header ? "OK" : "Invalid",
                      checks.has_body_checksum ? "OK" : "Invalid",
                      checks.has_frame_checksum ? "OK" : "Invalid");
    }
    default:
      return snprintf(out_text, size, "\n%s", detail);
  }
}

static unsigned hid_format_bits(const uint8_t *data) {
  for (unsigned bit = 0; bit < HID_PROX_SHORT_HEADER; bit++) {
    if (rfid_bits_get_bit(data, bit))
      return HID_PROX_BITS - bit - 1U;
  }
  if (!rfid_bits_get_bit(data, HID_PROX_SHORT_HEADER))
    return HID_PROX_FIXED_BITS;
  for (unsigned bit = HID_PROX_SHORT_HEADER + 1U; bit < HID_PROX_BITS - HID_PROX_MIN_BITS; bit++) {
    if (rfid_bits_get_bit(data, bit))
      return HID_PROX_BITS - bit - 1U;
  }
  return 0;
}

static bool is_rkkth(const uint8_t *data) {
  return rfid_bits_get_bits_16(data, 0, SECURAKEY_PREFIX_BITS) == 0;
}

static size_t aligned_size(size_t bytes) {
  return (bytes + CONTEXT_ALIGNMENT - 1U) & ~(CONTEXT_ALIGNMENT - 1U);
}
static void *create_encoder(const rfid_protocol_record_t *record, bool snapshot) {
  const rfid_protocol_ops_t *ops = OPS[record->protocol];
  size_t bytes = aligned_size(ops->state_size) * (snapshot ? 2U : 1U);
  void *state = heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (state == NULL) {
    ESP_LOGE(TAG, "Encoder state allocation failed");
    return NULL;
  }
  ops->initialize(state);
  memcpy(ops->data(state), record->data, record->length);
  return state;
}
