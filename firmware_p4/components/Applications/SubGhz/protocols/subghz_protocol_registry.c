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

#include "subghz_protocol_registry.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "flipper_subghz.h"

_Static_assert(SUBGHZ_PROTOCOL_FIELDS_SIZE == FLIPPER_SUBGHZ_FIELDS_SIZE,
               "Protocol field capacity mismatch");
_Static_assert(SUBGHZ_KEY_TEXT_SIZE == FLIPPER_SUBGHZ_KEY_SIZE, "Protocol key capacity mismatch");

#define FIELD_TEXT_SIZE  384U
#define DEFAULT_TE_US    350U
#define DEFAULT_GUARD    30U
#define SELFTEST_PULSES  256U
#define SELFTEST_REPEATS 4U
static const char *TAG = "PROTOCOL_REGISTRY";

static bool
decode_named(const char *name, const int32_t *pulses, size_t count, subghz_data_t *out_data) {
  if (out_data == NULL)
    return false;
  flipper_subghz_result_t *result =
      heap_caps_calloc(1, sizeof(*result), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (result == NULL) {
    ESP_LOGE(TAG, "Cannot allocate decoded fields");
    return false;
  }
  esp_err_t error = flipper_subghz_decode_named(name, pulses, count, result);
  if (error == ESP_OK) {
    memset(out_data, 0, sizeof(*out_data));
    out_data->protocol_name = result->name;
    out_data->bit_count = result->bits;
    out_data->raw_value = (uint32_t)result->key;
    out_data->serial = (uint32_t)result->key;
    memcpy(out_data->key_text, result->key_text, sizeof(out_data->key_text));
    memcpy(out_data->protocol_fields, result->fields, sizeof(out_data->protocol_fields));
    const char *te = strstr(result->fields, "\nTE: ");
    const char *guard = strstr(result->fields, "\nGuard_time: ");
    if (te != NULL)
      out_data->te_us = (uint32_t)strtoul(te + strlen("\nTE: "), NULL, 10);
    if (guard != NULL)
      out_data->guard_time = (uint32_t)strtoul(guard + strlen("\nGuard_time: "), NULL, 10);
  }
  free(result);
  return error == ESP_OK;
}

static size_t encode(const subghz_data_t *data, int32_t *pulses, size_t capacity) {
  if (data == NULL || data->protocol_name == NULL)
    return 0;
  char fields[FIELD_TEXT_SIZE];
  const char *text = data->protocol_fields;
  if (text[0] == '\0') {
    if (data->bit_count > 32)
      return 0;
    int length = snprintf(
        fields,
        sizeof(fields),
        "Protocol: %s\nBit: %u\nKey: 00 00 00 00 %02X %02X %02X %02X\nTE: %lu\nGuard_time: %lu\n",
        data->protocol_name,
        (unsigned)data->bit_count,
        (unsigned)(data->raw_value >> 24),
        (unsigned)((data->raw_value >> 16) & 255),
        (unsigned)((data->raw_value >> 8) & 255),
        (unsigned)(data->raw_value & 255),
        (unsigned long)(data->te_us ? data->te_us : DEFAULT_TE_US),
        (unsigned long)(data->guard_time ? data->guard_time : DEFAULT_GUARD));
    if (length < 0 || (size_t)length >= sizeof(fields))
      return 0;
    text = fields;
  }
  size_t count = 0;
  return subghz_protocol_registry_encode_fields(text, pulses, capacity, &count) == ESP_OK ? count
                                                                                          : 0;
}

// Order is observable when multiple protocols recognize the same pulse train.
#define PROTOCOLS(ENTRY)                                       \
  ENTRY(gate_tx, "GateTX", false, encode)                      \
  ENTRY(keeloq, "KeeLoq", true, encode)                        \
  ENTRY(nice_flo, "Nice FLO", false, encode)                   \
  ENTRY(came, "CAME", false, encode)                           \
  ENTRY(prastel, "Prastel", true, encode)                      \
  ENTRY(faac_slh, "Faac SLH", true, encode)                    \
  ENTRY(nice_flor_s, "Nice FloR-S", true, encode)              \
  ENTRY(came_twee, "CAME TWEE", false, encode)                 \
  ENTRY(came_atomo, "CAME Atomo", true, encode)                \
  ENTRY(nero_sketch, "Nero Sketch", false, encode)             \
  ENTRY(ido, "iDo 117/111", true, NULL)                        \
  ENTRY(hormann, "Hormann HSM", false, encode)                 \
  ENTRY(nero_radio, "Nero Radio", false, encode)               \
  ENTRY(somfy_telis, "Somfy Telis", true, encode)              \
  ENTRY(somfy_keytis, "Somfy Keytis", true, encode)            \
  ENTRY(princeton, "Princeton", false, encode)                 \
  ENTRY(linear, "Linear", false, encode)                       \
  ENTRY(secplus_v2, "Security+ 2.0", true, encode)             \
  ENTRY(secplus_v1, "Security+ 1.0", true, encode)             \
  ENTRY(megacode, "MegaCode", false, encode)                   \
  ENTRY(holtek, "Holtek", false, encode)                       \
  ENTRY(chamb_code, "Cham_Code", false, encode)                \
  ENTRY(power_smart, "Power Smart", false, encode)             \
  ENTRY(marantec, "Marantec", false, encode)                   \
  ENTRY(bett, "BETT", false, encode)                           \
  ENTRY(doitrand, "Doitrand", false, encode)                   \
  ENTRY(phoenix_v2, "Phoenix_V2", true, encode)                \
  ENTRY(honeywell, "Honeywell Sec", false, encode)             \
  ENTRY(honeywell_wdb, "Honeywell", false, encode)             \
  ENTRY(magellan, "Magellan", false, encode)                   \
  ENTRY(intertechno_v3, "Intertechno_V3", false, encode)       \
  ENTRY(clemsa, "Clemsa", false, encode)                       \
  ENTRY(ansonic, "Ansonic", false, encode)                     \
  ENTRY(smc5326, "SMC5326", false, encode)                     \
  ENTRY(holtek_th12x, "Holtek_HT12X", false, encode)           \
  ENTRY(linear_delta3, "LinearDelta3", false, encode)          \
  ENTRY(dooya, "Dooya", false, encode)                         \
  ENTRY(alutech_at_4n, "Alutech AT-4N", true, encode)          \
  ENTRY(kinggates_stylo_4k, "KingGates Stylo4k", true, encode) \
  ENTRY(bin_raw, "BinRAW", false, encode)                      \
  ENTRY(mastercode, "Mastercode", false, encode)               \
  ENTRY(x10, "X10", true, NULL)                                \
  ENTRY(hormann_bisecur, "Hormann BiSecur", true, encode)      \
  ENTRY(legrand, "Legrand", false, encode)                     \
  ENTRY(dickert_mahs, "Dickert_MAHS", false, encode)           \
  ENTRY(gangqi, "GangQi", false, encode)                       \
  ENTRY(marantec24, "Marantec24", false, encode)               \
  ENTRY(hollarm, "Hollarm", false, encode)                     \
  ENTRY(hay21, "Hay21", true, encode)                          \
  ENTRY(revers_rb2, "Revers_RB2", false, encode)               \
  ENTRY(feron, "Feron", false, encode)                         \
  ENTRY(roger, "Roger", false, encode)                         \
  ENTRY(elplast, "Elplast", false, encode)                     \
  ENTRY(treadmill37, "Treadmill37", false, encode)             \
  ENTRY(beninca_arc, "Beninca ARC", true, encode)              \
  ENTRY(jarolift, "Jarolift", true, encode)                    \
  ENTRY(ditec_gol4, "Ditec GOL4", true, encode)                \
  ENTRY(doorbell32, "Doorbell32", false, encode)               \
  ENTRY(keyfinder, "KeyFinder", false, encode)                 \
  ENTRY(keyfinder2, "KeyFinder2", false, encode)               \
  ENTRY(nord_ice, "Nord ICE", false, encode)                   \
  ENTRY(allstar_firefly, "Allstar Firefly", false, encode)     \
  ENTRY(telcoma_edge, "Telcoma/Cardin EDGE", false, encode)    \
  ENTRY(cardin_s508, "Cardin S508", true, NULL)                \
  ENTRY(freezer, "Freezer", false, encode)                     \
  ENTRY(faac_tm, "Faac TM", false, encode)                     \
  ENTRY(proteco, "Proteco", false, encode)                     \
  ENTRY(belkorn, "BelKorn", true, encode)

#define DECLARE_CODEC(id, label, dynamic, encoder)                                        \
  static bool decode_##id(const int32_t *pulses, size_t count, subghz_data_t *out_data) { \
    return decode_named(label, pulses, count, out_data);                                  \
  }
