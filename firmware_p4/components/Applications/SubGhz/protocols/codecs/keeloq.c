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
// Upstream 4670a4cbe84a, lib/subghz/protocols/keeloq.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"
#include "subghz_keeloq_frame.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_KEELOQ";

#define PROG_MODE_OFF              (0U)
#define PROG_MODE_KEELOQ_BFT       (1U)
#define PROG_MODE_KEELOQ_APRIMATIC (2U)
#define PROG_MODE_KEELOQ_DEA_MIO   (3U)
#define PROG_MODE_KEELOQ_ERREKA    (4U)

static uint8_t s_program_mode;
#define KEELOQ_TE_FAST 200u

// Monarch discriminator, constant per remote but not the same constant on every remote.
// The received value is kept in frame.seed so the encoder can reproduce it.
#define KEELOQ_MONARCH_DISCRIMINATOR_A 0x100u
#define KEELOQ_MONARCH_DISCRIMINATOR_B 0x280u

// KEY discriminator, constant. Only one remote seen so far - add values here if another
// one turns up with a different constant.
#define KEELOQ_KEY_DISCRIMINATOR 0x2FFu

// Phantom/Hiland (HCS300) discriminator. The hop's 12-bit discriminator field carries
// serial & 0x3FF in its low 10 bits; the top 2 bits differ per remote and the receiver
// ignores them, so the field as received is kept in frame.seed - like Monarch - and sent
// back unchanged.
#define KEELOQ_PHANTOM_HILAND_DISC_MASK   0xFFFu
#define KEELOQ_PHANTOM_HILAND_SERIAL_MASK 0x3FFu

// DEA Mio (HCS300) discriminator: serial & 0x3FF in the low 10 bits, the two OVR flags above
// them. The encoder chip sets an OVR bit each time its counter wraps and never clears it, and
// remotes turn up with the bits both set and both clear - a receiver ignores them, but a clone
// standing in for an original should send what the original sends, so the field as received is
// kept in frame.seed like Phantom/Hiland.
#define KEELOQ_DEA_MIO_DISC_MASK   0xFFFu
#define KEELOQ_DEA_MIO_SERIAL_MASK 0x3FFu
// The only bits of the field the decoder matches, so the only ones that prove a remembered
// discriminator belongs to this serial
#define KEELOQ_DEA_MIO_MATCH_MASK 0x0FFu
// Both OVR bits set - what a remote created from scratch gets, and what every capture this
// was originally built from carried
#define KEELOQ_DEA_MIO_OVR_SET 0xC00u

typedef struct {
  uint16_t offset;
  bool real_btn;
  uint8_t repeat; //< frames sent back to back on this counter
} subghz_keeloq_resync_frame_t;

typedef struct {
  const subghz_keeloq_resync_frame_t *frames;
  uint8_t count;
  bool absolute; //< counters are sent as they stand, not as offsets on the file counter
} subghz_keeloq_resync_pack_t;

// Oldest boards. Hops of 15998, the fourth cut short so the closing pair - two counters
// behind the base, and carrying the button like the opening pair - is one 16000 hop away
// clang-format off
static const subghz_keeloq_resync_frame_t keeloq_resync_pack_old[] = {
  {0, true, 1},      {1, true, 1},      {15999, false, 1}, {16000, false, 1},
  {31997, false, 1}, {31998, false, 1}, {47995, false, 1}, {47996, false, 1},
  {49533, false, 1}, {49534, false, 1}, {65534, true, 1},  {65535, true, 1},
};
// clang-format on

// DHRE, most of the newer boards and the swing gate clones, which all send this one.
// Four pairs 0x3334 apart, then back to the base pair, which is what lands
// clang-format off
static const subghz_keeloq_resync_frame_t keeloq_resync_pack_dhre[] = {
  {0, true, 1},      {1, true, 1},      {13108, false, 1}, {13109, false, 1},
  {26216, false, 1}, {26217, false, 1}, {39324, false, 1}, {39325, false, 1},
  {52432, false, 1}, {52433, false, 1}, {0, false, 1},     {1, true, 1},
};
// clang-format on

// CV01 roller shutter boards and other old boards. The base counter with its top bit set,
// then one behind and one ahead. No walk, so this is the one pack that needs the file
// counter to be close to the remote's
static const subghz_keeloq_resync_frame_t keeloq_resync_pack_cv01[] = {
    {0x8000, true, 2},
    {65535, true, 2},
    {1, true, 2},
};

// Phantom/Hiland clone remotes. One absolute pair and no walk: the clone ignores its own
// counter here - the same remote sits in the low single digits in its normal mode - and
// sends 0xFFFE then 0xFFFF, three frames each, inside a single press. That resyncs any
// receiver holding a counter in the 32768 below 0xFFFE, which is the half of the space a
// receiver that has drifted forward is in
static const subghz_keeloq_resync_frame_t keeloq_resync_pack_phantom[] = {
    {0xFFFE, true, 3},
    {0xFFFF, true, 3},
};

static const subghz_keeloq_resync_pack_t keeloq_resync_packs[] = {
    {keeloq_resync_pack_old, SUBGHZ_COUNT_OF(keeloq_resync_pack_old), false},
    {keeloq_resync_pack_dhre, SUBGHZ_COUNT_OF(keeloq_resync_pack_dhre), false},
    {keeloq_resync_pack_cv01, SUBGHZ_COUNT_OF(keeloq_resync_pack_cv01), false},
    {keeloq_resync_pack_phantom, SUBGHZ_COUNT_OF(keeloq_resync_pack_phantom), true},
};

// First counter mode that sends a pack instead of stepping the counter
#define KEELOQ_COUNTER_MODE_PACK 7u

// Frames in the widest pack. The app sizes the send block it holds for KeeLoq off this
// number, so a wider pack has to be paired with a wider row there
#define KEELOQ_UPLOAD_PACK_FRAMES 12u

// Upload entries one frame takes: 24 preamble and sync, 128 data, 2 status, 2 end. Both
// the KeeLoq and the Superrollo framing come out at the same count. Only the pack modes
// need room for more than one frame, so the buffer is grown for them instead of always
// carrying it.
#define KEELOQ_UPLOAD_FRAME 156u

// Half-rate KeeLoq. The HCS200/HCS300/HCS301 encoders carry a baud-rate-select field, so
// the very same 66-bit frame also ships at Te=200us (KEELOQ_TE_FAST) instead of the usual 400us.
// Te is locked from the sync gap, which is 10*Te and so unambiguous between the two rates,
// and every later timing check is scaled by it. Nothing else about the frame changes.

// The sync gap is what decides the rate: 10*Te, so 2000us for the half rate against 4000us
// for the standard one. The half rate locks on Te 165..235us and the standard rate starts at
// Te 300us (keeping its +45% upper margin to 5800us), leaving a 2350..3000us dead zone so
// ~250us 66-bit remotes cannot false-trigger either branch.
#define KEELOQ_TE_FAST_GAP_DELTA 350u
#define KEELOQ_TE_STD_GAP_MIN    3000u

static const subghz_timing_t TIMING = {
    .te_short = 400,
    .te_long = 800,
    .te_delta = 180,
    .frame_bits = 64,
};

// Tolerance scaled with the locked Te so the two rates cannot be confused:
// 400 -> 180 (unchanged), 200 -> 90.
static uint32_t check_remote_controller(subghz_frame_t *instance,
                                        subghz_keys_t *keystore,
                                        const char **manufacture_name);

static inline uint32_t timing_delta(uint32_t te) {
  return (te * (uint32_t)TIMING.te_delta) / (uint32_t)TIMING.te_short;
}

// Accept only the two rates the encoders actually use; anything else read from a file
// falls back to the standard rate.
static inline uint32_t te_sanitize(uint32_t te) {
  return (te == KEELOQ_TE_FAST) ? KEELOQ_TE_FAST : (uint32_t)TIMING.te_short;
}

// Which of the two rates a measured Te belongs to. The decoder works from the Te it
// actually measured, so that an encoder running its RC oscillator a few percent off
// nominal still has its long element inside the tolerance instead of reading as the end
// of the frame; the file only ever records the nominal rate.
static inline uint32_t nominal_te(uint32_t te) {
  return (te * 2 < KEELOQ_TE_FAST + (uint32_t)TIMING.te_short) ? KEELOQ_TE_FAST
                                                               : (uint32_t)TIMING.te_short;
}

static inline uint16_t phantom_hiland_disc(uint32_t serial, uint32_t seed) {
  uint16_t disc = (uint16_t)seed & KEELOQ_PHANTOM_HILAND_DISC_MASK;
  if ((disc & KEELOQ_PHANTOM_HILAND_SERIAL_MASK) !=
      (uint16_t)(serial & KEELOQ_PHANTOM_HILAND_SERIAL_MASK)) {
    disc = (uint16_t)(serial & KEELOQ_PHANTOM_HILAND_SERIAL_MASK);
  }
  return disc;
}

static inline uint16_t dea_mio_disc(uint32_t serial, uint32_t seed) {
  uint16_t disc = (uint16_t)seed & KEELOQ_DEA_MIO_DISC_MASK;
  if ((seed == 0) ||
      ((disc & KEELOQ_DEA_MIO_MATCH_MASK) != (uint16_t)(serial & KEELOQ_DEA_MIO_MATCH_MASK))) {
    disc = (uint16_t)(serial & KEELOQ_DEA_MIO_SERIAL_MASK) | KEELOQ_DEA_MIO_OVR_SET;
  }
  return disc;
}

typedef struct {
  subghz_codec_state_t state;
  uint16_t header_count;

  subghz_keys_t *keystore;
  const char *manufacture_name;

  subghz_text_t *manufacture_from_file;
} subghz_keeloq_rx_t;

typedef struct {
  subghz_codec_state_t state;
  subghz_keys_t *keystore;
  const char *manufacture_name;

  subghz_text_t *manufacture_from_file;
  size_t upload_max;
} subghz_keeloq_tx_t;

