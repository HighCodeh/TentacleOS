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

#ifndef RF_AUDIO_WIRE_H
#define RF_AUDIO_WIRE_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#define RF_AUDIO_PACKET_SIZE 60U
#define RF_AUDIO_HEADER_SIZE 16U
#define RF_AUDIO_DATA_SIZE (RF_AUDIO_PACKET_SIZE - RF_AUDIO_HEADER_SIZE)
#define RF_AUDIO_MAX_BYTES 64000U
#define RF_AUDIO_RATE 8000U
#define RF_AUDIO_VERSION 1U
#define RF_AUDIO_META 1U
#define RF_AUDIO_DATA 2U
#define RF_AUDIO_END 3U
#define RF_AUDIO_MAX_BLOCKS ((RF_AUDIO_MAX_BYTES + RF_AUDIO_DATA_SIZE - 1U) / RF_AUDIO_DATA_SIZE)
#define RF_AUDIO_BITMAP_SIZE ((RF_AUDIO_MAX_BLOCKS + 7U) / 8U)
#define RF_AUDIO_FREQUENCY 433920000U
static inline uint16_t rf_audio_u16(const uint8_t *p) { return p[0] | ((uint16_t)p[1] << 8); }
static inline uint32_t rf_audio_u32(const uint8_t *p) {
  return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline void rf_audio_put16(uint8_t *p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
static inline void rf_audio_put32(uint8_t *p, uint32_t v) {
  p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}
static inline uint32_t rf_audio_crc32(const uint8_t *p, size_t n) {
  uint32_t crc = UINT32_MAX;
  while(n--) {
    crc ^= *p++;
    for(unsigned bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
  }
  return ~crc;
}
static inline void rf_audio_header(uint8_t *p, uint8_t type, uint32_t session,
                                    uint16_t seq, uint16_t len, uint32_t crc) {
  memset(p, 0, RF_AUDIO_PACKET_SIZE);
  p[0] = 'H'; p[1] = 'A'; p[2] = RF_AUDIO_VERSION; p[3] = type;
  rf_audio_put32(p + 4, session); rf_audio_put16(p + 8, seq);
  rf_audio_put16(p + 10, len); rf_audio_put32(p + 12, crc);
}
static inline bool rf_audio_header_valid(const uint8_t *p) {
  return p[0] == 'H' && p[1] == 'A' && p[2] == RF_AUDIO_VERSION &&
         p[3] >= RF_AUDIO_META && p[3] <= RF_AUDIO_END &&
         rf_audio_u32(p + 4) != 0 && rf_audio_u16(p + 10) <= RF_AUDIO_DATA_SIZE;
}
/* Pure bounded reassembly. The caller owns storage and gates packets on radio CRC. */
typedef struct {
  uint32_t session, crc, total, received, duplicates, rejected;
  uint8_t bitmap[RF_AUDIO_BITMAP_SIZE];
  char name[33];
  bool complete, valid;
} rf_audio_assembly_t;
static inline bool rf_audio_accept(rf_audio_assembly_t *s, uint8_t *pcm, const uint8_t *p) {
  if(!rf_audio_header_valid(p)) { ++s->rejected; return false; }
  uint32_t session = rf_audio_u32(p + 4), crc = rf_audio_u32(p + 12);
  if(p[3] == RF_AUDIO_META) {
    uint32_t total = rf_audio_u32(p + RF_AUDIO_HEADER_SIZE);
    if(rf_audio_u16(p + 10) != RF_AUDIO_DATA_SIZE || !total || total > RF_AUDIO_MAX_BYTES ||
       rf_audio_u32(p + RF_AUDIO_HEADER_SIZE + 4) != RF_AUDIO_RATE) { ++s->rejected; return false; }
    /* Once reception begins, unrelated transmitters cannot replace its session. */
    if(s->session) {
      if(s->session != session || s->crc != crc || s->total != total) ++s->rejected;
      return false;
    }
    s->session = session; s->crc = crc; s->total = total;
    for(unsigned i = 0; i < 32; ++i) {
      char ch = p[RF_AUDIO_HEADER_SIZE + 8 + i];
      s->name[i] = ch >= 32 && ch <= 126 ? ch : ' ';
    }
    s->name[32] = 0;
    return true;
  }
  if(!s->session || session != s->session || crc != s->crc) { ++s->rejected; return false; }
  if(p[3] == RF_AUDIO_END || s->complete) return false;
  uint32_t seq = rf_audio_u16(p + 8), offset = seq * RF_AUDIO_DATA_SIZE;
  uint16_t length = rf_audio_u16(p + 10);
  if(offset >= s->total || length != (s->total - offset < RF_AUDIO_DATA_SIZE ? s->total - offset : RF_AUDIO_DATA_SIZE)) {
    ++s->rejected; return false;
  }
  uint8_t mask = (uint8_t)(1U << (seq % 8U));
  if(s->bitmap[seq / 8U] & mask) {
    ++s->duplicates;
    if(memcmp(pcm + offset, p + RF_AUDIO_HEADER_SIZE, length)) ++s->rejected;
    return false;
  }
  memcpy(pcm + offset, p + RF_AUDIO_HEADER_SIZE, length);
  s->bitmap[seq / 8U] |= mask; s->received += length;
  s->complete = s->received == s->total;
  if(s->complete) s->valid = rf_audio_crc32(pcm, s->total) == s->crc;
  return true;
}
#endif
