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

// Protocol logic adapted from RogueMaster / Flipper Zero contributors (GPLv3).
// Upstream 4670a4cbe84a, lib/subghz/protocols/bin_raw.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_BIN_RAW";

#define BIN_RAW_BUF_RAW_SIZE  2048
#define BIN_RAW_BUF_DATA_SIZE 512

#define BIN_RAW_THRESHOLD_RSSI     -85.0f
#define BIN_RAW_DELTA_RSSI         7.0f
#define BIN_RAW_SEARCH_CLASSES     20
#define BIN_RAW_TE_MIN_COUNT       40
#define BIN_RAW_BUF_MIN_DATA_COUNT 128
#define BIN_RAW_MAX_MARKUP_COUNT   20

// Allocate capture buffers only when BinRAW is used. RM keeps its existing
// BIN_RAW_BUF_RAW_SIZE; allow for both buffers plus the upstream allocator slack.
#define BIN_RAW_BUF_MIN_FREE_BLOCK \
  (BIN_RAW_BUF_RAW_SIZE * (sizeof(int32_t) + sizeof(uint8_t)) + 256U)

// #define BIN_RAW_DEBUG

static const subghz_timing_t TIMING = {
    .te_short = 30,
    .te_long = 65000,
    .te_delta = 0,
    .frame_bits = 0,
};

typedef enum {
  BIN_RAW_RESET = 0,
  BIN_RAW_WRITE,
  BIN_RAW_BUF_FULL,
  BIN_RAW_NO_PARSE,
} subghz_bin_raw_decoder_step_t;

typedef enum {
  BIN_RAW_TYPE_UNKNOWN = 0,
  BIN_RAW_TYPE_NO_GAP,
  BIN_RAW_TYPE_GAP,
  BIN_RAW_TYPE_GAP_RECURRING,
  BIN_RAW_TYPE_GAP_ROLLING,
  BIN_RAW_TYPE_GAP_UNKNOWN,
} subghz_bin_raw_type_t;

struct BinRAW_Markup {
  uint16_t byte_bias;
  uint16_t bit_count;
};
typedef struct BinRAW_Markup BinRAW_Markup;

typedef struct {
  subghz_codec_state_t state;
  int32_t *data_raw;
  uint8_t *data;
  BinRAW_Markup data_markup[BIN_RAW_MAX_MARKUP_COUNT];
  size_t data_raw_ind;

  float adaptive_threshold_rssi;
} subghz_bin_raw_rx_t;

typedef struct {
  subghz_codec_state_t state;
  uint8_t *data;
  BinRAW_Markup data_markup[BIN_RAW_MAX_MARKUP_COUNT];
} subghz_bin_raw_tx_t;

static uint16_t get_full_byte(uint16_t bit_count) {
  if (bit_count & 0x7) {
    return (bit_count >> 3) + 1;
  } else {
    return bit_count >> 3;
  }
}