typedef enum {
  KEELOQ_RESET = 0,
  KEELOQ_CHECK_PREAMBULA,
  KEELOQ_SAVE_DURATION,
  KEELOQ_CHECK_DURATION,
} subghz_keeloq_decoder_step_t;

static uint8_t s_keeloq_counter_mode = 0;

static inline bool counter_mode_is_pack(void) {
  return s_keeloq_counter_mode >= KEELOQ_COUNTER_MODE_PACK;
}

static const subghz_keeloq_resync_pack_t *counter_mode_pack(void) {
  size_t index = s_keeloq_counter_mode - KEELOQ_COUNTER_MODE_PACK;
  if (index >= SUBGHZ_COUNT_OF(keeloq_resync_packs)) {
    index = SUBGHZ_COUNT_OF(keeloq_resync_packs) - 1u;
  }
  return &keeloq_resync_packs[index];
}

static size_t resync_pack_frames(const subghz_keeloq_resync_pack_t *pack) {
  size_t frames = 0;
  for (uint8_t i = 0; i < pack->count; i++) {
    frames += pack->frames[i].repeat;
  }
  return frames;
}

static bool
gen_data(subghz_keeloq_tx_t *instance, uint8_t btn, bool counter_up, bool skip_btn_check) {
  // No mf name set? -> set to ""
  if (instance->manufacture_name == 0x0) {
    instance->manufacture_name = "";
  }
  // add gendata part
  uint8_t prog_mode = s_program_mode;
  if (!skip_btn_check && !counter_mode_is_pack()) {
    if (instance->state.frame.saved_button == 0)
      instance->state.frame.saved_button = btn;

    // Prog mode checks and extra fixage of MF Names
    if (prog_mode == PROG_MODE_KEELOQ_BFT) {
      instance->manufacture_name = "BFT";
    } else if (prog_mode == PROG_MODE_KEELOQ_APRIMATIC) {
      instance->manufacture_name = "Aprimatic";
    } else if (prog_mode == PROG_MODE_KEELOQ_DEA_MIO) {
      instance->manufacture_name = "Dea_Mio";
    } else if (prog_mode == PROG_MODE_KEELOQ_ERREKA) {
      instance->manufacture_name = "Erreka";
    }

    btn = instance->state.frame.saved_button;
  }
  // end gendata part

  uint32_t fix = 0;

  if (strcmp(instance->manufacture_name, "Pecinin") == 0) {
    // No button code in fix
    fix = instance->state.frame.serial;
  } else {
    fix = (uint32_t)(uint32_t)btn << 28 | instance->state.frame.serial;
  }

  uint32_t hop = 0;
  uint64_t man = 0;
  uint64_t code_found_reverse;
  int res = 0;

  // programming mode on / off conditions
  if (strcmp(instance->manufacture_name, "BFT") == 0) {
    // BFT programming mode on / off conditions
    if (btn == 0xF) {
      prog_mode = PROG_MODE_KEELOQ_BFT;
    } else if (prog_mode == PROG_MODE_KEELOQ_BFT) {
      prog_mode = PROG_MODE_OFF;
    }
  } else if (strcmp(instance->manufacture_name, "Aprimatic") == 0) {
    // Aprimatic programming mode on / off conditions
    if (btn == 0xF) {
      prog_mode = PROG_MODE_KEELOQ_APRIMATIC;
    } else if (prog_mode == PROG_MODE_KEELOQ_APRIMATIC) {
      prog_mode = PROG_MODE_OFF;
    }
  } else if (strcmp(instance->manufacture_name, "Dea_Mio") == 0) {
    // Dea_Mio programming mode on / off conditions
    if (btn == 0xF) {
      prog_mode = PROG_MODE_KEELOQ_DEA_MIO;
    } else if (prog_mode == PROG_MODE_KEELOQ_DEA_MIO) {
      prog_mode = PROG_MODE_OFF;
    }
  } else if (strcmp(instance->manufacture_name, "Erreka") == 0) {
    // Erreka programming mode on / off conditions
    if (btn == 0xF) {
      prog_mode = PROG_MODE_KEELOQ_ERREKA;
    } else if (prog_mode == PROG_MODE_KEELOQ_ERREKA) {
      prog_mode = PROG_MODE_OFF;
    }
  }
  s_program_mode = prog_mode;

  // In BFT and Erreka programming mode we transmit the seed in the hop part, in the clear,
  // like the original remote does
  if ((prog_mode == PROG_MODE_KEELOQ_BFT) || (prog_mode == PROG_MODE_KEELOQ_ERREKA)) {
    hop = instance->state.frame.seed;
  } else if (prog_mode == PROG_MODE_KEELOQ_APRIMATIC) {
    // If we using Aprimatic programming mode we will trasmit some strange looking hop value, why?
    // cuz manufacturer did it this way :)
    hop = 0x1A2B3C4D;
  } else if (prog_mode == PROG_MODE_KEELOQ_DEA_MIO) {
    // If we using DEA Mio programming mode we will trasmit only FIX value with button code 0xF, hop
    // is zero
    hop = 0x00000000;
  }
  if (counter_up && prog_mode == PROG_MODE_OFF) {
    // Counter increment conditions

    if (s_keeloq_counter_mode == 0) {
      if ((instance->state.frame.cnt + 1) > 0xFFFF) {
        instance->state.frame.cnt = 0;
      } else {
        instance->state.frame.cnt += 1;
      }
    } else if (s_keeloq_counter_mode == 1) {
      // Mode 1
      // 0000 / 0001 / FFFE / FFFF
      if ((instance->state.frame.cnt + 0x1) > 0xFFFF) {
        instance->state.frame.cnt = 0;
      } else if (instance->state.frame.cnt >= 0x1 && instance->state.frame.cnt != 0xFFFE) {
        instance->state.frame.cnt = 0xFFFE;
      } else {
        instance->state.frame.cnt++;
      }
    } else if (s_keeloq_counter_mode == 2) {
      // Mode 2
      // + 0x3333 each time
      if ((instance->state.frame.cnt + 0x3333) > 0xFFFF) {
        instance->state.frame.cnt = 0;
      } else {
        instance->state.frame.cnt += 0x3333;
      }
    } else if (s_keeloq_counter_mode == 3) {
      // Mode 3
      // 0x8006 / 0x8007 / 0x0006 / 0x0007
      if (instance->state.frame.cnt != 0x8006 && instance->state.frame.cnt != 0x8007 &&
          instance->state.frame.cnt != 0x0006) {
        instance->state.frame.cnt = 0x8006;
      } else if (instance->state.frame.cnt == 0x8007) {
        instance->state.frame.cnt = 0x0006;
      } else {
        instance->state.frame.cnt++;
      }
    } else if (s_keeloq_counter_mode == 4) {
      // Mode 4
      // 0x807B / 0x807C / 0x007B / 0x007C
      if (instance->state.frame.cnt != 0x807B && instance->state.frame.cnt != 0x807C &&
          instance->state.frame.cnt != 0x007B) {
        instance->state.frame.cnt = 0x807B;
      } else if (instance->state.frame.cnt == 0x807C) {
        instance->state.frame.cnt = 0x007B;
      } else {
        instance->state.frame.cnt++;
      }
    } else if (s_keeloq_counter_mode == 5) {
      // Mode 5
      // 0000 / FFFF
      if ((instance->state.frame.cnt + 0x1) > 0xFFFF) {
        instance->state.frame.cnt = 0;
      } else {
        instance->state.frame.cnt = 0xFFFF;
      }
    } else if (s_keeloq_counter_mode == 6) {
      // Mode 6 - Freeze counter
    } else {
      // Pack modes set the counter per frame and leave the base alone, nothing to step
    }
  }
  if (prog_mode == PROG_MODE_OFF) {
    // Protocols that do not use encryption
    if (strcmp(instance->manufacture_name, "Unknown") == 0) {
      // Simple Replay of received code
      code_found_reverse =
          subghz_bits_reverse_key(instance->state.frame.data, instance->state.frame.data_count_bit);
      hop = code_found_reverse & 0x00000000ffffffff;
    } else if (strcmp(instance->manufacture_name, "AN-Motors") == 0) {
      // An-Motors encode
      hop = (instance->state.frame.cnt & 0xFF) << 24 | (instance->state.frame.cnt & 0xFF) << 16 |
            (btn & 0xF) << 12 | 0x404;
    } else if (strcmp(instance->manufacture_name, "HCS101") == 0) {
      // HCS101 Encode
      hop = instance->state.frame.cnt << 16 | (btn & 0xF) << 12 | 0x000;
    } else {
      // Protocols that use encryption
      uint32_t decrypt = (uint32_t)(uint32_t)btn << 28 |
                         (instance->state.frame.serial & 0x3FF)
                             << 16 | // ToDo in some protocols the discriminator is 0
                         instance->state.frame.cnt;

      if (strcmp(instance->manufacture_name, "Aprimatic") == 0) {
        // Aprimatic uses 12bit serial number + 2bit APR1 "parity" bit in front of it replacing
        // first 2 bits of serial Thats in theory! We need to check if this is true for all
        // Aprimatic remotes but we got only 3 recordings to test For now lets assume that this is
        // true for all Aprimatic remotes, if not we will need to add some more code here
        uint32_t apri_serial = instance->state.frame.serial;
        uint8_t apr1 = 0;
        for (uint16_t i = 1; i != 0b10000000000; i <<= 1) {
          if (apri_serial & i)
            apr1++;
        }
        apri_serial &= 0b00001111111111;
        if (apr1 % 2 == 0) {
          apri_serial |= 0b110000000000;
        }
        decrypt = (uint32_t)btn << 28 | (apri_serial & 0xFFF) << 16 | instance->state.frame.cnt;
      } else if ((strcmp(instance->manufacture_name, "DTM_Neo") == 0) ||
                 (strcmp(instance->manufacture_name, "FAAC_RC,XT") == 0) ||
                 (strcmp(instance->manufacture_name, "Clemsa_Mutancode") == 0) ||
                 (strcmp(instance->manufacture_name, "Came_Space") == 0) ||
                 (strcmp(instance->manufacture_name, "Genius_Bravo") == 0) ||
                 (strcmp(instance->manufacture_name, "GSN") == 0) ||
                 (strcmp(instance->manufacture_name, "Rosh") == 0) ||
                 (strcmp(instance->manufacture_name, "Rossi") == 0) ||
                 (strcmp(instance->manufacture_name, "Pecinin") == 0) ||
                 (strcmp(instance->manufacture_name, "Steelmate") == 0) ||
                 (strcmp(instance->manufacture_name, "Cardin_S449") == 0) ||
                 (strcmp(instance->manufacture_name, "Stilmatic") == 0) ||
                 (strcmp(instance->manufacture_name, "Wisniowski") == 0) ||
                 (strcmp(instance->manufacture_name, "Wisniowski2") == 0) ||
                 (strcmp(instance->manufacture_name, "Wisniowski1Rv") == 0) ||
                 (strcmp(instance->manufacture_name, "ATA_PTX4") == 0) ||
                 (strcmp(instance->manufacture_name, "Fadini") == 0) ||
                 (strcmp(instance->manufacture_name, "Seav") == 0)) {
        // DTM Neo, Came_Space uses 12bit serial -> simple learning
        // FAAC_RC,XT , Clemsa_Mutancode, Genius_Bravo, GSN 12bit serial -> normal learning
        // Rosh, Rossi, Pecinin -> 12bit serial - simple learning
        // Steelmate -> 12bit serial - normal learning
        // Cardin_S449 -> 12bit serial - normal learning
        // Stilmatic (r-tech) -> 12bit serial - normal learning
        // Wisniowski, Wisniowski2, Wisniowski1Rv -> 12bit serial - normal learning
        // ATA_PTX4 -> 12bit serial - normal learning
        // Fadini -> 12bit serial - simple learning
        // Seav -> 12bit serial - normal learning
        decrypt = (uint32_t)btn << 28 | (instance->state.frame.serial & 0xFFF) << 16 |
                  instance->state.frame.cnt;
      } else if ((strcmp(instance->manufacture_name, "NICE_Smilo") == 0) ||
                 (strcmp(instance->manufacture_name, "NICE_MHOUSE") == 0) ||
                 (strcmp(instance->manufacture_name, "JCM_Tech") == 0) ||
                 (strcmp(instance->manufacture_name, "Pujol_Vario") == 0) ||
                 (strcmp(instance->manufacture_name, "Pujol") == 0) ||
                 (strcmp(instance->manufacture_name, "Erreka") == 0)) {
        // Nice Smilo, MHouse, JCM, Pujol_Vario -> 8bit serial - simple learning
        // Pujol -> 8bit serial - special learning
        // Erreka -> 8bit serial - secure learning with seed
        decrypt = (uint32_t)btn << 28 | (instance->state.frame.serial & 0xFF) << 16 |
                  instance->state.frame.cnt;
      } else if ((strcmp(instance->manufacture_name, "Beninca") == 0) ||
                 (strcmp(instance->manufacture_name, "Merlin") == 0)) {
        decrypt = (uint32_t)btn << 28 | (0x000) << 16 | instance->state.frame.cnt;
        // Beninca / Allmatic -> no serial - simple XOR
        // Merlin -> no serial - simple XOR
      } else if (strcmp(instance->manufacture_name, "Centurion") == 0) {
        decrypt = (uint32_t)btn << 28 | (0x1CE) << 16 | instance->state.frame.cnt;
        // Centurion -> no serial in hop, uses fixed value 0x1CE - normal learning
      } else if (strcmp(instance->manufacture_name, "Monarch") == 0) {
        // Monarch -> no serial in hop, fixed discriminator - normal learning.
        // Value differs per remote, reuse the received one, seed holds it
        uint16_t monarch_disc = (uint16_t)instance->state.frame.seed & 0xFFF;
        if ((monarch_disc != KEELOQ_MONARCH_DISCRIMINATOR_A) &&
            (monarch_disc != KEELOQ_MONARCH_DISCRIMINATOR_B)) {
          monarch_disc = KEELOQ_MONARCH_DISCRIMINATOR_A;
        }
        decrypt = (uint32_t)btn << 28 | (uint32_t)monarch_disc << 16 | instance->state.frame.cnt;
      } else if ((strcmp(instance->manufacture_name, "Phantom_Hiland") == 0) ||
                 (strcmp(instance->manufacture_name, "FAAC_FIX") == 0)) {
        // Phantom/Hiland and FAAC_FIX -> 10 bit serial in hop, top 2 disc bits from
        // seed - normal learning
        decrypt =
            (uint32_t)btn << 28 |
            (uint32_t)phantom_hiland_disc(instance->state.frame.serial, instance->state.frame.seed)
                << 16 |
            instance->state.frame.cnt;
      } else if (strcmp(instance->manufacture_name, "KEY") == 0) {
        // KEY -> no serial in hop, uses fixed value 0x2FF - simple learning
        decrypt =
            (uint32_t)btn << 28 | (KEELOQ_KEY_DISCRIMINATOR) << 16 | instance->state.frame.cnt;
      } else if (strcmp(instance->manufacture_name, "Dea_Mio") == 0) {
        // Dea_Mio -> 10 bit serial in hop below the OVR bits, which are taken from the
        // original remote when seed holds them - simple learning
        decrypt = (uint32_t)btn << 28 |
                  (uint32_t)dea_mio_disc(instance->state.frame.serial, instance->state.frame.seed)
                      << 16 |
                  instance->state.frame.cnt;
      }
      // Old type selector fixage for compatibilitiy with old signal files
      uint8_t kl_type_en = instance->keystore->kl_type;
      for (subghz_key_t *manufacture_code = instance->keystore->items;
           manufacture_code < instance->keystore->items + instance->keystore->count;
           ++manufacture_code) {
        res = strcmp(manufacture_code->name, instance->manufacture_name);
        if (res == 0) {
          switch (manufacture_code->type) {
            case KEELOQ_LEARNING_SIMPLE:
              // Simple Learning
              hop = subghz_keeloq_frame_encrypt(decrypt, manufacture_code->key);
              break;
            case KEELOQ_LEARNING_NORMAL:
              // Simple Learning
              man = subghz_keeloq_frame_normal_learning(fix, manufacture_code->key);
              hop = subghz_keeloq_frame_encrypt(decrypt, man);
              break;
            case KEELOQ_LEARNING_SECURE:
              // Secure Learning
              man = subghz_keeloq_frame_secure_learning(
                  fix, instance->state.frame.seed, manufacture_code->key);
              hop = subghz_keeloq_frame_encrypt(decrypt, man);
              break;
            case KEELOQ_LEARNING_MAGIC_XOR_TYPE_1:
              // Magic XOR type-1 Learning
              man = subghz_keeloq_frame_magic_xor_type1_learning(instance->state.frame.serial,
                                                                 manufacture_code->key);
              hop = subghz_keeloq_frame_encrypt(decrypt, man);
              break;
            case KEELOQ_LEARNING_MAGIC_SERIAL_TYPE_1:
              // Magic Serial Type 1 learning
              man = subghz_keeloq_frame_magic_serial_type1_learning(fix, manufacture_code->key);
              hop = subghz_keeloq_frame_encrypt(decrypt, man);
              break;
            case KEELOQ_LEARNING_MAGIC_SERIAL_TYPE_2:
              // Magic Serial Type 2 learning
              man = subghz_keeloq_frame_magic_serial_type2_learning(fix, manufacture_code->key);
              hop = subghz_keeloq_frame_encrypt(decrypt, man);
              break;
            case KEELOQ_LEARNING_MAGIC_SERIAL_TYPE_3:
              // Magic Serial Type 3 learning
              man = subghz_keeloq_frame_magic_serial_type3_learning(instance->state.frame.serial,
                                                                    manufacture_code->key);
              hop = subghz_keeloq_frame_encrypt(decrypt, man);
              break;
            case KEELOQ_LEARNING_AERF:
              man = subghz_keeloq_frame_learning_aerf(fix, manufacture_code->key);
              /* The decoder undoes this with the round-limited variant, so the
               * encoder has to use the matching limited encryption. */
              hop = subghz_keeloq_frame_encrypt_derived(
                  decrypt, man, KEELOQ_NL_EXTEND_LIMIT_AERF_ENC);
              break;
            case KEELOQ_LEARNING_JCM_GEN2:
              man = subghz_keeloq_frame_learning_jcm_gen2(
                  fix, (uint8_t)instance->state.frame.seed, manufacture_code->key);
              hop = subghz_keeloq_frame_encrypt(decrypt, man);
              break;
            case KEELOQ_LEARNING_STAGNOLI:
              man = subghz_keeloq_frame_learning_stagnoli(fix, manufacture_code->key);
              hop = subghz_keeloq_frame_encrypt(decrypt, man);
              break;
            case KEELOQ_LEARNING_TELCOMA_TABLE_HI: {
              uint32_t telcoma_table[4] = {0};
              if (subghz_keeloq_frame_get_telcoma_table(instance->keystore, telcoma_table)) {
                man = subghz_keeloq_frame_learning_telcoma_table(fix, telcoma_table);
                hop = subghz_keeloq_frame_encrypt(decrypt, man);
              }
              break;
            }
            case KEELOQ_LEARNING_ERREKA:
              man = subghz_keeloq_frame_learning_erreka(
                  fix, instance->state.frame.seed, manufacture_code->key);
              hop = subghz_keeloq_frame_encrypt(decrypt, man);
              break;
            case KEELOQ_LEARNING_PUJOL:
              man = subghz_keeloq_frame_learning_pujol(fix, manufacture_code->key);
              hop = subghz_keeloq_frame_encrypt(decrypt, man);
              break;
            case KEELOQ_LEARNING_SIMPLE_JCM:
              // Simple Learning 8 bit serial
              decrypt = (uint32_t)btn << 28 | (instance->state.frame.serial & 0xFF) << 16 |
                        instance->state.frame.cnt;
              hop = subghz_keeloq_frame_encrypt(decrypt, manufacture_code->key);
              break;
            case KEELOQ_LEARNING_UNKNOWN:
              if (kl_type_en == 1) {
                hop = subghz_keeloq_frame_encrypt(decrypt, manufacture_code->key);
              }
              if (kl_type_en == 2) {
                man = subghz_keeloq_frame_normal_learning(fix, manufacture_code->key);
                hop = subghz_keeloq_frame_encrypt(decrypt, man);
              }
              if (kl_type_en == 3) {
                man = subghz_keeloq_frame_secure_learning(
                    fix, instance->state.frame.seed, manufacture_code->key);
                hop = subghz_keeloq_frame_encrypt(decrypt, man);
              }
              if (kl_type_en == 4) {
                man = subghz_keeloq_frame_magic_xor_type1_learning(instance->state.frame.serial,
                                                                   manufacture_code->key);
                hop = subghz_keeloq_frame_encrypt(decrypt, man);
              }
              break;
          }
          break;
        }
      }
    }
  }
  if (hop || (prog_mode == PROG_MODE_KEELOQ_DEA_MIO) || (prog_mode == PROG_MODE_KEELOQ_BFT) ||
      (prog_mode == PROG_MODE_KEELOQ_ERREKA)) {
    // If we have hop - we will save it to generic data var that will be used later in transmission
    uint64_t yek = (uint64_t)fix << 32 | hop;
    instance->state.frame.data = subghz_bits_reverse_key(yek, instance->state.frame.data_count_bit);
  } // What should happen if seed = 0 in bft programming mode -> collapse of the universe I think :)
  return true; // Always return true
}