PROTOCOLS(DECLARE_CODEC)
#undef DECLARE_CODEC

#define REGISTER_CODEC(id, label, dynamic, encoder) {label, decode_##id, encoder},

static const subghz_protocol_t REGISTERED_PROTOCOLS[] = {PROTOCOLS(REGISTER_CODEC)};
#undef REGISTER_CODEC
#undef PROTOCOLS
#define REGISTERED_PROTOCOLS_COUNT (sizeof(REGISTERED_PROTOCOLS) / sizeof(REGISTERED_PROTOCOLS[0]))

void subghz_protocol_registry_init(void) {}

bool subghz_protocol_registry_decode_all(const int32_t *pulses,
                                         size_t count,
                                         subghz_data_t *out_data) {
  return decode_named(NULL, pulses, count, out_data);
}

const subghz_protocol_t *subghz_protocol_registry_get_by_name(const char *name) {
  if (name == NULL)
    return NULL;
  for (size_t i = 0; i < REGISTERED_PROTOCOLS_COUNT; ++i) {
    if (strcmp(name, REGISTERED_PROTOCOLS[i].name) == 0)
      return &REGISTERED_PROTOCOLS[i];
  }
  return NULL;
}

size_t subghz_protocol_registry_encode(const char *name,
                                       const subghz_data_t *data,
                                       int32_t *out,
                                       size_t capacity) {
  const subghz_protocol_t *protocol = subghz_protocol_registry_get_by_name(name);
  if (data == NULL || protocol == NULL || protocol->encode == NULL || data->protocol_name == NULL ||
      strcmp(name, data->protocol_name) != 0)
    return 0;
  return protocol->encode(data, out, capacity);
}

