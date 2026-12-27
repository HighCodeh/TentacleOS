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
// Upstream 4670a4cbe84a, lib/subghz/protocols/keeloq_common.h.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#ifndef SUBGHZ_KEELOQ_FRAME_H
#define SUBGHZ_KEELOQ_FRAME_H

#include "../subghz_keys.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KEELOQ_NLF 0x3A5C742E

#define KEELOQ_LEARNING_UNKNOWN             0u
#define KEELOQ_LEARNING_SIMPLE              1u
#define KEELOQ_LEARNING_NORMAL              2u
#define KEELOQ_LEARNING_SECURE              3u
#define KEELOQ_LEARNING_MAGIC_XOR_TYPE_1    4u
#define KEELOQ_LEARNING_FAAC                5u
#define KEELOQ_LEARNING_MAGIC_SERIAL_TYPE_1 6u
#define KEELOQ_LEARNING_MAGIC_SERIAL_TYPE_2 7u
#define KEELOQ_LEARNING_MAGIC_SERIAL_TYPE_3 8u
// #define BENINCA_ARC_KEY_TYPE 9u -- RESERVED
#define KEELOQ_LEARNING_SIMPLE_KINGGATES 10u
#define KEELOQ_LEARNING_NORMAL_JAROLIFT  11u
#define KEELOQ_LEARNING_ERREKA           12u
#define KEELOQ_LEARNING_PUJOL            13u
#define KEELOQ_LEARNING_AERF             14u
#define KEELOQ_LEARNING_SIMPLE_JCM       15u
#define KEELOQ_LEARNING_JCM_GEN2         16u
#define KEELOQ_LEARNING_STAGNOLI         17u

#define KEELOQ_LEARNING_TELCOMA_TABLE_HI 18u
#define KEELOQ_LEARNING_TELCOMA_TABLE_LO 19u

#define KEELOQ_ROUNDS_FULL              528u
#define KEELOQ_NL_EXTEND_LIMIT_AERF_DEC 0x40u
#define KEELOQ_NL_EXTEND_LIMIT_AERF_ENC 0x240u

uint32_t subghz_keeloq_frame_encrypt(const uint32_t data, const uint64_t key);

uint32_t subghz_keeloq_frame_decrypt(const uint32_t data, const uint64_t key);

uint64_t subghz_keeloq_frame_normal_learning(uint32_t data, const uint64_t key);

uint64_t subghz_keeloq_frame_secure_learning(uint32_t data, uint32_t seed, const uint64_t key);

uint64_t subghz_keeloq_frame_magic_xor_type1_learning(uint32_t data, uint64_t xor);

uint64_t subghz_keeloq_frame_faac_learning(const uint32_t seed, const uint64_t key);

uint64_t subghz_keeloq_frame_magic_serial_type1_learning(uint32_t data, uint64_t man);

uint64_t subghz_keeloq_frame_magic_serial_type2_learning(uint32_t data, uint64_t man);

uint64_t subghz_keeloq_frame_learning_telcoma_table(uint32_t data, const uint32_t table[4]);

uint64_t subghz_keeloq_frame_magic_serial_type3_learning(uint32_t data, uint64_t man);

// Protocol (Manufacturer) specific learning
// TODO: Better documentation for these functions

uint64_t subghz_keeloq_frame_learning_aerf(uint32_t data, const uint64_t key);

uint64_t subghz_keeloq_frame_learning_erreka(uint32_t data, uint32_t mix, const uint64_t key);

uint64_t subghz_keeloq_frame_learning_pujol(uint32_t data, const uint64_t key);

uint64_t subghz_keeloq_frame_learning_jcm_gen2(uint32_t data, uint8_t btn, const uint64_t key);

uint64_t subghz_keeloq_frame_learning_stagnoli(uint32_t data, const uint64_t key);

bool subghz_keeloq_frame_get_telcoma_table(subghz_keys_t *keystore, uint32_t table[4]);

// Utils
uint32_t subghz_keeloq_frame_decrypt_derived(uint32_t hop_encrypted,
                                             uint64_t derived_manufacturing_key,
                                             uint32_t outer_limit);

uint32_t subghz_keeloq_frame_encrypt_derived(uint32_t data,
                                             uint64_t derived_manufacturing_key,
                                             uint32_t outer_limit);

uint32_t
subghz_keeloq_frame_encrypt_rounds(const uint32_t data, const uint64_t key, uint32_t rounds);

#ifdef __cplusplus
}
#endif

#endif