static void tx_upload_reserve(subghz_keeloq_tx_t *instance, size_t size) {
  if (instance->upload_max >= size) {
    return;
  }

  instance->state.tx.upload = subghz_workspace_alloc(size * sizeof(subghz_pulse_t));
  instance->upload_max = size;
}

static size_t
tx_encode_to_timings(subghz_keeloq_tx_t *instance, uint8_t btn, bool counter_up, size_t index) {
  SUBGHZ_REQUIRE(index + KEELOQ_UPLOAD_FRAME <= instance->upload_max);
  // Generate new key
  if (!gen_data(instance, btn, counter_up, false)) {
    return 0;
  }

  // Superrollo GW60 (HCS361) has its own framing (Te=450, asymmetric preamble
  // Te/2Te, a 10*Te sync pulse, and a 67-bit frame = 64 payload + VLOW + 2-bit
  // CRC). Timings differ from KeeLoq's, so emit it explicitly.
  if (strcmp(instance->manufacture_name, "Superrollo") == 0) {
    const uint32_t t = 450;
    for (uint8_t i = 0; i < 9; i++) { // preamble: 9x (Te HIGH / 2Te LOW)
      instance->state.tx.upload[index++] = subghz_pulse_make(true, t);
      instance->state.tx.upload[index++] = subghz_pulse_make(false, t * 2);
    }
    instance->state.tx.upload[index++] = subghz_pulse_make(true, t * 10);  // sync HIGH
    instance->state.tx.upload[index++] = subghz_pulse_make(false, t * 10); // sync LOW
    // 2-bit CRC over the 64 payload bits (LSB..MSB) plus VLOW(=1)
    uint64_t w0 = subghz_bits_reverse_key(instance->state.frame.data, 64);
    uint8_t crc0 = 0, crc1 = 0;
    for (uint8_t i = 0; i < 65; i++) {
      uint8_t din = (i < 64) ? (uint8_t)((w0 >> i) & 1) : 1;
      uint8_t nc1 = crc0 ^ din;
      crc0 = (nc1 ^ crc1) & 1;
      crc1 = nc1 & 1;
    }
    // 64 data bits (MSB first) + VLOW + CRC0 + CRC1; PWM 1=Te/2Te, 0=2Te/Te
    for (uint8_t i = 67; i > 0; i--) {
      uint8_t bit = (i > 3)    ? SUBGHZ_BIT(instance->state.frame.data, i - 4)
                    : (i == 3) ? 1
                    : (i == 2) ? crc0
                               : crc1;
      instance->state.tx.upload[index++] = subghz_pulse_make(true, bit ? t : t * 2);
      instance->state.tx.upload[index++] = subghz_pulse_make(false, bit ? t * 2 : t);
    }
    instance->state.tx.upload[index++] = subghz_pulse_make(true, t);       // trailing HIGH
    instance->state.tx.upload[index++] = subghz_pulse_make(false, t * 18); // guard
    return index;
  }

  // Te comes from the file (400 standard, 200 half rate), so a capture replays at the
  // rate it was received at.
  const uint32_t te_short = instance->state.te;
  const uint32_t te_long = instance->state.te * 2;

  uint32_t gap_duration = te_short * 40;
  if ((strcmp(instance->manufacture_name, "Sommer") == 0)) {
    gap_duration = te_short * 29;
  }

  for (uint8_t i = 11; i > 0; i--) {
    instance->state.tx.upload[index++] = subghz_pulse_make(true, te_short);
    instance->state.tx.upload[index++] = subghz_pulse_make(false, te_short);
  }
  instance->state.tx.upload[index++] = subghz_pulse_make(true, te_short);
  instance->state.tx.upload[index++] = subghz_pulse_make(false, te_short * 10);

  for (uint8_t i = instance->state.frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->state.frame.data, i - 1)) {
      instance->state.tx.upload[index++] = subghz_pulse_make(true, te_short);
      instance->state.tx.upload[index++] = subghz_pulse_make(false, te_long);
    } else {
      instance->state.tx.upload[index++] = subghz_pulse_make(true, te_long);
      instance->state.tx.upload[index++] = subghz_pulse_make(false, te_short);
    }
  }
  // +send 2 status bit
  instance->state.tx.upload[index++] = subghz_pulse_make(true, te_short);
  instance->state.tx.upload[index++] = subghz_pulse_make(false, te_long);

  instance->state.tx.upload[index++] = subghz_pulse_make(true, te_short);
  instance->state.tx.upload[index++] = subghz_pulse_make(false, gap_duration);

  return index;
}

