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

#include "subghz_codec.h"

#define BYTE_BITS 8U

static const char *TAG __attribute__((unused)) = "SUBGHZ_FRAME";

static void store_word(uint8_t *bytes, uint64_t word);

esp_err_t subghz_frame_write_key(const subghz_frame_t *frame,
                                 subghz_fields_t *fields,
                                 const uint8_t *key,
                                 size_t key_size) {
  uint32_t bits = frame->data_count_bit;
  if (!subghz_fields_write_string(fields, "Protocol", frame->protocol_name) ||
      !subghz_fields_write_uint32(fields, "Bit", &bits, 1) ||
      !subghz_fields_write_hex(fields, "Key", key, key_size))
    return ESP_ERR_INVALID_SIZE;
  return ESP_OK;
}

esp_err_t subghz_frame_write(subghz_frame_t *frame, subghz_fields_t *fields) {
  uint8_t key[sizeof(frame->data)];
  store_word(key, frame->data);
  return subghz_frame_write_key(frame, fields, key, sizeof(key));
}

esp_err_t subghz_frame_read_key(subghz_frame_t *frame,
                                subghz_fields_t *fields,
                                uint8_t *key,
                                size_t key_size) {
  uint32_t bits;
  if (!subghz_fields_rewind(fields) || !subghz_fields_read_uint32(fields, "Bit", &bits, 1) ||
      bits > UINT16_MAX)
    return ESP_ERR_INVALID_ARG;
  frame->data_count_bit = (uint16_t)bits;
  if (!subghz_fields_read_hex(fields, "Key", key, key_size))
    return ESP_ERR_INVALID_ARG;
  frame->data = 0;
  return ESP_OK;
}

esp_err_t subghz_frame_read(subghz_frame_t *frame, subghz_fields_t *fields) {
  uint8_t key[sizeof(frame->data)];
  esp_err_t error = subghz_frame_read_key(frame, fields, key, sizeof(key));
  if (error != ESP_OK)
    return error;
  for (size_t i = 0; i < sizeof(key); ++i)
    frame->data = (frame->data << BYTE_BITS) | key[i];
  return ESP_OK;
}

esp_err_t subghz_frame_read_bits(subghz_frame_t *frame, subghz_fields_t *fields, uint16_t bits) {
  esp_err_t error = subghz_frame_read(frame, fields);
  return error == ESP_OK && frame->data_count_bit == bits ? ESP_OK : ESP_ERR_INVALID_ARG;
}

esp_err_t subghz_frame_save(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *state = context;
  return subghz_frame_write(&state->frame, fields);
}

esp_err_t subghz_frame_save_te(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *state = context;
  esp_err_t error = subghz_frame_save(context, fields);
  if (error == ESP_OK && !subghz_fields_write_uint32(fields, "TE", &state->te, 1))
    return ESP_ERR_INVALID_SIZE;
  return error;
}

esp_err_t subghz_frame_load_te(void *context, subghz_fields_t *fields, uint16_t bits) {
  subghz_codec_state_t *state = context;
  esp_err_t error = subghz_frame_read_bits(&state->frame, fields, bits);
  if (error != ESP_OK)
    return error;
  if (!subghz_fields_rewind(fields) || !subghz_fields_read_uint32(fields, "TE", &state->te, 1))
    return ESP_ERR_INVALID_ARG;
  return ESP_OK;
}

esp_err_t subghz_frame_save_pair(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *state = context;
  return subghz_frame_append_data(subghz_frame_save(context, fields), &state->frame, fields);
}

esp_err_t
subghz_frame_append_data(esp_err_t status, subghz_frame_t *frame, subghz_fields_t *fields) {
  if (status != ESP_OK)
    return status;
  uint8_t bytes[sizeof(frame->data_2)];
  store_word(bytes, frame->data_2);
  return subghz_fields_update_hex(fields, "Data", bytes, sizeof(bytes)) ? ESP_OK
                                                                        : ESP_ERR_INVALID_SIZE;
}

esp_err_t subghz_frame_prepare(void *context,
                               subghz_fields_t *fields,
                               uint16_t bits,
                               subghz_build_cb_t build) {
  subghz_codec_state_t *state = context;
  esp_err_t error = subghz_frame_read_bits(&state->frame, fields, bits);
  if (error != ESP_OK)
    return error;
  subghz_fields_read_uint32(fields, "Repeat", &state->tx.repeat, 1);
  state->tx.is_running = build(context);
  return state->tx.is_running ? ESP_OK : ESP_ERR_INVALID_ARG;
}

static void store_word(uint8_t *bytes, uint64_t word) {
  for (size_t i = 0; i < sizeof(word); ++i) {
    bytes[sizeof(word) - i - 1] = (uint8_t)word;
    word >>= BYTE_BITS;
  }
}
