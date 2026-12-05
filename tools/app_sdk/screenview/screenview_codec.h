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

#ifndef SCREENVIEW_CODEC_H
#define SCREENVIEW_CODEC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SCREENVIEW_VERSION 1U
#define SCREENVIEW_CATEGORY 0x7DU
#define SCREENVIEW_OP_INFO 0U
#define SCREENVIEW_OP_BEGIN 1U
#define SCREENVIEW_OP_TILE 2U
#define SCREENVIEW_OP_COMMIT 3U
#define SCREENVIEW_OP_ABORT 4U
#define SCREENVIEW_REPLY_BYTES 28U
#define SCREENVIEW_SMALL_WIDTH 160U
#define SCREENVIEW_SMALL_HEIGHT 96U
#define SCREENVIEW_LARGE_WIDTH 320U
#define SCREENVIEW_LARGE_HEIGHT 192U
#define SCREENVIEW_MAX_PIXELS (SCREENVIEW_LARGE_WIDTH * SCREENVIEW_LARGE_HEIGHT)
#define SCREENVIEW_TILE_WIDTH 32U
#define SCREENVIEW_TILE_HEIGHT 16U
#define SCREENVIEW_TILE_PIXELS (SCREENVIEW_TILE_WIDTH * SCREENVIEW_TILE_HEIGHT)
#define SCREENVIEW_TOKEN_BYTES 4U
#define SCREENVIEW_BEGIN_BYTES 16U
#define SCREENVIEW_TILE_HEADER_BYTES 20U
#define SCREENVIEW_COMMIT_BYTES 12U
#define SCREENVIEW_ABORT_BYTES 8U
#define SCREENVIEW_CRC_POLY 0xEDB88320UL
#define SCREENVIEW_OK 0U
#define SCREENVIEW_INVALID_ARG 4U
#define SCREENVIEW_BUSY 1U
#define SCREENVIEW_FRAME_EXPIRY_TICKS 250U

typedef struct {
  uint8_t *committed, *candidate;
  uint32_t committed_id, assembling_id, rendered_id, revision, activity;
  uint16_t width, height, candidate_width, candidate_height;
  int16_t pan_x, pan_y;
  uint8_t zoom_index;
  bool is_paused;
} screenview_receiver_t;