static bool build_waveform(subghz_keeloq_tx_t *instance, uint8_t btn) {
  instance->state.tx.size_upload = 0;
  size_t upindex = 0;

  if (counter_mode_is_pack()) {
    // The base counter is not advanced, so every press sends the same pack and pulls
    // the receiver back to the same place
    const subghz_keeloq_resync_pack_t *pack = counter_mode_pack();
    const size_t frames = resync_pack_frames(pack);
    SUBGHZ_REQUIRE(frames <= KEELOQ_UPLOAD_PACK_FRAMES);
    tx_upload_reserve(instance, frames * KEELOQ_UPLOAD_FRAME);
    const uint16_t base_cnt = (uint16_t)instance->state.frame.cnt;
    instance->state.tx.repeat = 1;
    for (uint8_t i = 0; i < pack->count; i++) {
      instance->state.frame.cnt =
          pack->absolute ? pack->frames[i].offset : (uint16_t)(base_cnt + pack->frames[i].offset);
      const uint8_t frame_btn = pack->frames[i].real_btn ? btn : (uint8_t)0x00;
      for (uint8_t r = 0; r < pack->frames[i].repeat; r++) {
        upindex = tx_encode_to_timings(instance, frame_btn, false, upindex);
      }
    }
    // Restore base counter into the key written back to the file
    instance->state.frame.cnt = base_cnt;
    gen_data(instance, btn, false, true);
    instance->state.tx.size_upload = upindex;
    return true;
  } else {
    instance->state.tx.repeat = 3;
    instance->state.tx.size_upload = tx_encode_to_timings(instance, btn, true, upindex);
  }

  return true;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_keeloq_tx_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read_bits(&instance->state.frame, fields, TIMING.frame_bits);
    if (ret != ESP_OK) {
      break;
    }
    if (instance->state.frame.data_count_bit != TIMING.frame_bits) {
      break;
    }

    uint8_t seed_data[sizeof(uint32_t)] = {0};
    for (size_t i = 0; i < sizeof(uint32_t); i++) {
      seed_data[sizeof(uint32_t) - i - 1] = (instance->state.frame.seed >> i * 8) & 0xFF;
    }
    (void)subghz_fields_read_hex(fields, "Seed", seed_data, sizeof(seed_data));
    instance->state.frame.seed =
        (uint32_t)seed_data[0] << 24 | seed_data[1] << 16 | seed_data[2] << 8 | seed_data[3];

    if (!subghz_fields_rewind(fields)) {
      break;
    }
    // Read manufacturer from file
    if (subghz_fields_read_string(fields, "Manufacture", instance->manufacture_from_file)) {
      instance->manufacture_name = instance->manufacture_from_file->text;
      instance->keystore->mfname = instance->manufacture_name;
      // Compatibility fixes for old names in user files
      if (strcmp(instance->manufacture_name, "Sommer(fsk476)") == 0) {
        instance->manufacture_name = "Sommer";
        instance->keystore->mfname = instance->manufacture_name;
        if (!subghz_fields_rewind(fields)) {
          break;
        }
        if (!subghz_fields_update_string(fields, "Manufacture", instance->manufacture_name)) {
          ret = ESP_ERR_INVALID_ARG;
          break;
        }
      }
    }

    if (!subghz_fields_rewind(fields)) {
      break;
    }

    uint32_t tmp_te;
    instance->state.te = TIMING.te_short;
    if (subghz_fields_read_uint32(fields, "TE", &tmp_te, 1)) {
      instance->state.te = te_sanitize(tmp_te);
    }

    if (!subghz_fields_rewind(fields)) {
      break;
    }

    uint32_t tmp_counter_mode;
    if (subghz_fields_read_uint32(fields, "CounterMode", &tmp_counter_mode, 1)) {
      s_keeloq_counter_mode = (uint8_t)tmp_counter_mode;
    } else {
      s_keeloq_counter_mode = 0;
    }

    if (!subghz_fields_rewind(fields)) {
      break;
    }

    check_remote_controller(
        &instance->state.frame, instance->keystore, &instance->manufacture_name);

    subghz_fields_read_uint32(fields, "Repeat", &instance->state.tx.repeat, 1);

    if (!build_waveform(instance, instance->state.frame.btn)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    if (!subghz_fields_rewind(fields)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    uint8_t key_data[sizeof(uint64_t)] = {0};
    for (size_t i = 0; i < sizeof(uint64_t); i++) {
      key_data[sizeof(uint64_t) - i - 1] = (instance->state.frame.data >> (i * 8)) & 0xFF;
    }
    if (!subghz_fields_update_hex(fields, "Key", key_data, sizeof(uint64_t))) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    instance->state.tx.front = 0; // reset before start
    instance->state.tx.is_running = true;
  } while (false);

  return ret;
}

static void reset(void *context) {
  subghz_keeloq_rx_t *instance = context;
  instance->state.rx.parser_step = KEELOQ_RESET;

  instance->keystore->mfname = "";
  instance->keystore->kl_type = 0;
  // Reset seed?
  instance->state.frame.seed = 0;
  // Reset data and header count

  instance->state.frame.data = 0;
  instance->header_count = 0;
  instance->state.te = TIMING.te_short;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_keeloq_rx_t *instance = context;

  switch (instance->state.rx.parser_step) {
    case KEELOQ_RESET:
      // The preamble is accepted at either rate; which one it is gets decided by the
      // sync gap below, so a pulse in the band shared by 400+-180 and 200+-90 does not
      // have to be resolved here. The preamble alone never reports a frame.
      if ((level) && ((DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) ||
                      (DURATION_DIFF(duration, KEELOQ_TE_FAST) < timing_delta(KEELOQ_TE_FAST)))) {
        instance->state.rx.parser_step = KEELOQ_CHECK_PREAMBULA;
        instance->header_count++;
      } else if ((level) && (instance->header_count > 2) &&
                 (DURATION_DIFF(duration, TIMING.te_short * 10) < TIMING.te_delta * 10)) {
        // Superrollo GW60 (HCS361): 10*Te HIGH sync pulse before the sync gap
        instance->state.rx.parser_step = KEELOQ_CHECK_PREAMBULA;
      }
      break;
    case KEELOQ_CHECK_PREAMBULA:
      if ((!level) && ((DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) ||
                       // Superrollo GW60 asymmetric preamble: LOW is 2*Te
                       (DURATION_DIFF(duration, TIMING.te_short * 2) < TIMING.te_delta) ||
                       // half rate preamble LOW
                       (DURATION_DIFF(duration, KEELOQ_TE_FAST) < timing_delta(KEELOQ_TE_FAST)))) {
        instance->state.rx.parser_step = KEELOQ_RESET;
        break;
      }
      if (instance->header_count > 2) {
        // Half rate first, on its own narrow band; otherwise the standard rate on
        // exactly the band it has always accepted.
        uint32_t te = 0;
        if (DURATION_DIFF(duration, KEELOQ_TE_FAST * 10) < KEELOQ_TE_FAST_GAP_DELTA) {
          // The gap is 10*Te by definition, so this measures the encoder's real Te
          // rather than assuming the nominal 200us.
          te = duration / 10;
        } else if ((duration >= KEELOQ_TE_STD_GAP_MIN) &&
                   (duration < ((uint32_t)TIMING.te_short + (uint32_t)TIMING.te_delta) * 10)) {
          te = TIMING.te_short;
        }
        if (te != 0) {
          // Found header
          instance->state.te = te;
          instance->state.rx.parser_step = KEELOQ_SAVE_DURATION;
          instance->state.rx.decode_data = 0;
          instance->state.rx.decode_count_bit = 0;
          break;
        }
      }
      instance->state.rx.parser_step = KEELOQ_RESET;
      instance->header_count = 0;
      break;
    case KEELOQ_SAVE_DURATION:
      if (level) {
        instance->state.rx.te_last = duration;
        instance->state.rx.parser_step = KEELOQ_CHECK_DURATION;
      }
      break;
    case KEELOQ_CHECK_DURATION:
      if (!level) {
        const uint32_t te_delta = timing_delta(instance->state.te);
        const uint32_t period_delta =
            (instance->state.te == TIMING.te_short) ? (te_delta * 2) : ((te_delta * 3) / 2);
        if (duration >= (instance->state.te * 2 + te_delta)) {
          // Found end TX
          instance->state.rx.parser_step = KEELOQ_RESET;
          if ((instance->state.rx.decode_count_bit >= TIMING.frame_bits) &&
              (instance->state.rx.decode_count_bit <= TIMING.frame_bits + 3)) {
            if (instance->state.frame.data != instance->state.rx.decode_data) {
              instance->state.frame.data = instance->state.rx.decode_data;
              instance->state.frame.data_count_bit = TIMING.frame_bits;
              subghz_codec_emit(&instance->state);
            }
            instance->state.rx.decode_data = 0;
            instance->state.rx.decode_count_bit = 0;
            instance->header_count = 0;
          }
          break;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, instance->state.te) < te_delta) &&
                   (DURATION_DIFF(duration, instance->state.te * 2) < te_delta * 2) &&
                   (DURATION_DIFF(instance->state.rx.te_last + duration, instance->state.te * 3) <
                    period_delta)) {
          if (instance->state.rx.decode_count_bit < TIMING.frame_bits) {
            subghz_bits_add_bit(&instance->state.rx, 1);
          } else {
            instance->state.rx.decode_count_bit++;
          }
          instance->state.rx.parser_step = KEELOQ_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, instance->state.te * 2) <
                    te_delta * 2) &&
                   (DURATION_DIFF(duration, instance->state.te) < te_delta) &&
                   (DURATION_DIFF(instance->state.rx.te_last + duration, instance->state.te * 3) <
                    period_delta)) {
          if (instance->state.rx.decode_count_bit < TIMING.frame_bits) {
            subghz_bits_add_bit(&instance->state.rx, 0);
          } else {
            instance->state.rx.decode_count_bit++;
          }
          instance->state.rx.parser_step = KEELOQ_SAVE_DURATION;
        } else {
          instance->state.rx.parser_step = KEELOQ_RESET;
          instance->header_count = 0;
        }
      } else {
        instance->state.rx.parser_step = KEELOQ_RESET;
        instance->header_count = 0;
      }
      break;
  }
}