static bool build_waveform(subghz_bin_raw_tx_t *instance) {
  // we glue all the pieces of the package into 1 long sequence with left alignment,
  // in the uploaded data we have right alignment.

  uint16_t i = 0;
  uint16_t ind = 0;

  while ((i < BIN_RAW_MAX_MARKUP_COUNT) && (instance->data_markup[i].bit_count != 0)) {
    uint8_t bit_bias =
        get_full_byte(instance->data_markup[i].bit_count) * 8 - instance->data_markup[i].bit_count;

    for (uint16_t y = instance->data_markup[i].byte_bias * 8;
         y < instance->data_markup[i].byte_bias * 8 +
                 get_full_byte(instance->data_markup[i].bit_count) * 8 - bit_bias;
         y++) {
      subghz_bits_set_bit_array(subghz_bits_get_bit_array(instance->data, y + bit_bias),
                                instance->data,
                                ind++,
                                BIN_RAW_BUF_DATA_SIZE);
    }
    i++;
  }

  instance->state.tx.size_upload =
      subghz_bits_pack(instance->data, ind, &instance->state.tx, instance->state.te);

  return true;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_bin_raw_tx_t *instance = context;

  esp_err_t res = ESP_ERR_INVALID_ARG;
  uint32_t temp_data = 0;

  do {
    if (!subghz_fields_rewind(fields)) {
      res = ESP_ERR_INVALID_ARG;
      break;
    }
    if (!subghz_fields_read_uint32(fields, "Bit", (uint32_t *)&temp_data, 1)) {
      res = ESP_ERR_INVALID_ARG;
      break;
    }

    instance->state.frame.data_count_bit = (uint16_t)temp_data;

    if (!subghz_fields_read_uint32(fields, "TE", &instance->state.te, 1)) {
      res = ESP_ERR_INVALID_ARG;
      break;
    }

    temp_data = 0;
    uint16_t ind = 0;
    uint16_t byte_bias = 0;
    uint16_t byte_count = 0;
    memset(instance->data_markup, 0x00, BIN_RAW_MAX_MARKUP_COUNT * sizeof(BinRAW_Markup));
    while (subghz_fields_read_uint32(fields, "Bit_RAW", (uint32_t *)&temp_data, 1)) {
      if (ind >= BIN_RAW_MAX_MARKUP_COUNT) {
        res = ESP_ERR_INVALID_ARG;
        break;
      }
      byte_count += get_full_byte(temp_data);
      if (byte_count > BIN_RAW_BUF_DATA_SIZE) {
        res = ESP_ERR_INVALID_ARG;
        break;
      }

      instance->data_markup[ind].bit_count = temp_data;
      instance->data_markup[ind].byte_bias = byte_bias;
      byte_bias += get_full_byte(temp_data);

      if (!subghz_fields_read_hex(fields,
                                  "Data_RAW",
                                  instance->data + instance->data_markup[ind].byte_bias,
                                  get_full_byte(temp_data))) {
        instance->data_markup[ind].bit_count = 0;

        res = ESP_ERR_INVALID_ARG;
        break;
      }
      ind++;
    }

    if (!subghz_fields_rewind(fields)) {
      res = ESP_ERR_INVALID_ARG;
      break;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->state.tx.repeat, 1);

    if (!build_waveform(instance)) {
      res = ESP_ERR_INVALID_ARG;
      break;
    }

    instance->state.tx.is_running = true;

    res = ESP_OK;
  } while (0);

  return res;
}

static void reset(void *context) {
  subghz_bin_raw_rx_t *instance = context;

  instance->state.rx.parser_step = BIN_RAW_NO_PARSE;
  instance->data_raw_ind = 0;
}

static bool rx_buffers(subghz_bin_raw_rx_t *instance) {
  if (instance->data_raw != NULL)
    return true;
  if (subghz_workspace_available() < BIN_RAW_BUF_MIN_FREE_BLOCK) {
    return false;
  }
  instance->data_raw = subghz_workspace_alloc(BIN_RAW_BUF_RAW_SIZE * sizeof(int32_t));
  instance->data = subghz_workspace_alloc(BIN_RAW_BUF_RAW_SIZE * sizeof(uint8_t));
  return true;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_bin_raw_rx_t *instance = context;

  if ((instance->state.rx.parser_step == BIN_RAW_WRITE) && (instance->data_raw != NULL)) {
    if (instance->data_raw_ind == BIN_RAW_BUF_RAW_SIZE) {
      instance->state.rx.parser_step = BIN_RAW_BUF_FULL;
    } else {
      instance->data_raw[instance->data_raw_ind++] = (level ? duration : -duration);
    }
  }
}

