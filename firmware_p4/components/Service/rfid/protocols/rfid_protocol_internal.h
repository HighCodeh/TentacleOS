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

#ifndef RFID_PROTOCOL_INTERNAL_H
#define RFID_PROTOCOL_INTERNAL_H

#include <assert.h>
#include <math.h>
#include <string.h>

#include "esp_log.h"
#include "rfid_protocol.h"
#include "rfid_modem.h"
#include "rfid_bits.h"

#define RFID_CARRIER_CYCLE_US 8U
#define RFID_UNUSED(value)    ((void)(value))
#define RFID_MIN(a, b)        ((a) < (b) ? (a) : (b))
#define RFID_MAX(a, b)        ((a) > (b) ? (a) : (b))
#define RFID_COUNT_OF(a)      (sizeof(a) / sizeof((a)[0]))

typedef struct {
  bool level;
  uint32_t cycles;
} rfid_symbol_t;
static inline rfid_symbol_t rfid_symbol_make(bool level, uint32_t cycles) {
  return (rfid_symbol_t){.level = level, .cycles = cycles};
}

typedef struct {
  rfid_protocol_info_t info;
  size_t state_size;
  void (*initialize)(void *state);
  void (*reset)(void *state);
  bool (*feed)(void *state, bool level, uint32_t duration_us);
  uint8_t *(*data)(void *state);
  bool (*encode)(void *state);
  rfid_symbol_t (*next)(void *state);
  // Restore a known boundary of the stable period after measuring it.
  void (*rewind_period)(void *state);
  bool (*program)(void *state, rfid_program_plan_t *out_plan);
} rfid_protocol_ops_t;

extern const rfid_protocol_ops_t rfid_ops_em4100;
extern const rfid_protocol_ops_t rfid_ops_em4100_32;
extern const rfid_protocol_ops_t rfid_ops_em4100_16;
extern const rfid_protocol_ops_t rfid_ops_electra;
extern const rfid_protocol_ops_t rfid_ops_h10301;
extern const rfid_protocol_ops_t rfid_ops_idteck;
extern const rfid_protocol_ops_t rfid_ops_indala26;
extern const rfid_protocol_ops_t rfid_ops_indala224;
extern const rfid_protocol_ops_t rfid_ops_io_prox_xsf;
extern const rfid_protocol_ops_t rfid_ops_awid;
bool rfid_awid_has_format(uint8_t width);
#define RFID_PYRAMID_FORMAT_BITS 26U
extern const rfid_protocol_ops_t rfid_ops_fdx_a;
extern const rfid_protocol_ops_t rfid_ops_fdx_b;
extern const rfid_protocol_ops_t rfid_ops_hid_generic;
extern const rfid_protocol_ops_t rfid_ops_hid_ex_generic;
extern const rfid_protocol_ops_t rfid_ops_pyramid;
extern const rfid_protocol_ops_t rfid_ops_viking;
extern const rfid_protocol_ops_t rfid_ops_jablotron;
extern const rfid_protocol_ops_t rfid_ops_paradox;
extern const rfid_protocol_ops_t rfid_ops_pac_stanley;
extern const rfid_protocol_ops_t rfid_ops_keri;
extern const rfid_protocol_ops_t rfid_ops_gallagher;
extern const rfid_protocol_ops_t rfid_ops_nexwatch;
bool rfid_nexwatch_has_parity(const uint8_t *payload);
extern const rfid_protocol_ops_t rfid_ops_securakey;
extern const rfid_protocol_ops_t rfid_ops_gproxii;
extern const rfid_protocol_ops_t rfid_ops_noralsy;
typedef struct {
  bool has_header;
  bool has_body_checksum;
  bool has_frame_checksum;
} rfid_noralsy_checks_t;

rfid_noralsy_checks_t rfid_noralsy_check(const uint8_t *data);
extern const rfid_protocol_ops_t rfid_ops_insta_fob;