static inline bool
check_decrypt(subghz_frame_t *instance, uint32_t decrypt, uint8_t btn, uint32_t end_serial) {
  if ((decrypt >> 28 == btn) && (((((uint16_t)(decrypt >> 16)) & 0xFF) == end_serial) ||
                                 ((((uint16_t)(decrypt >> 16)) & 0xFF) == 0))) {
    instance->cnt = decrypt & 0x0000FFFF;

    return true;
  }
  return false;
}
// Centurion specific check
static inline bool
check_decrypt_centurion(subghz_frame_t *instance, uint32_t decrypt, uint8_t btn) {
  if ((decrypt >> 28 == btn) && ((((uint16_t)(decrypt >> 16)) & 0x3FF) == 0x1CE)) {
    instance->cnt = decrypt & 0x0000FFFF;

    return true;
  }
  return false;
}

// Monarch specific check
// Constant discriminator like Centurion, but one of two values - remember which one so
// the encoder can rebuild the same hop
static inline bool check_decrypt_monarch(subghz_frame_t *instance, uint32_t decrypt, uint8_t btn) {
  uint16_t disc = ((uint16_t)(decrypt >> 16)) & 0xFFF;
  if ((decrypt >> 28 == btn) &&
      ((disc == KEELOQ_MONARCH_DISCRIMINATOR_A) || (disc == KEELOQ_MONARCH_DISCRIMINATOR_B))) {
    instance->cnt = decrypt & 0x0000FFFF;
    instance->seed = disc;
    return true;
  }
  return false;
}

// Phantom/Hiland specific check - match the 10 serial bits of the discriminator and keep
// the whole field in seed, the top 2 bits are not derivable from the serial
static inline bool check_decrypt_phantom_hiland(subghz_frame_t *instance,
                                                uint32_t decrypt,
                                                uint8_t btn,
                                                uint32_t fix) {
  uint16_t disc = ((uint16_t)(decrypt >> 16)) & KEELOQ_PHANTOM_HILAND_DISC_MASK;
  if ((decrypt >> 28 == btn) && ((disc & KEELOQ_PHANTOM_HILAND_SERIAL_MASK) ==
                                 (uint16_t)(fix & KEELOQ_PHANTOM_HILAND_SERIAL_MASK))) {
    instance->cnt = decrypt & 0x0000FFFF;
    instance->seed = disc;
    return true;
  }
  return false;
}

// DEA Mio specific check - matches the same 8 serial bits the generic check does, so nothing
// that decoded before stops decoding, but keeps the whole discriminator in seed: the OVR bits
// above the serial are not derivable from it
static inline bool check_decrypt_dea_mio(subghz_frame_t *instance,
                                         uint32_t decrypt,
                                         uint8_t btn,
                                         uint16_t end_serial) {
  uint16_t disc = ((uint16_t)(decrypt >> 16)) & KEELOQ_DEA_MIO_DISC_MASK;
  if ((decrypt >> 28 == btn) &&
      ((disc & KEELOQ_DEA_MIO_MATCH_MASK) == (end_serial & KEELOQ_DEA_MIO_MATCH_MASK))) {
    instance->cnt = decrypt & 0x0000FFFF;
    instance->seed = disc;
    return true;
  }
  return false;
}