static bool check_remote_controller(subghz_bin_raw_rx_t *instance) {
  struct {
    float data;
    uint16_t count;
  } classes[BIN_RAW_SEARCH_CLASSES];

  size_t ind = 0;

  memset(classes, 0x00, sizeof(classes));

  uint16_t data_markup_ind = 0;
  memset(instance->data_markup, 0x00, BIN_RAW_MAX_MARKUP_COUNT * sizeof(BinRAW_Markup));

  if (instance->data_raw_ind < 512) {
    ind = instance->data_raw_ind - 100; // there is usually garbage at the end of the record, we
                                        // exclude it from the classification
  } else {
    ind = 512;
  }

  // sort the durations to find the shortest correlated interval
  for (size_t i = 0; i < ind; i++) {
    for (size_t k = 0; k < BIN_RAW_SEARCH_CLASSES; k++) {
      if (classes[k].count == 0) {
        classes[k].data = (float)(abs(instance->data_raw[i]));
        classes[k].count++;
        break;
      } else if (DURATION_DIFF((float)(abs(instance->data_raw[i])), (classes[k].data)) <
                 (classes[k].data / 4)) { // if the test value does not differ by more than 25%
        classes[k].data += ((float)(abs(instance->data_raw[i])) - classes[k].data) *
                           0.05f; // running average k=0.05
        classes[k].count++;
        break;
      }
    }
  }

  // if (classes[BIN_RAW_SEARCH_CLASSES - 1].count != 0) {
  //     //filling the classifier, it means that they received an unclean signal
  //     return false;
  // }

  // looking for the minimum te with an occurrence greater than BIN_RAW_TE_MIN_COUNT
  instance->state.te = TIMING.te_long * 2;

  bool te_ok = false;
  uint16_t gap_ind = 0;
  uint16_t gap_delta = 0;
  uint32_t gap = 0;
  int data_temp = 0;
  subghz_bin_raw_type_t bin_raw_type = BIN_RAW_TYPE_UNKNOWN;

  // sort by number of occurrences
  bool swap = true;
  while (swap) { //-V1044
    swap = false;
    for (size_t i = 1; i < BIN_RAW_SEARCH_CLASSES; i++) {
      if (classes[i].count > classes[i - 1].count) {
        uint32_t data = classes[i - 1].data;
        uint32_t count = classes[i - 1].count;
        classes[i - 1].data = classes[i].data;
        classes[i - 1].count = classes[i].count;
        classes[i].data = data;
        classes[i].count = count;
        swap = true;
      }
    }
  }

  if ((classes[0].count > BIN_RAW_TE_MIN_COUNT) && (classes[1].count == 0)) {
    // adopted only the preamble
    instance->state.te = (uint32_t)classes[0].data;
    te_ok = true;
    gap = 0; // gap no
  } else {
    // take the 2 most common durations
    // check that there are enough
    if ((classes[0].count < BIN_RAW_TE_MIN_COUNT) ||
        (classes[1].count < (BIN_RAW_TE_MIN_COUNT >> 1)))
      return false;
    // arrange the first 2 date values in ascending order
    if (classes[0].data > classes[1].data) {
      uint32_t data = classes[1].data;
      classes[0].data = classes[1].data;
      classes[1].data = data;
    }

    // determine the value to be corrected
    for (uint8_t k = 1; k < 5; k++) {
      float delta = (classes[1].data / (classes[0].data / k));

      delta -= (uint32_t)delta;

      if ((delta < 0.20f) || (delta > 0.80f)) {
        instance->state.te = (uint32_t)classes[0].data / k;

        te_ok = true; // found a correlated duration
        break;
      }
    }
    if (!te_ok) {
      // did not find the minimum TE satisfying the condition
      return false;
    }

    // looking for a gap
    for (size_t k = 2; k < BIN_RAW_SEARCH_CLASSES; k++) {
      if ((classes[k].count > 2) && (classes[k].data > gap)) {
        gap = (uint32_t)classes[k].data;
        gap_delta = gap / 5; // calculate 20% deviation from ideal value
      }
    }

    if ((gap / instance->state.te) <
        10) {  // make an assumption, the longest gap should be more than 10 TE
      gap = 0; // check that our signal has a gap greater than 10*TE
      bin_raw_type = BIN_RAW_TYPE_NO_GAP;
    } else {
      bin_raw_type = BIN_RAW_TYPE_GAP;
      // looking for the last occurrence of gap
      ind = instance->data_raw_ind - 1;
      while ((ind > 0) && (DURATION_DIFF(abs(instance->data_raw[ind]), (int32_t)gap) > gap_delta)) {
        ind--;
      }
      gap_ind = ind;
    }
  }

  // if we consider that there is a gap, then we divide the signal with respect to this gap
  // processing input data from the end
  if (bin_raw_type == BIN_RAW_TYPE_GAP) {
    ind = (BIN_RAW_BUF_DATA_SIZE * 8);
    uint16_t bit_count = 0;
    do {
      gap_ind--;
      data_temp = (int)(roundf((float)(instance->data_raw[gap_ind]) / instance->state.te));

      if (data_temp == 0)
        bit_count++; // there is noise in the package
      for (size_t i = 0; i < (size_t)abs(data_temp); i++) {
        bit_count++;
        if (ind) {
          ind--;
        } else {
          break;
        }
        if (data_temp > 0) {
          subghz_bits_set_bit_array(true, instance->data, ind, BIN_RAW_BUF_DATA_SIZE);
        } else {
          subghz_bits_set_bit_array(false, instance->data, ind, BIN_RAW_BUF_DATA_SIZE);
        }
      }
      // split into full bytes if gap is caught
      if (DURATION_DIFF(abs(instance->data_raw[gap_ind]), (int32_t)gap) < gap_delta) {
        instance->data_markup[data_markup_ind].byte_bias = ind >> 3;
        instance->data_markup[data_markup_ind++].bit_count = bit_count;
        bit_count = 0;

        if (data_markup_ind == BIN_RAW_MAX_MARKUP_COUNT)
          break;
        ind &= 0xFFFFFFF8; // jump to the pre whole byte //-V784
      }
    } while (gap_ind != 0);
    if ((data_markup_ind != BIN_RAW_MAX_MARKUP_COUNT) && (ind != 0)) {
      instance->data_markup[data_markup_ind].byte_bias = ind >> 3;
      instance->data_markup[data_markup_ind++].bit_count = bit_count;
    }

    // reset the classifier and classify the received data
    memset(classes, 0x00, sizeof(classes));

    for (size_t i = 0; i < data_markup_ind; i++) {
      for (size_t k = 0; k < BIN_RAW_SEARCH_CLASSES; k++) {
        if (classes[k].count == 0) {
          classes[k].data = instance->data_markup[i].bit_count;
          classes[k].count++;
          break;
        } else if (instance->data_markup[i].bit_count == (uint16_t)classes[k].data) {
          classes[k].count++;
          break;
        }
      }
    }

    // choose the value with the maximum repetition
    data_temp = 0;
    for (size_t i = 0; i < BIN_RAW_SEARCH_CLASSES; i++) {
      if ((classes[i].count > 1) && (data_temp < classes[i].count))
        data_temp = (int)classes[i].data;
    }

    // if (data_markup_ind == 0) return false;

    // if (data_temp == 0) data_temp = (int)classes[0].data;

    if (data_temp != 0) {
      // check that data in transmission is repeated every packet
      for (uint16_t i = 0; i < data_markup_ind - 1; i++) {
        if ((instance->data_markup[i].bit_count == data_temp) &&
            (instance->data_markup[i + 1].bit_count == data_temp)) {
          // if the number of bits in adjacent parcels is the same, compare the data

          uint16_t byte_count = get_full_byte(instance->data_markup[i].bit_count);
          if (memcmp(instance->data + instance->data_markup[i].byte_bias,
                     instance->data + instance->data_markup[i + 1].byte_bias,
                     byte_count - 1) == 0) {
            // place in 1 element the offset to valid data
            instance->data_markup[0].bit_count = instance->data_markup[i].bit_count;
            instance->data_markup[0].byte_bias = instance->data_markup[i].byte_bias;
            // markup end sign
            instance->data_markup[1].bit_count = 0;
            instance->data_markup[1].byte_bias = 0;

            bin_raw_type = BIN_RAW_TYPE_GAP_RECURRING;
            i = data_markup_ind;
            break;
          }
        }
      }
    }

    if (bin_raw_type == BIN_RAW_TYPE_GAP) {
      // check that retry occurs every n packets
      for (uint16_t i = 0; i < data_markup_ind - 2; i++) {
        uint16_t byte_count = get_full_byte(instance->data_markup[i].bit_count);
        for (uint16_t y = i + 1; y < data_markup_ind - 1; y++) {
          if (byte_count ==
              get_full_byte(instance->data_markup[y].bit_count)) { // if the length in bytes matches

            if ((memcmp(instance->data + instance->data_markup[i].byte_bias,
                        instance->data + instance->data_markup[y].byte_bias,
                        byte_count - 1) == 0) &&
                (memcmp(instance->data + instance->data_markup[i + 1].byte_bias,
                        instance->data + instance->data_markup[y + 1].byte_bias,
                        byte_count - 1) == 0)) {
              uint8_t index = 0;

              BinRAW_Markup markup_temp[BIN_RAW_MAX_MARKUP_COUNT];
              memcpy(markup_temp,
                     instance->data_markup,
                     BIN_RAW_MAX_MARKUP_COUNT * sizeof(BinRAW_Markup));
              memset(instance->data_markup, 0x00, BIN_RAW_MAX_MARKUP_COUNT * sizeof(BinRAW_Markup));

              for (index = i; index < y; index++) {
                instance->data_markup[index - i].bit_count = markup_temp[y - index - 1].bit_count;
                instance->data_markup[index - i].byte_bias = markup_temp[y - index - 1].byte_bias;
              }

              bin_raw_type = BIN_RAW_TYPE_GAP_ROLLING;
              i = data_markup_ind;
              break;
            }
          }
        }
      }
    }
    if (bin_raw_type == BIN_RAW_TYPE_GAP) {
      if (data_temp != 0) { // there are sequences with the same number of bits

        BinRAW_Markup markup_temp[BIN_RAW_MAX_MARKUP_COUNT];
        memcpy(
            markup_temp, instance->data_markup, BIN_RAW_MAX_MARKUP_COUNT * sizeof(BinRAW_Markup));
        memset(instance->data_markup, 0x00, BIN_RAW_MAX_MARKUP_COUNT * sizeof(BinRAW_Markup));
        uint16_t byte_count = get_full_byte(data_temp);
        uint16_t index = 0;
        uint16_t it = BIN_RAW_MAX_MARKUP_COUNT;
        do {
          it--;
          if (get_full_byte(markup_temp[it].bit_count) == byte_count) {
            instance->data_markup[index].bit_count = markup_temp[it].bit_count;
            instance->data_markup[index].byte_bias = markup_temp[it].byte_bias;
            index++;
            bin_raw_type = BIN_RAW_TYPE_GAP_UNKNOWN;
          }
        } while (it != 0);
      }
    }

    if (bin_raw_type != BIN_RAW_TYPE_GAP)
      return true;
    else
      return false;
  } else {
    // if bin_raw_type == BIN_RAW_TYPE_GAP

    ind = 0;
    for (size_t i = 0; i < instance->data_raw_ind; i++) {
      int data_temp = (int)(roundf((float)(instance->data_raw[i]) / instance->state.te));
      if (data_temp == 0)
        break; // found an interval 2 times shorter than TE, this is noise

      for (size_t k = 0; k < (size_t)abs(data_temp); k++) {
        if (data_temp > 0) {
          subghz_bits_set_bit_array(true, instance->data, ind++, BIN_RAW_BUF_DATA_SIZE);
        } else {
          subghz_bits_set_bit_array(false, instance->data, ind++, BIN_RAW_BUF_DATA_SIZE);
        }
        if (ind == BIN_RAW_BUF_DATA_SIZE * 8) {
          i = instance->data_raw_ind;
          break;
        }
      }
    }

    if (ind != 0) {
      bin_raw_type = BIN_RAW_TYPE_NO_GAP;
      // right alignment
      uint8_t bit_bias = (get_full_byte(ind) << 3) - ind;

      // checking that the received sequence contains useful data
      bool data_check = false;
      for (size_t i = 0; i < get_full_byte(ind); i++) {
        if (instance->data[i] != 0) {
          data_check = true;
          break;
        }
      }

      if (data_check) {
        for (size_t i = get_full_byte(ind) - 1; i > 0; i--) {
          instance->data[i] =
              (instance->data[i - 1] << (8 - bit_bias)) | (instance->data[i] >> bit_bias);
        }
        instance->data[0] = (instance->data[0] >> bit_bias);

        instance->data_markup[0].bit_count = ind;
        instance->data_markup[0].byte_bias = 0;

        return true;
      } else {
        return false;
      }
    } else {
      return false;
    }
  }
  return false;
}