static inline uint16_t screenview_read16(const uint8_t *bytes) {
  return (uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8);
}
static inline uint32_t screenview_read32(const uint8_t *bytes) {
  return (uint32_t)screenview_read16(bytes) | ((uint32_t)screenview_read16(bytes + 2) << 16);
}
static inline void screenview_write16(uint8_t *bytes, uint16_t value) {
  bytes[0] = (uint8_t)value;
  bytes[1] = (uint8_t)(value >> 8);
}
static inline void screenview_write32(uint8_t *bytes, uint32_t value) {
  screenview_write16(bytes, (uint16_t)value);
  screenview_write16(bytes + 2, (uint16_t)(value >> 16));
}
static inline void screenview_copy(void *destination, const void *source, size_t count) {
  uint8_t *out = destination;
  const uint8_t *in = source;
  for (size_t i = 0; i < count; i++) out[i] = in[i];
}
static inline void screenview_zero(void *destination, size_t count) {
  uint8_t *out = destination;
  for (size_t i = 0; i < count; i++) out[i] = 0;
}
static inline uint32_t screenview_crc32(const uint8_t *bytes, size_t count) {
  uint32_t crc = UINT32_MAX;
  for (size_t i = 0; i < count; i++) {
    crc ^= bytes[i];
    for (unsigned bit = 0; bit < 8U; bit++)
      crc = (crc >> 1) ^ (SCREENVIEW_CRC_POLY & (0U - (crc & 1U)));
  }
  return crc ^ UINT32_MAX;
}
static inline bool screenview_size_valid(uint16_t width, uint16_t height) {
  return (width == SCREENVIEW_SMALL_WIDTH && height == SCREENVIEW_SMALL_HEIGHT) ||
         (width == SCREENVIEW_LARGE_WIDTH && height == SCREENVIEW_LARGE_HEIGHT);
}
static inline bool screenview_decode_rle(const uint8_t *data, size_t length,
                                         uint8_t *out, size_t pixels) {
  size_t offset = 0, written = 0;
  while (offset < length) {
    uint8_t control = data[offset++];
    size_t count = (control & 0x7FU) + 1U;
    if (count > pixels - written) return false;
    if ((control & 0x80U) != 0) {
      if (offset >= length) return false;
      uint8_t value = data[offset++];
      for (size_t i = 0; i < count; i++) out[written++] = value;
    } else {
      if (count > length - offset) return false;
      for (size_t i = 0; i < count; i++) out[written++] = data[offset++];
    }
  }
  return written == pixels;
}
static inline bool screenview_begin(screenview_receiver_t *state,
                                     const uint8_t *payload, size_t length) {
  if (length != SCREENVIEW_BEGIN_BYTES) return false;
  uint32_t id = screenview_read32(payload + 4), base = screenview_read32(payload + 8);
  uint16_t width = screenview_read16(payload + 12), height = screenview_read16(payload + 14);
  if (id == 0 || id == state->committed_id || !screenview_size_valid(width, height))
    return false;
  if (base != 0 && (base != state->committed_id || width != state->width || height != state->height))
    return false;
  size_t pixels = (size_t)width * height;
  if (base != 0) screenview_copy(state->candidate, state->committed, pixels);
  else screenview_zero(state->candidate, pixels);
  state->candidate_width = width;
  state->candidate_height = height;
  state->assembling_id = id;
  return true;
}
static inline bool screenview_tile(screenview_receiver_t *state,
                                    const uint8_t *payload, size_t length) {
  if (length < SCREENVIEW_TILE_HEADER_BYTES || state->assembling_id == 0 ||
      screenview_read32(payload + 4) != state->assembling_id) return false;
  uint16_t x = screenview_read16(payload + 8), y = screenview_read16(payload + 10);
  uint16_t width = screenview_read16(payload + 12), height = screenview_read16(payload + 14);
  uint8_t codec = payload[16];
  if (width == 0 || height == 0 || width > SCREENVIEW_TILE_WIDTH || height > SCREENVIEW_TILE_HEIGHT ||
      x >= state->candidate_width || y >= state->candidate_height ||
      width > state->candidate_width - x || height > state->candidate_height - y ||
      codec > 1 || payload[17] != 0 || payload[18] != 0 || payload[19] != 0) return false;
  uint8_t tile[SCREENVIEW_TILE_PIXELS];
  size_t pixels = (size_t)width * height, bytes = length - SCREENVIEW_TILE_HEADER_BYTES;
  if (codec == 0) {
    if (bytes != pixels) return false;
    screenview_copy(tile, payload + SCREENVIEW_TILE_HEADER_BYTES, pixels);
  } else if (!screenview_decode_rle(payload + SCREENVIEW_TILE_HEADER_BYTES, bytes, tile, pixels)) {
    return false;
  }
  for (uint16_t row = 0; row < height; row++)
    screenview_copy(state->candidate + (size_t)(y + row) * state->candidate_width + x,
                    tile + (size_t)row * width, width);
  return true;
}
static inline bool screenview_commit(screenview_receiver_t *state,
                                      const uint8_t *payload, size_t length) {
  if (length != SCREENVIEW_COMMIT_BYTES || state->assembling_id == 0 ||
      screenview_read32(payload + 4) != state->assembling_id) return false;
  size_t pixels = (size_t)state->candidate_width * state->candidate_height;
  if (screenview_crc32(state->candidate, pixels) != screenview_read32(payload + 8)) return false;
  uint8_t *previous = state->committed;
  state->committed = state->candidate;
  state->candidate = previous;
  state->committed_id = state->assembling_id;
  state->width = state->candidate_width;
  state->height = state->candidate_height;
  state->assembling_id = 0;
  return true;
}
static inline void screenview_reply(const screenview_receiver_t *state, uint32_t token, uint8_t *out) {
  screenview_zero(out, SCREENVIEW_REPLY_BYTES);
  screenview_write32(out, token);
  out[4] = SCREENVIEW_VERSION;
  out[5] = state->is_paused;
  out[6] = state->zoom_index;
  screenview_write16(out + 8, (uint16_t)state->pan_x);
  screenview_write16(out + 10, (uint16_t)state->pan_y);
  screenview_write32(out + 12, state->committed_id);
  screenview_write32(out + 16, state->assembling_id);
  screenview_write32(out + 20, state->revision);
  screenview_write32(out + 24, state->rendered_id);
}
static inline uint8_t screenview_receive(screenview_receiver_t *state, uint8_t operation,
                                          const uint8_t *payload, size_t length, uint8_t *out) {
  if (state == NULL || payload == NULL || out == NULL || length < SCREENVIEW_TOKEN_BYTES ||
      screenview_read32(payload) == 0) return SCREENVIEW_INVALID_ARG;
  if (operation != SCREENVIEW_OP_INFO && operation != SCREENVIEW_OP_ABORT && state->is_paused)
    return SCREENVIEW_BUSY;
  bool is_valid = false;
  switch (operation) {
    case SCREENVIEW_OP_INFO: is_valid = length == SCREENVIEW_TOKEN_BYTES; break;
    case SCREENVIEW_OP_BEGIN: is_valid = screenview_begin(state, payload, length); break;
    case SCREENVIEW_OP_TILE: is_valid = screenview_tile(state, payload, length); break;
    case SCREENVIEW_OP_COMMIT: is_valid = screenview_commit(state, payload, length); break;
    case SCREENVIEW_OP_ABORT:
      is_valid = length == SCREENVIEW_ABORT_BYTES && state->assembling_id != 0 &&
                 screenview_read32(payload + 4) == state->assembling_id;
      if (is_valid) state->assembling_id = 0;
      break;
    default: break;
  }
  if (!is_valid) return SCREENVIEW_INVALID_ARG;
  state->activity++;
  screenview_reply(state, screenview_read32(payload), out);
  return SCREENVIEW_OK;
}

#ifdef __cplusplus
}
#endif
#endif