// KEY specific check - constant discriminator, same situation as Monarch
static inline bool check_decrypt_key(subghz_frame_t *instance, uint32_t decrypt, uint8_t btn) {
  if ((decrypt >> 28 == btn) &&
      ((((uint16_t)(decrypt >> 16)) & 0xFFF) == KEELOQ_KEY_DISCRIMINATOR)) {
    instance->cnt = decrypt & 0x0000FFFF;
    return true;
  }
  return false;
}

// Pecinin specific check
static inline bool
check_decrypt_pecinin(subghz_frame_t *instance, uint32_t decrypt, uint32_t end_serial) {
  if ((((uint16_t)(decrypt >> 16)) & 0xFFF) == end_serial) {
    instance->cnt = decrypt & 0x0000FFFF;

    return true;
  }
  return false;
}

static uint32_t check_remote_controller_selector(subghz_frame_t *instance,
                                                 uint32_t fix,
                                                 uint32_t hop,
                                                 subghz_keys_t *keystore,
                                                 const char **manufacture_name) {
  // protocol HCS300 uses 10 bits in discriminator, HCS200 uses 8 bits, for backward compatibility,
  // we are looking for the 8-bit pattern HCS300 -> uint16_t end_serial = (uint16_t)(fix & 0x3FF);
  // HCS200 -> uint16_t end_serial = (uint16_t)(fix & 0xFF);

  uint16_t end_serial = (uint16_t)(fix & 0xFF);
  uint8_t btn = (uint8_t)(fix >> 28);
  uint32_t decrypt = 0;
  uint64_t man;
  bool mf_not_set = false;

  // if (mfname == 0x0) {
  //     mfname = "";
  // }

  const char *mfname = keystore->mfname;

  if (strcmp(mfname, "Unknown") == 0) {
    return 0;
  } else if (strcmp(mfname, "") == 0) {
    mf_not_set = true;
  }
  for (subghz_key_t *manufacture_code = keystore->items;
       manufacture_code < keystore->items + keystore->count;
       ++manufacture_code) {
    if (mf_not_set || (strcmp(manufacture_code->name, mfname) == 0)) {
      switch (manufacture_code->type) {
        case KEELOQ_LEARNING_SIMPLE:
          // Simple Learning
          decrypt = subghz_keeloq_frame_decrypt(hop, manufacture_code->key);
          if ((strcmp(manufacture_code->name, "Pecinin") == 0)) {
            if (check_decrypt_pecinin(instance, decrypt, (uint16_t)(fix & 0xFFF))) {
              *manufacture_name = manufacture_code->name;
              keystore->mfname = *manufacture_name;
              // Pecinin does not transmit button code in fix
              instance->btn = decrypt >> 28;
              return decrypt;
            }
          } else if ((strcmp(manufacture_code->name, "KEY") == 0)) {
            if (check_decrypt_key(instance, decrypt, btn)) {
              *manufacture_name = manufacture_code->name;
              keystore->mfname = *manufacture_name;
              return decrypt;
            }
          } else if ((strcmp(manufacture_code->name, "Dea_Mio") == 0)) {
            if (check_decrypt_dea_mio(instance, decrypt, btn, end_serial)) {
              *manufacture_name = manufacture_code->name;
              keystore->mfname = *manufacture_name;
              return decrypt;
            }
          } else {
            if (check_decrypt(instance, decrypt, btn, end_serial)) {
              *manufacture_name = manufacture_code->name;
              keystore->mfname = *manufacture_name;
              return decrypt;
            }
          }
          break;
        case KEELOQ_LEARNING_NORMAL:
          // Normal Learning
          // https://phreakerclub.com/forum/showpost.php?p=43557&postcount=37
          man = subghz_keeloq_frame_normal_learning(fix, manufacture_code->key);
          decrypt = subghz_keeloq_frame_decrypt(hop, man);
          if ((strcmp(manufacture_code->name, "Centurion") == 0)) {
            if (check_decrypt_centurion(instance, decrypt, btn)) {
              *manufacture_name = manufacture_code->name;
              keystore->mfname = *manufacture_name;
              return decrypt;
            }
          } else if ((strcmp(manufacture_code->name, "Monarch") == 0)) {
            if (check_decrypt_monarch(instance, decrypt, btn)) {
              *manufacture_name = manufacture_code->name;
              keystore->mfname = *manufacture_name;
              return decrypt;
            }
          } else if ((strcmp(manufacture_code->name, "Phantom_Hiland") == 0) ||
                     (strcmp(manufacture_code->name, "FAAC_FIX") == 0)) {
            if (check_decrypt_phantom_hiland(instance, decrypt, btn, fix)) {
              *manufacture_name = manufacture_code->name;
              keystore->mfname = *manufacture_name;
              return decrypt;
            }
          } else {
            if (check_decrypt(instance, decrypt, btn, end_serial)) {
              *manufacture_name = manufacture_code->name;
              keystore->mfname = *manufacture_name;
              return decrypt;
            }
          }
          break;
        case KEELOQ_LEARNING_SECURE: {
          bool reset_seed_back = false;
          if ((strcmp(manufacture_code->name, "BFT") == 0)) {
            // Try current seed from file if present
            man = subghz_keeloq_frame_secure_learning(fix, instance->seed, manufacture_code->key);
            decrypt = subghz_keeloq_frame_decrypt(hop, man);
            if (check_decrypt(instance, decrypt, btn, end_serial)) {
              *manufacture_name = manufacture_code->name;
              keystore->mfname = *manufacture_name;
              return decrypt;
            }
            // Try seed from serial
            // if (instance->seed == 0) {
            instance->seed = (fix & 0xFFFFFFF);
            reset_seed_back = true;
            //}
          }
          // Try seed from serial or zero seed
          man = subghz_keeloq_frame_secure_learning(fix, instance->seed, manufacture_code->key);
          decrypt = subghz_keeloq_frame_decrypt(hop, man);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            return decrypt;
          } else {
            if (reset_seed_back)
              instance->seed = 0;
            // Try with zero seed (some strange remotes have been reported to use 0 seed)
            man = subghz_keeloq_frame_secure_learning(fix, instance->seed, manufacture_code->key);
            decrypt = subghz_keeloq_frame_decrypt(hop, man);
            if (check_decrypt(instance, decrypt, btn, end_serial)) {
              *manufacture_name = manufacture_code->name;
              keystore->mfname = *manufacture_name;
              return decrypt;
            }
          }
          break;
        }
        case KEELOQ_LEARNING_MAGIC_XOR_TYPE_1:
          man = subghz_keeloq_frame_magic_xor_type1_learning(fix, manufacture_code->key);
          decrypt = subghz_keeloq_frame_decrypt(hop, man);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            return decrypt;
          }
          break;
        case KEELOQ_LEARNING_MAGIC_SERIAL_TYPE_1:
          man = subghz_keeloq_frame_magic_serial_type1_learning(fix, manufacture_code->key);
          decrypt = subghz_keeloq_frame_decrypt(hop, man);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            return decrypt;
          }
          break;
        case KEELOQ_LEARNING_MAGIC_SERIAL_TYPE_2:
          man = subghz_keeloq_frame_magic_serial_type2_learning(fix, manufacture_code->key);
          decrypt = subghz_keeloq_frame_decrypt(hop, man);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            return decrypt;
          }
          break;
        case KEELOQ_LEARNING_MAGIC_SERIAL_TYPE_3:
          man = subghz_keeloq_frame_magic_serial_type3_learning(fix, manufacture_code->key);
          decrypt = subghz_keeloq_frame_decrypt(hop, man);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            return decrypt;
          }
          break;
        case KEELOQ_LEARNING_AERF:
          man = subghz_keeloq_frame_learning_aerf(fix, manufacture_code->key);
          decrypt = subghz_keeloq_frame_decrypt_derived(hop, man, 0x240u);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            return decrypt;
          }
          decrypt = subghz_keeloq_frame_decrypt_derived(hop, man, 0x210u);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            return decrypt;
          }
          decrypt = subghz_keeloq_frame_decrypt(hop, man);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            return decrypt;
          }
          break;
        case KEELOQ_LEARNING_ERREKA:
          man = subghz_keeloq_frame_learning_erreka(fix, instance->seed, manufacture_code->key);
          decrypt = subghz_keeloq_frame_decrypt(hop, man);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            return decrypt;
          }
          break;
        case KEELOQ_LEARNING_PUJOL:
          man = subghz_keeloq_frame_learning_pujol(fix, manufacture_code->key);
          decrypt = subghz_keeloq_frame_decrypt(hop, man);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            return decrypt;
          }
          break;
        case KEELOQ_LEARNING_SIMPLE_JCM:
          // Simple Learning 8 bit serial
          decrypt = subghz_keeloq_frame_decrypt(hop, manufacture_code->key);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            return decrypt;
          }
          break;
        case KEELOQ_LEARNING_JCM_GEN2:
          // The second input byte is not carried in the packet, brute force it.
          for (uint32_t jcm_seed = 0; jcm_seed < 0x100u; jcm_seed++) {
            man = subghz_keeloq_frame_learning_jcm_gen2(
                fix, (uint8_t)jcm_seed, manufacture_code->key);
            decrypt = subghz_keeloq_frame_decrypt(hop, man);
            if (check_decrypt(instance, decrypt, btn, end_serial)) {
              *manufacture_name = manufacture_code->name;
              keystore->mfname = *manufacture_name;
              instance->seed = jcm_seed;
              return decrypt;
            }
          }
          break;
        case KEELOQ_LEARNING_STAGNOLI:
          man = subghz_keeloq_frame_learning_stagnoli(fix, manufacture_code->key);
          decrypt = subghz_keeloq_frame_decrypt(hop, man);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            return decrypt;
          }
          break;
        case KEELOQ_LEARNING_TELCOMA_TABLE_HI: {
          uint32_t telcoma_table[4] = {0};
          if (!subghz_keeloq_frame_get_telcoma_table(keystore, telcoma_table))
            break;
          man = subghz_keeloq_frame_learning_telcoma_table(fix, telcoma_table);
          decrypt = subghz_keeloq_frame_decrypt(hop, man);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            return decrypt;
          }
          break;
        }
        case KEELOQ_LEARNING_UNKNOWN:
          // Simple Learning
          decrypt = subghz_keeloq_frame_decrypt(hop, manufacture_code->key);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            keystore->kl_type = 1;
            return decrypt;
          }

          // Check for mirrored man
          uint64_t man_rev = 0;
          uint64_t man_rev_byte = 0;
          for (uint8_t i = 0; i < 64; i += 8) {
            man_rev_byte = (uint8_t)(manufacture_code->key >> i);
            man_rev = man_rev | man_rev_byte << (56 - i);
          }

          decrypt = subghz_keeloq_frame_decrypt(hop, man_rev);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            keystore->kl_type = 1;
            return decrypt;
          }

          // ###########################
          //  Normal Learning
          //  https://phreakerclub.com/forum/showpost.php?p=43557&postcount=37
          man = subghz_keeloq_frame_normal_learning(fix, manufacture_code->key);
          decrypt = subghz_keeloq_frame_decrypt(hop, man);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            keystore->kl_type = 2;
            return decrypt;
          }

          // Check for mirrored man
          man = subghz_keeloq_frame_normal_learning(fix, man_rev);
          decrypt = subghz_keeloq_frame_decrypt(hop, man);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            keystore->kl_type = 2;
            return decrypt;
          }

          // Secure Learning
          man = subghz_keeloq_frame_secure_learning(fix, instance->seed, manufacture_code->key);
          decrypt = subghz_keeloq_frame_decrypt(hop, man);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            keystore->kl_type = 3;
            return decrypt;
          }

          // Check for mirrored man
          man = subghz_keeloq_frame_secure_learning(fix, instance->seed, man_rev);
          decrypt = subghz_keeloq_frame_decrypt(hop, man);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            keystore->kl_type = 3;
            return decrypt;
          }

          // Magic xor type1 learning
          man = subghz_keeloq_frame_magic_xor_type1_learning(fix, manufacture_code->key);
          decrypt = subghz_keeloq_frame_decrypt(hop, man);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            keystore->kl_type = 4;
            return decrypt;
          }

          // Check for mirrored man
          man = subghz_keeloq_frame_magic_xor_type1_learning(fix, man_rev);
          decrypt = subghz_keeloq_frame_decrypt(hop, man);
          if (check_decrypt(instance, decrypt, btn, end_serial)) {
            *manufacture_name = manufacture_code->name;
            keystore->mfname = *manufacture_name;
            keystore->kl_type = 4;
            return decrypt;
          }

          break;
      }
    }
  }

  // MF not found
  *manufacture_name = "Unknown";
  keystore->mfname = "Unknown";
  instance->cnt = 0;

  return 0;
}