#define RFID_T5577_BLOCK_COUNT            8
#define T5577_BLOCKS_IN_PAGE_0            8
#define T5577_BLOCKS_IN_PAGE_1            4
#define RFID_T5577_POR_DELAY              0x00000001
#define RFID_T5577_ST_TERMINATOR          0x00000008
#define RFID_T5577_PWD                    0x00000010
#define RFID_T5577_MAXBLOCK_SHIFT         5
#define RFID_T5577_AOR                    0x00000200
#define RFID_T5577_PSKCF_RF_2             0
#define RFID_T5577_PSKCF_RF_4             0x00000400
#define RFID_T5577_PSKCF_RF_8             0x00000800
#define RFID_T5577_MODULATION_DIRECT      0
#define RFID_T5577_MODULATION_PSK1        0x00001000
#define RFID_T5577_MODULATION_PSK2        0x00002000
#define RFID_T5577_MODULATION_PSK3        0x00003000
#define RFID_T5577_MODULATION_FSK1        0x00004000
#define RFID_T5577_MODULATION_FSK2        0x00005000
#define RFID_T5577_MODULATION_FSK1a       0x00006000
#define RFID_T5577_MODULATION_FSK2a       0x00007000
#define RFID_T5577_MODULATION_MANCHESTER  0x00008000
#define RFID_T5577_MODULATION_BIPHASE     0x00010000
#define RFID_T5577_MODULATION_DIPHASE     0x00018000
#define RFID_T5577_X_MODE                 0x00020000
#define RFID_T5577_BITRATE_RF_8           0
#define RFID_T5577_BITRATE_RF_16          0x00040000
#define RFID_T5577_BITRATE_RF_32          0x00080000
#define RFID_T5577_BITRATE_RF_40          0x000C0000
#define RFID_T5577_BITRATE_RF_50          0x00100000
#define RFID_T5577_BITRATE_RF_64          0x00140000
#define RFID_T5577_BITRATE_RF_100         0x00180000
#define RFID_T5577_BITRATE_RF_128         0x001C0000
#define RFID_T5577_TESTMODE_DISABLED      0x60000000
#define RFID_EM4305_GET_BITRATE(x)        ((((x) & 0x3F) * 2) + 2)
#define RFID_EM4305_SET_BITRATE(x)        (((x) - 2) / 2)
#define RFID_EM4305_MODULATION_NRZ        (0x00000000)
#define RFID_EM4305_MODULATION_MANCHESTER (0x00000040)
#define RFID_EM4305_MODULATION_BIPHASE    (0x00000080)
#define RFID_EM4305_MODULATION_MILLER     (0x000000C0) // not supported by all 4x05/4x69 chips
#define RFID_EM4305_MODULATION_PSK1       (0x00000100) // not supported by all 4x05/4x69 chips
#define RFID_EM4305_MODULATION_PSK2       (0x00000140) // not supported by all 4x05/4x69 chips
#define RFID_EM4305_MODULATION_PSK3       (0x00000180) // not supported by all 4x05/4x69 chips
#define RFID_EM4305_MODULATION_FSK1       (0x00000200) // not supported by all 4x05/4x69 chips
#define RFID_EM4305_MODULATION_FSK2       (0x00000240) // not supported by all 4x05/4x69 chips
#define RFID_EM4305_PSK_RF_2              (0)
#define RFID_EM4305_PSK_RF_4              (0x00000400)
#define RFID_EM4305_PSK_RF_8              (0x00000800)
#define RFID_EM4305_MAXBLOCK_SHIFT        (14)
#define RFID_EM4305_FIRST_USER_BLOCK      (5)
#define RFID_EM4305_SET_NUM_BLOCKS(x)     (((x) + 4U) << 14U)
#define RFID_EM4305_GET_NUM_BLOCKS(x)     ((((x) >> 14) & 0xF) - 4)
#define RFID_EM4305_READ_LOGIN_REQ        (1 << 18)
#define RFID_EM4305_READ_HK_LOGIN_REQ     (1 << 19)
#define RFID_EM4305_WRITE_LOGIN_REQ       (1 << 20)
#define RFID_EM4305_WRITE_HK_LOGIN_REQ    (1 << 21)
#define RFID_EM4305_READ_AFTER_WRITE      (1 << 22)
#define RFID_EM4305_DISABLE_ALLOWED       (1 << 23)
#define RFID_EM4305_READER_TALK_FIRST     (1 << 24)
#define RFID_EM4305_INVERT                (1 << 25)
#define RFID_EM4305_PIGEON                (1 << 26)
#define RFID_EM4305_WORD_COUNT            (16)
#define RFID_EM4305_OPCODE_LOGIN          (0b001)
#define RFID_EM4305_OPCODE_WRITE          (0b010)
#define RFID_EM4305_OPCODE_READ           (0b100)
#define RFID_EM4305_OPCODE_PROTECT        (0b110)
#define RFID_EM4305_OPCODE_DISABLE        (0b101)
#endif