static void burst(void *context, float rssi) {
  subghz_bin_raw_rx_t *instance = context;

  switch (instance->state.rx.parser_step) {
    case BIN_RAW_RESET:

      if (rssi > (instance->adaptive_threshold_rssi + BIN_RAW_DELTA_RSSI)) {
        if (!rx_buffers(instance))
          break;
        instance->data_raw_ind = 0;
        memset(instance->data_raw, 0x00, BIN_RAW_BUF_RAW_SIZE * sizeof(int32_t));
        memset(instance->data, 0x00, BIN_RAW_BUF_RAW_SIZE * sizeof(uint8_t));
        instance->state.rx.parser_step = BIN_RAW_WRITE;
      } else {
        // adaptive noise level adjustment
        instance->adaptive_threshold_rssi += (rssi - instance->adaptive_threshold_rssi) * 0.2f;
      }
      break;

    case BIN_RAW_BUF_FULL:
    case BIN_RAW_WRITE:

      if (rssi < instance->adaptive_threshold_rssi + BIN_RAW_DELTA_RSSI) {
        instance->state.rx.parser_step = BIN_RAW_RESET;
        instance->state.frame.data_count_bit = 0;
        if (instance->data_raw_ind >= BIN_RAW_BUF_MIN_DATA_COUNT) {
          if (check_remote_controller(instance)) {
            uint16_t i = 0;
            while ((i < BIN_RAW_MAX_MARKUP_COUNT) && (instance->data_markup[i].bit_count != 0)) {
              instance->state.frame.data_count_bit += instance->data_markup[i].bit_count;

              i++;
            }

            subghz_codec_emit(&instance->state);
          }
        }
      }
      break;

    default:
      // if instance->state.rx.parser_step == BIN_RAW_NO_PARSE or others, restore the initial state
      if (rssi < instance->adaptive_threshold_rssi + BIN_RAW_DELTA_RSSI) {
        instance->state.rx.parser_step = BIN_RAW_RESET;
      }
      break;
  }
}