static uint32_t check_remote_controller(subghz_frame_t *instance,
                                        subghz_keys_t *keystore,
                                        const char **manufacture_name) {
  // Reverse key, split FIX and HOP parts
  uint64_t key = subghz_bits_reverse_key(instance->data, instance->data_count_bit);
  uint32_t key_fix = key >> 32;
  uint32_t key_hop = key & 0x00000000ffffffff;
  static uint16_t s_temp_counter = 0; // Be careful with prog_mode
  uint32_t resdecrypt = 0;

  // If we are in BFT / Aprimatic / Dea_Mio programming mode we will set previous remembered counter
  // and skip mf keys check
  uint8_t prog_mode = s_program_mode;
  if (prog_mode == PROG_MODE_OFF) {
    if (keystore->mfname == 0x0) {
      keystore->mfname = "";
    }
    if (*manufacture_name == 0x0) {
      *manufacture_name = "";
    }

    // Case when we have no mf name means that we are checking for the first time and we have to
    // check all conditions
    if (strlen(keystore->mfname) < 1) {
      // Check key AN-Motors
      if ((key_hop >> 24) == ((key_hop >> 16) & 0x00ff) &&
          (key_fix >> 28) == ((key_hop >> 12) & 0x0f) && (key_hop & 0xFFF) == 0x404) {
        *manufacture_name = "AN-Motors";
        keystore->mfname = *manufacture_name;
        instance->cnt = key_hop >> 16;
      } else if ((key_hop & 0xFFF) == (0x000) && (key_fix >> 28) == ((key_hop >> 12) & 0x0f)) {
        *manufacture_name = "HCS101";
        keystore->mfname = *manufacture_name;
        instance->cnt = key_hop >> 16;
      } else {
        resdecrypt = check_remote_controller_selector(
            instance, key_fix, key_hop, keystore, manufacture_name);
      }
    } else {
      // If we have mfname and its one of AN-Motors or HCS101 we should preform only check for this
      // system
      if (strcmp(keystore->mfname, "AN-Motors") == 0) {
        // Force key to AN-Motors
        *manufacture_name = "AN-Motors";
        keystore->mfname = *manufacture_name;
        instance->cnt = key_hop >> 16;
      } else if (strcmp(keystore->mfname, "HCS101") == 0) {
        // Force key to HCS101
        *manufacture_name = "HCS101";
        keystore->mfname = *manufacture_name;
        instance->cnt = key_hop >> 16;
      } else {
        // Else we have mfname that is not AN-Motors or HCS101 we should check it via default
        // selector
        resdecrypt = check_remote_controller_selector(
            instance, key_fix, key_hop, keystore, manufacture_name);
      }
    }

    s_temp_counter = instance->cnt;
  } else if (prog_mode == PROG_MODE_KEELOQ_BFT) {
    // When we are in prog mode we should fix mfname and apply temp counter
    *manufacture_name = "BFT";
    keystore->mfname = *manufacture_name;
    instance->cnt = s_temp_counter;
  } else if (prog_mode == PROG_MODE_KEELOQ_APRIMATIC) {
    // When we are in prog mode we should fix mfname and apply temp counter
    *manufacture_name = "Aprimatic";
    keystore->mfname = *manufacture_name;
    instance->cnt = s_temp_counter;
  } else if (prog_mode == PROG_MODE_KEELOQ_DEA_MIO) {
    // When we are in prog mode we should fix mfname and apply temp counter
    *manufacture_name = "Dea_Mio";
    keystore->mfname = *manufacture_name;
    instance->cnt = s_temp_counter;
  } else if (prog_mode == PROG_MODE_KEELOQ_ERREKA) {
    // When we are in prog mode we should fix mfname and apply temp counter
    *manufacture_name = "Erreka";
    keystore->mfname = *manufacture_name;
    instance->cnt = s_temp_counter;
  } else {
    // Counter protection
    subghz_workspace_fault();
  }

  // Get serial and button code from FIX part of the key
  instance->serial = key_fix & 0x0FFFFFFF;
  if (strcmp(*manufacture_name, "Pecinin") != 0) {
    instance->btn = key_fix >> 28;
  }
  if (instance->saved_button == 0)
    instance->saved_button = instance->btn;

  return resdecrypt;
}