esp_err_t subghz_protocol_registry_encode_fields(const char *fields,
                                                 int32_t *pulses,
                                                 size_t capacity,
                                                 size_t *out_count) {
  return flipper_subghz_encode(fields, pulses, capacity, out_count);
}

esp_err_t subghz_protocol_registry_describe(const char *fields, char *out_text, size_t capacity) {
  return flipper_subghz_describe(fields, out_text, capacity);
}

bool subghz_protocol_registry_selftest(char *report, size_t report_len) {
  int32_t *pulses =
      heap_caps_calloc(SELFTEST_PULSES, sizeof(*pulses), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  subghz_data_t *data = heap_caps_calloc(1, sizeof(*data), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  bool passed = false;
  if (pulses == NULL || data == NULL) {
    ESP_LOGE(TAG, "Cannot allocate self-test workspace");
    goto cleanup;
  }
  data->protocol_name = "Princeton";
  data->bit_count = 24;
  data->raw_value = 0x108FA1;
  size_t count = encode(data, pulses, SELFTEST_PULSES / SELFTEST_REPEATS);
  if (count == 0)
    goto cleanup;
  for (size_t i = 1; i < SELFTEST_REPEATS; ++i)
    memcpy(pulses + count * i, pulses, count * sizeof(*pulses));
  passed = decode_named("Princeton", pulses, count * SELFTEST_REPEATS, data) &&
           data->raw_value == 0x108FA1 && data->bit_count == 24;
cleanup:
  free(data);
  free(pulses);
  if (report != NULL && report_len != 0)
    snprintf(report, report_len, "Princeton codec round-trip: %s", passed ? "PASS" : "FAIL");
  return passed;
}