static esp_err_t save(void *context, subghz_fields_t *fields) {
  subghz_bin_raw_rx_t *instance = context;
  if (instance->data == NULL)
    return ESP_ERR_INVALID_ARG;

  esp_err_t res =
      subghz_fields_write_string(fields, "Protocol", instance->state.frame.protocol_name)
          ? ESP_OK
          : ESP_ERR_INVALID_SIZE;
  if (res != ESP_OK)
    return res;
  res = ESP_ERR_INVALID_ARG;
  do {
    uint32_t temp = instance->state.frame.data_count_bit;
    if (!subghz_fields_write_uint32(fields, "Bit", &temp, 1)) {
      res = ESP_ERR_INVALID_ARG;
      break;
    }

    if (!subghz_fields_write_uint32(fields, "TE", &instance->state.te, 1)) {
      res = ESP_ERR_INVALID_ARG;
      break;
    }

    uint16_t i = 0;
    while ((i < BIN_RAW_MAX_MARKUP_COUNT) && (instance->data_markup[i].bit_count != 0)) {
      temp = instance->data_markup[i].bit_count;
      if (!subghz_fields_write_uint32(fields, "Bit_RAW", &temp, 1)) {
        res = ESP_ERR_INVALID_ARG;
        break;
      }
      if (!subghz_fields_write_hex(fields,
                                   "Data_RAW",
                                   instance->data + instance->data_markup[i].byte_bias,
                                   get_full_byte(instance->data_markup[i].bit_count))) {
        res = ESP_ERR_INVALID_ARG;
        break;
      }
      i++;
    }

    res = ESP_OK;
  } while (false);
  return res;
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_bin_raw_rx_t *instance = context;

  esp_err_t res = ESP_ERR_INVALID_ARG;
  uint32_t temp_data = 0;

  if (!rx_buffers(instance)) {
    return ESP_ERR_INVALID_ARG;
  }

  do {
    if (!subghz_fields_rewind(fields)) {
      res = ESP_ERR_INVALID_ARG;
      break;
    }
    if (!subghz_fields_read_uint32(fields, "Bit", (uint32_t *)&temp_data, 1)) {
      res = ESP_ERR_INVALID_ARG;
      break;
    }

    instance->state.frame.data_count_bit = (uint16_t)temp_data;

    if (!subghz_fields_read_uint32(fields, "TE", &instance->state.te, 1)) {
      res = ESP_ERR_INVALID_ARG;
      break;
    }

    temp_data = 0;
    uint16_t ind = 0;
    uint16_t byte_bias = 0;
    uint16_t byte_count = 0;
    memset(instance->data_markup, 0x00, BIN_RAW_MAX_MARKUP_COUNT * sizeof(BinRAW_Markup));
    while (subghz_fields_read_uint32(fields, "Bit_RAW", (uint32_t *)&temp_data, 1)) {
      if (ind >= BIN_RAW_MAX_MARKUP_COUNT) {
        res = ESP_ERR_INVALID_ARG;
        break;
      }
      byte_count += get_full_byte(temp_data);
      if (byte_count > BIN_RAW_BUF_DATA_SIZE) {
        res = ESP_ERR_INVALID_ARG;
        break;
      }

      instance->data_markup[ind].bit_count = temp_data;
      instance->data_markup[ind].byte_bias = byte_bias;
      byte_bias += get_full_byte(temp_data);

      if (!subghz_fields_read_hex(fields,
                                  "Data_RAW",
                                  instance->data + instance->data_markup[ind].byte_bias,
                                  get_full_byte(temp_data))) {
        instance->data_markup[ind].bit_count = 0;

        res = ESP_ERR_INVALID_ARG;
        break;
      }
      ind++;
    }

    res = ESP_OK;
  } while (0);

  return res;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_bin_raw_rx_t *instance = context;
  if (instance->data == NULL)
    return;
  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit);

  uint16_t byte_count = get_full_byte(instance->state.frame.data_count_bit);
  for (size_t i = 0; (byte_count < 36 ? i < byte_count : i < 36); i++) {
    subghz_text_cat_printf(output, "%02X", instance->data[i]);
  }

  subghz_text_cat_printf(output, "\r\nTe:%luus\r\n", instance->state.te);
}

static void init_rx(void *context, subghz_keys_t *keys) {
  (void)keys;
  subghz_bin_raw_rx_t *instance = context;
  instance->adaptive_threshold_rssi = BIN_RAW_THRESHOLD_RSSI;
}

static void init_tx(void *context, subghz_keys_t *keys) {
  (void)keys;
  subghz_bin_raw_tx_t *instance = context;
  instance->data = subghz_workspace_alloc(instance->state.tx.size_upload * sizeof(uint8_t));
}

const subghz_codec_ops_t g_subghz_bin_raw = {
    .decoder_size = sizeof(subghz_bin_raw_rx_t),
    .init_rx = init_rx,
    .encoder_size = sizeof(subghz_bin_raw_tx_t),
    .capacity = BIN_RAW_BUF_DATA_SIZE * 5,
    .repeat = 3,
    .init_tx = init_tx,
    .reset = reset,
    .feed = feed,
    .save = save,
    .load = load,
    .describe = describe,
    .burst = burst,
    .prepare = prepare,
};