static esp_err_t save(void *context, subghz_fields_t *fields) {
  subghz_keeloq_rx_t *instance = context;

  esp_err_t res = subghz_frame_write(&instance->state.frame, fields);

  check_remote_controller(&instance->state.frame, instance->keystore, &instance->manufacture_name);

  // Monarch, Phantom/Hiland and Dea_Mio keep their discriminator in seed, so it has to be
  // saved like the BFT seed. Erreka needs its seed kept too, without it the hops cannot be
  // rebuilt.
  if ((strcmp(instance->manufacture_name, "BFT") == 0) ||
      (strcmp(instance->manufacture_name, "Erreka") == 0) ||
      (strcmp(instance->manufacture_name, "Monarch") == 0) ||
      (strcmp(instance->manufacture_name, "Phantom_Hiland") == 0) ||
      (strcmp(instance->manufacture_name, "FAAC_FIX") == 0) ||
      (strcmp(instance->manufacture_name, "Dea_Mio") == 0)) {
    uint8_t seed_data[sizeof(uint32_t)] = {0};
    for (size_t i = 0; i < sizeof(uint32_t); i++) {
      seed_data[sizeof(uint32_t) - i - 1] = (instance->state.frame.seed >> i * 8) & 0xFF;
    }
    if ((res == ESP_OK) && !subghz_fields_write_hex(fields, "Seed", seed_data, sizeof(uint32_t))) {
      res = ESP_ERR_INVALID_ARG;
    }
    instance->state.frame.seed =
        (uint32_t)seed_data[0] << 24 | seed_data[1] << 16 | seed_data[2] << 8 | seed_data[3];
  }

  if ((res == ESP_OK) &&
      !subghz_fields_write_string(fields, "Manufacture", instance->manufacture_name)) {
    res = ESP_ERR_INVALID_ARG;
  }
  // Written only for the half rate, so standard captures keep the exact file layout they
  // have always had and stay readable by older builds.
  uint32_t te_nominal = nominal_te(instance->state.te);
  if ((res == ESP_OK) && (te_nominal != TIMING.te_short)) {
    if (!subghz_fields_write_uint32(fields, "TE", &te_nominal, 1)) {
      res = ESP_ERR_INVALID_ARG;
    }
  }
  return res;
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_keeloq_rx_t *instance = context;
  esp_err_t res = ESP_ERR_INVALID_ARG;
  do {
    if (ESP_OK != subghz_frame_read(&instance->state.frame, fields)) {
      break;
    }
    if (instance->state.frame.data_count_bit != TIMING.frame_bits) {
      break;
    }

    uint8_t seed_data[sizeof(uint32_t)] = {0};
    for (size_t i = 0; i < sizeof(uint32_t); i++) {
      seed_data[sizeof(uint32_t) - i - 1] = (instance->state.frame.seed >> i * 8) & 0xFF;
    }
    (void)subghz_fields_read_hex(fields, "Seed", seed_data, sizeof(seed_data));
    instance->state.frame.seed =
        (uint32_t)seed_data[0] << 24 | seed_data[1] << 16 | seed_data[2] << 8 | seed_data[3];

    if (!subghz_fields_rewind(fields)) {
      break;
    }
    // Read manufacturer from file
    if (subghz_fields_read_string(fields, "Manufacture", instance->manufacture_from_file)) {
      instance->manufacture_name = instance->manufacture_from_file->text;
      instance->keystore->mfname = instance->manufacture_name;
      // Compatibility fixes for old names in user files
      if (strcmp(instance->manufacture_name, "Sommer(fsk476)") == 0) {
        instance->manufacture_name = "Sommer";
        instance->keystore->mfname = instance->manufacture_name;
        if (!subghz_fields_rewind(fields)) {
          break;
        }
        if (!subghz_fields_update_string(fields, "Manufacture", instance->manufacture_name)) {
          res = ESP_ERR_INVALID_ARG;
          break;
        }
      }
    }

    if (!subghz_fields_rewind(fields)) {
      break;
    }

    uint32_t tmp_te;
    instance->state.te = TIMING.te_short;
    if (subghz_fields_read_uint32(fields, "TE", &tmp_te, 1)) {
      instance->state.te = te_sanitize(tmp_te);
    }

    if (!subghz_fields_rewind(fields)) {
      break;
    }

    uint32_t tmp_counter_mode;
    if (subghz_fields_read_uint32(fields, "CounterMode", &tmp_counter_mode, 1)) {
      s_keeloq_counter_mode = (uint8_t)tmp_counter_mode;
    } else {
      s_keeloq_counter_mode = 0;
    }

    if (!subghz_fields_rewind(fields)) {
      break;
    }

    res = ESP_OK;
  } while (false);

  return res;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_keeloq_rx_t *instance = context;

  uint32_t hopdecrypt = 0;
  // Try to get decrypt for display if mf is known, if not it will be 0 and display will be without
  // decrypt part since it might come already decrypted like in HCS101 or AN-Motors Or we might have
  // Unknown MF
  hopdecrypt = check_remote_controller(
      &instance->state.frame, instance->keystore, &instance->manufacture_name);

  uint32_t code_found_hi = instance->state.frame.data >> 32;
  uint32_t code_found_lo = instance->state.frame.data & 0x00000000ffffffff;

  uint64_t code_found_reverse =
      subghz_bits_reverse_key(instance->state.frame.data, instance->state.frame.data_count_bit);
  uint32_t code_found_reverse_hi = code_found_reverse >> 32;
  uint32_t code_found_reverse_lo = code_found_reverse & 0x00000000ffffffff;

  // Allow button edit

  const char *bit_suffix = (nominal_te(instance->state.te) == KEELOQ_TE_FAST) ? "b HR" : "bit";

  if (strcmp(instance->manufacture_name, "AN-Motors") == 0) {
    // No counter only pseudo counter

    subghz_text_cat_printf(output,
                           "%s %d%s\r\n"
                           "Key:%08lX%08lX\r\n"
                           "Fix:0x%08lX PsCn:%04lX\r\n"
                           "Hop:0x%08lX    Btn:%01X\r\n"
                           "MF:%s",
                           instance->state.frame.protocol_name,
                           instance->state.frame.data_count_bit,
                           bit_suffix,
                           code_found_hi,
                           code_found_lo,
                           code_found_reverse_hi,
                           instance->state.frame.cnt,
                           code_found_reverse_lo,
                           instance->state.frame.btn,
                           instance->manufacture_name);
  } else if (strcmp(instance->manufacture_name, "HCS101") == 0) {
    // Counter is present but not encrypted

    subghz_text_cat_printf(output,
                           "%s %d%s\r\n"
                           "Key:%08lX%08lX\r\n"
                           "Fix:0x%08lX    Cnt:%04lX\r\n"
                           "Hop:0x%08lX    Btn:%01X\r\n"
                           "MF:%s",
                           instance->state.frame.protocol_name,
                           instance->state.frame.data_count_bit,
                           bit_suffix,
                           code_found_hi,
                           code_found_lo,
                           code_found_reverse_hi,
                           instance->state.frame.cnt,
                           code_found_reverse_lo,
                           instance->state.frame.btn,
                           instance->manufacture_name);
  } else if ((strcmp(instance->manufacture_name, "BFT") == 0) ||
             (strcmp(instance->manufacture_name, "Erreka") == 0)) {
    uint8_t prog_mode = s_program_mode;
    if ((prog_mode == PROG_MODE_KEELOQ_BFT) || (prog_mode == PROG_MODE_KEELOQ_ERREKA)) {
      subghz_text_cat_printf(output,
                             "%s %d%s\r\n"
                             "Key:%08lX%08lX\r\n"
                             "Fix:0x%08lX    Cnt:%04lX\r\n"
                             "Hop:0x%08lX    Btn:%01X\r\n"
                             "MF:%s PRG Sd:%08lX",
                             instance->state.frame.protocol_name,
                             instance->state.frame.data_count_bit,
                             bit_suffix,
                             code_found_hi,
                             code_found_lo,
                             code_found_reverse_hi,
                             instance->state.frame.cnt,
                             code_found_reverse_lo,
                             instance->state.frame.btn,
                             instance->manufacture_name,
                             instance->state.frame.seed);
    } else {
      subghz_text_cat_printf(output,
                             "%s %d%s\r\n"
                             "Key:%08lX%08lX\r\n"
                             "Fix:0x%08lX    Cnt:%04lX\r\n"
                             "Hop:0x%08lX    Btn:%01X\r\n"
                             "MF:%s Sd:%08lX",
                             instance->state.frame.protocol_name,
                             instance->state.frame.data_count_bit,
                             bit_suffix,
                             code_found_hi,
                             code_found_lo,
                             code_found_reverse_hi,
                             instance->state.frame.cnt,
                             hopdecrypt,
                             instance->state.frame.btn,
                             instance->manufacture_name,
                             instance->state.frame.seed);
    }
  } else if ((strcmp(instance->manufacture_name, "Phantom_Hiland") == 0) ||
             (strcmp(instance->manufacture_name, "FAAC_FIX") == 0) ||
             (strcmp(instance->manufacture_name, "Dea_Mio") == 0)) {
    // Ds: the discriminator, whose top 2 bits are not derivable from the serial

    subghz_text_cat_printf(output,
                           "%s %d%s\r\n"
                           "Key:%08lX%08lX\r\n"
                           "Fix:0x%08lX    Cnt:%04lX\r\n"
                           "Hop:0x%08lX    Btn:%01X\r\n"
                           "MF:%s Ds:%03lX",
                           instance->state.frame.protocol_name,
                           instance->state.frame.data_count_bit,
                           bit_suffix,
                           code_found_hi,
                           code_found_lo,
                           code_found_reverse_hi,
                           instance->state.frame.cnt,
                           hopdecrypt,
                           instance->state.frame.btn,
                           instance->manufacture_name,
                           instance->state.frame.seed);
  } else if (strcmp(instance->manufacture_name, "Unknown") == 0) {
    // No counter info with unknown MF
    instance->state.frame.cnt = 0x0;

    subghz_text_cat_printf(output,
                           "%s %d%s\r\n"
                           "Key:%08lX%08lX\r\n"
                           "Fix:0x%08lX    Cnt:????\r\n"
                           "Hop:0x%08lX    Btn:%01X\r\n"
                           "MF:%s",
                           instance->state.frame.protocol_name,
                           instance->state.frame.data_count_bit,
                           bit_suffix,
                           code_found_hi,
                           code_found_lo,
                           code_found_reverse_hi,
                           code_found_reverse_lo,
                           instance->state.frame.btn,
                           instance->manufacture_name);
  } else {
    subghz_text_cat_printf(output,
                           "%s %d%s\r\n"
                           "Key:%08lX%08lX\r\n"
                           "Fix:0x%08lX    Cnt:%04lX\r\n"
                           "Hop:0x%08lX    Btn:%01X\r\n"
                           "MF:%s",
                           instance->state.frame.protocol_name,
                           instance->state.frame.data_count_bit,
                           bit_suffix,
                           code_found_hi,
                           code_found_lo,
                           code_found_reverse_hi,
                           instance->state.frame.cnt,
                           hopdecrypt,
                           instance->state.frame.btn,
                           instance->manufacture_name);
  }
}

static void init_rx(void *context, subghz_keys_t *keys) {
  subghz_keeloq_rx_t *instance = context;
  instance->keystore = keys;
  instance->manufacture_from_file = subghz_text_alloc();
  instance->state.te = TIMING.te_short;

  s_program_mode = PROG_MODE_OFF;
}

static void init_tx(void *context, subghz_keys_t *keys) {
  subghz_keeloq_tx_t *instance = context;
  s_program_mode = PROG_MODE_OFF;
  instance->keystore = keys;
  instance->manufacture_from_file = subghz_text_alloc();
  instance->upload_max = KEELOQ_UPLOAD_FRAME;
  instance->state.te = TIMING.te_short;
}

const subghz_codec_ops_t g_subghz_keeloq = {
    .decoder_size = sizeof(subghz_keeloq_rx_t),
    .init_rx = init_rx,
    .encoder_size = sizeof(subghz_keeloq_tx_t),
    .capacity = KEELOQ_UPLOAD_FRAME,
    .repeat = 3,
    .init_tx = init_tx,
    .reset = reset,
    .feed = feed,
    .save = save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
