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
#include "subghz_protocol_registry.h"
#include "subghz_protocol_serializer.h"

#include <assert.h>

#define TEST_KEY UINT64_C(0x0123456789ABCDEF)
#define TEST_AES_SIZE 16U

static esp_err_t verify_platform(void *context) {
  assert(subghz_workspace_run(verify_platform, context) == ESP_ERR_INVALID_STATE);
  size_t count = SIZE_MAX;
  int32_t pulse = 1;
  char description[] = "stale";
  subghz_data_t result = {.bit_count = 1};
  assert(subghz_protocol_registry_encode_fields("", &pulse, 1, &count) == ESP_ERR_INVALID_STATE);
  assert(count == 0);
  assert(subghz_protocol_registry_describe("", description, sizeof(description)) == ESP_ERR_INVALID_STATE);
  assert(description[0] == '\0');
  assert(subghz_codec_decode_named(NULL, &pulse, 1, &result) == ESP_ERR_INVALID_STATE);
  assert(result.bit_count == 1 && result.protocol_name == NULL);
  const char *path = context;
  subghz_keys_t *store = subghz_keys_alloc();
  assert(subghz_keys_load(store, path));
  assert(store->count == 2);
  assert(store->items[0].key == TEST_KEY);
  assert(store->items[0].type == 1);
  assert(strcmp(store->items[0].name, "Fixture") == 0);
  assert(store->items[1].key == TEST_KEY);
  const subghz_codec_t *nice = subghz_codec_find("Nice FloR-S");
  assert(nice != NULL);
  subghz_codec_state_t *state = subghz_workspace_alloc(nice->ops->decoder_size);
  subghz_fields_t *fields = subghz_workspace_alloc(sizeof(*fields));
  state->frame = (subghz_frame_t){.protocol_name = nice->protocol.name,
                                 .data_count_bit = 72,
                                 .data = TEST_KEY,
                                 .data_2 = UINT64_C(0x100000021)};
  assert(nice->ops->save(state, fields) == ESP_OK);
  assert(strcmp(fields->text, "Protocol: Nice FloR-S\nBit: 72\n"
                              "Key: 01 23 45 67 89 AB CD EF\nData: 33\n") == 0);
  static const uint8_t key[TEST_AES_SIZE] = {0};
  static const uint8_t plain[TEST_AES_SIZE] = {0};
  static const uint8_t expected[TEST_AES_SIZE] = {
    0x66,0xe9,0x4b,0xd4,0xef,0x8a,0x2c,0x3b,0x88,0x4c,0xfa,0x59,0xca,0x34,0x2b,0x2e};
  uint8_t cipher[TEST_AES_SIZE], recovered[TEST_AES_SIZE];
  assert(subghz_keys_aes128_ecb_encrypt(key, plain, cipher));
  assert(memcmp(cipher, expected, TEST_AES_SIZE) == 0);
  assert(subghz_keys_aes128_ecb_decrypt(key, cipher, recovered));
  assert(memcmp(plain, recovered, TEST_AES_SIZE) == 0);
  return ESP_OK;
}

static esp_err_t exhaust_arena(void *context) {
  (void)context;
  subghz_workspace_alloc(SIZE_MAX);
  return ESP_OK;
}

void test_codec_workspace(const char *path) {
  FILE *file = fopen(path, "w");
  assert(file != NULL);
  assert(fputs("Manufacturer: Fixture\nKey (Hex): 0123456789ABCDEF\nType: 1\n"
               "0123456789ABCDEF:2:Fixture2\n", file) >= 0);
  assert(fclose(file) == 0);
  assert(subghz_workspace_run(verify_platform, (void *)path) == ESP_OK);
  assert(subghz_workspace_run(exhaust_arena, NULL) == ESP_ERR_NO_MEM);
  assert(subghz_workspace_run(verify_platform, (void *)path) == ESP_OK);
  uint8_t data[sizeof("Fixture") - 1];
  assert(subghz_keys_raw_get_data(path, strlen("Manufacturer: "), data, sizeof(data)));
  assert(memcmp(data, "Fixture", sizeof(data)) == 0);
  assert(!subghz_keys_raw_get_data(path, SIZE_MAX, data, sizeof(data)));
  file = fopen(path, "w");
  assert(file != NULL && fputs("Filetype: fixture\n", file) >= 0);
  assert(fclose(file) == 0);
  assert(!subghz_keys_raw_get_data(path, 0, data, sizeof(data)));
  assert(remove(path) == 0);
  assert(!subghz_keys_raw_get_data(path, 0, data, sizeof(data)));
}

// Frozen against the pre-migration implementation (1ffe8b90) without optional assets.
typedef struct {
  const char *name;
  unsigned bits;
  bool can_encode;
  bool is_dynamic;
  esp_err_t encode_error;
  size_t count;
  uint32_t waveform;
  esp_err_t describe_error;
  uint32_t description;
  esp_err_t decode_error;
  uint32_t fields;
} codec_vector_t;

static const codec_vector_t VECTORS[] = {
    {"GateTX", 24, true, false, ESP_OK, 50, 0xAF6707DBU,
     ESP_OK, 0x4D11DDC8U, ESP_OK, 0x60E7C1E6U},
    {"KeeLoq", 64, true, true, ESP_OK, 468, 0x30ADC745U,
     ESP_OK, 0x662BCA0FU, ESP_OK, 0xDEA28393U},
    {"Nice FLO", 12, true, false, ESP_OK, 26, 0xC294E109U,
     ESP_OK, 0x996FD62AU, ESP_OK, 0x42AB544EU},
    {"CAME", 12, true, false, ESP_OK, 26, 0xE46A08ADU,
     ESP_OK, 0x3C97C192U, ESP_OK, 0xAB126D82U},
    {"Prastel", 42, true, true, ESP_OK, 86, 0x413B731DU,
     ESP_OK, 0x86859B06U, ESP_OK, 0x6699384CU},
    {"Faac SLH", 64, true, true, ESP_ERR_INVALID_ARG, 0, 0x811C9DC5U,
     ESP_ERR_INVALID_ARG, 0x811C9DC5U, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"Nice FloR-S", 52, true, true, ESP_OK, 1728, 0x6CB644C5U,
     ESP_OK, 0x09232512U, ESP_OK, 0x77862AC2U},
    {"CAME TWEE", 54, true, false, ESP_OK, 1316, 0x66FB3A99U,
     ESP_OK, 0xD3A748DFU, ESP_OK, 0x64FAD07DU},
    {"CAME Atomo", 62, true, true, ESP_OK, 762, 0x216028ADU,
     ESP_OK, 0x9AD29FBCU, ESP_OK, 0x63014B5DU},
    {"Nero Sketch", 40, true, false, ESP_OK, 178, 0xF5404237U,
     ESP_OK, 0xD6A7C425U, ESP_OK, 0x8400358FU},
    {"iDo 117/111", 48, false, true, ESP_ERR_NOT_SUPPORTED, 0, 0x811C9DC5U,
     ESP_OK, 0xE8997C84U, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"Hormann HSM", 44, true, false, ESP_OK, 1801, 0xFB18CD3FU,
     ESP_OK, 0xB480BB1CU, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"Nero Radio", 56, true, false, ESP_OK, 212, 0xE7087003U,
     ESP_OK, 0xDCC69BAFU, ESP_OK, 0xA57276A9U},
    {"Somfy Telis", 56, true, true, ESP_OK, 328, 0xB410BFCAU,
     ESP_OK, 0xC6B731D0U, ESP_OK, 0x2261E7EFU},
    {"Somfy Keytis", 80, true, true, ESP_OK, 416, 0xBBBB8FDEU,
     ESP_ERR_INVALID_ARG, 0x811C9DC5U, ESP_OK, 0x254661C3U},
    {"Princeton", 24, true, false, ESP_OK, 50, 0x955C2907U,
     ESP_OK, 0x3F0C2053U, ESP_OK, 0x7B5AB436U},
    {"Linear", 10, true, false, ESP_OK, 20, 0xBA080689U,
     ESP_OK, 0x48B309D1U, ESP_OK, 0xA796FF4BU},
    {"Security+ 2.0", 62, true, true, ESP_ERR_INVALID_ARG, 0, 0x811C9DC5U,
     ESP_ERR_INVALID_ARG, 0x811C9DC5U, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"Security+ 1.0", 21, true, true, ESP_ERR_INVALID_ARG, 0, 0x811C9DC5U,
     ESP_ERR_INVALID_ARG, 0x811C9DC5U, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"MegaCode", 24, true, false, ESP_OK, 48, 0x79A5813DU,
     ESP_OK, 0x747C5EE1U, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"Holtek", 40, true, false, ESP_OK, 82, 0x03B54E7BU,
     ESP_OK, 0xD3ABFDF7U, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"Cham_Code", 10, true, false, ESP_ERR_INVALID_ARG, 0, 0x811C9DC5U,
     ESP_OK, 0x40123BE3U, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"Power Smart", 64, true, false, ESP_OK, 961, 0x87503C42U,
     ESP_OK, 0xD8653A87U, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"Marantec", 49, true, false, ESP_OK, 90, 0xCC1EA725U,
     ESP_OK, 0x56E2672EU, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"BETT", 18, true, false, ESP_OK, 36, 0x0CFF7DC5U,
     ESP_OK, 0x6F5DFD49U, ESP_OK, 0x06317EBFU},
    {"Doitrand", 37, true, false, ESP_OK, 76, 0x641213A5U,
     ESP_OK, 0x69B997F1U, ESP_OK, 0x16F7073AU},
    {"Phoenix_V2", 52, true, true, ESP_OK, 106, 0x23F6D723U,
     ESP_OK, 0x9752B7D8U, ESP_OK, 0xEC380975U},
    {"Honeywell Sec", 64, true, false, ESP_OK, 120, 0x704C284DU,
     ESP_OK, 0xDECBF8E3U, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"Honeywell", 48, true, false, ESP_OK, 98, 0xB1C4360DU,
     ESP_OK, 0xA6F2A105U, ESP_OK, 0xEF747766U},
    {"Magellan", 32, true, false, ESP_OK, 96, 0x7331F1EDU,
     ESP_OK, 0xEF07BBC3U, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"Intertechno_V3", 32, true, false, ESP_OK, 132, 0x06631B35U,
     ESP_OK, 0x7E9B5B34U, ESP_OK, 0xC06B071FU},
    {"Clemsa", 18, true, false, ESP_OK, 36, 0x0E0A00B6U,
     ESP_OK, 0xE78CE48DU, ESP_OK, 0x1783C153U},
    {"Ansonic", 12, true, false, ESP_OK, 26, 0xDE7E19EFU,
     ESP_OK, 0x499E911FU, ESP_OK, 0xA187498FU},
    {"SMC5326", 25, true, false, ESP_OK, 52, 0x99F525C9U,
     ESP_OK, 0xAC89C1ACU, ESP_OK, 0x75354766U},
    {"Holtek_HT12X", 12, true, false, ESP_OK, 26, 0x9F67EC2BU,
     ESP_OK, 0x711F7607U, ESP_OK, 0x3F98EE58U},
    {"LinearDelta3", 8, true, false, ESP_OK, 16, 0xB6C86FCDU,
     ESP_OK, 0x1D921BC5U, ESP_OK, 0xB883E0C9U},
    {"Dooya", 40, true, false, ESP_OK, 83, 0x4E6B2572U,
     ESP_OK, 0x7EED66D9U, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"Alutech AT-4N", 72, true, true, ESP_ERR_INVALID_ARG, 0, 0x811C9DC5U,
     ESP_ERR_INVALID_ARG, 0x811C9DC5U, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"KingGates Stylo4k", 89, true, true, ESP_ERR_INVALID_RESPONSE, 0, 0x811C9DC5U,
     ESP_OK, 0x46BDCA2DU, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"BinRAW", 0, true, false, ESP_OK, 1, 0x26F57B25U,
     ESP_OK, 0x129AE5E6U, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"Mastercode", 36, true, false, ESP_OK, 72, 0x12C84F85U,
     ESP_OK, 0xF14297E8U, ESP_OK, 0x46228C99U},
    {"X10", 32, false, true, ESP_ERR_NOT_SUPPORTED, 0, 0x811C9DC5U,
     ESP_OK, 0xCF1B202CU, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"Hormann BiSecur", 176, true, true, ESP_OK, 331, 0xCB00D587U,
     ESP_OK, 0x48B95229U, ESP_OK, 0xC5EE7055U},
    {"Legrand", 18, true, false, ESP_OK, 36, 0x72D5BBE5U,
     ESP_OK, 0x95885E2FU, ESP_OK, 0x1E5A57B4U},
    {"Dickert_MAHS", 36, true, false, ESP_OK, 74, 0x9E9A53FDU,
     ESP_OK, 0xDBBFCE3AU, ESP_OK, 0xDF3CC8E2U},
    {"GangQi", 34, true, false, ESP_OK, 68, 0x62E3BCCDU,
     ESP_OK, 0x33A9C3EAU, ESP_OK, 0xBB1F5E19U},
    {"Marantec24", 24, true, false, ESP_OK, 48, 0x386DC2E5U,
     ESP_OK, 0x33C681FEU, ESP_OK, 0x8877EEA2U},
    {"Hollarm", 42, true, false, ESP_OK, 84, 0x61C6FC5DU,
     ESP_OK, 0x25663B09U, ESP_OK, 0x14016080U},
    {"Hay21", 21, true, true, ESP_OK, 42, 0x56D06739U,
     ESP_OK, 0x456ABB48U, ESP_OK, 0xF7691E11U},
    {"Revers_RB2", 64, true, false, ESP_OK, 122, 0x309CF039U,
     ESP_OK, 0x1649D2C0U, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"Feron", 32, true, false, ESP_OK, 66, 0x393D3FD3U,
     ESP_OK, 0x529BBFACU, ESP_OK, 0x4C622EDEU},
    {"Roger", 28, true, false, ESP_OK, 56, 0xEA33AC3DU,
     ESP_OK, 0x7B9FFA7CU, ESP_OK, 0x4020EBECU},
    {"Elplast", 18, true, false, ESP_OK, 36, 0x848FD697U,
     ESP_OK, 0x5ABBAB34U, ESP_OK, 0x4226409FU},
    {"Treadmill37", 37, true, false, ESP_OK, 74, 0x15E0AFC9U,
     ESP_OK, 0x12DDB750U, ESP_OK, 0x8B3221B3U},
    {"Beninca ARC", 128, true, true, ESP_OK, 774, 0xA8CE6279U,
     ESP_OK, 0x416FC9FAU, ESP_OK, 0x0273AB5FU},
    {"Jarolift", 72, true, true, ESP_ERR_INVALID_RESPONSE, 0, 0x811C9DC5U,
     ESP_OK, 0x884B816BU, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"Ditec GOL4", 54, true, true, ESP_OK, 110, 0xD467B275U,
     ESP_OK, 0xB45A84F9U, ESP_OK, 0xE5F2D10DU},
    {"Doorbell32", 32, true, false, ESP_OK, 660, 0x9FCF7EE5U,
     ESP_OK, 0x62184B0AU, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"KeyFinder", 24, true, false, ESP_OK, 56, 0x6277CA55U,
     ESP_OK, 0x0BF3E327U, ESP_OK, 0xF46A3884U},
    {"KeyFinder2", 11, true, false, ESP_OK, 22, 0x947E5155U,
     ESP_OK, 0x71500D45U, ESP_OK, 0x738A21FAU},
    {"Nord ICE", 33, true, false, ESP_OK, 132, 0x00CE6EA5U,
     ESP_OK, 0x070C0261U, ESP_OK, 0x4EA42DE3U},
    {"Allstar Firefly", 18, true, false, ESP_OK, 36, 0x279E887DU,
     ESP_OK, 0xD9AE2A2FU, ESP_OK, 0xB4889442U},
    {"Telcoma/Cardin EDGE", 32, true, false, ESP_OK, 349, 0xCD9232EFU,
     ESP_OK, 0x5E246254U, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"Cardin S508", 128, false, true, ESP_ERR_NOT_SUPPORTED, 0, 0x811C9DC5U,
     ESP_OK, 0x994EE5E4U, ESP_ERR_NOT_FOUND, 0x811C9DC5U},
    {"Freezer", 24, true, false, ESP_OK, 50, 0x9903BC0FU,
     ESP_OK, 0xC83D0742U, ESP_OK, 0x2ADD6F10U},
    {"Faac TM", 12, true, false, ESP_OK, 26, 0x51482CC5U,
     ESP_OK, 0x278B0FA5U, ESP_OK, 0x0C697AB1U},
    {"Proteco", 24, true, false, ESP_OK, 50, 0xC271E2B1U,
     ESP_OK, 0x9EB639D1U, ESP_OK, 0x8D4E77A5U},
    {"BelKorn", 118, true, true, ESP_OK, 360, 0x041124FCU,
     ESP_OK, 0x848D7B28U, ESP_OK, 0xE1AAD013U},
};

#define FNV_OFFSET 2166136261U
#define FNV_PRIME 16777619U
#define VECTOR_CAPACITY 8192U
#define VECTOR_REPEATS 4U

static void check_codec_roundtrip(const char *name,
                                  const char *fields,
                                  unsigned bits,
                                  const char *required_field) {
  const subghz_codec_t *codec = subghz_codec_find(name);
  assert(codec != NULL && codec->protocol.encode != NULL && codec->ops->format_bits == NULL);
  int32_t pulses[8192];
  int32_t replay[8192];
  size_t count = 0;
  esp_err_t encode_status =
      subghz_protocol_registry_encode_fields(fields, pulses, SUBGHZ_COUNT_OF(pulses), &count);
  assert(encode_status == ESP_OK);
  assert(count > 0);
  subghz_data_t result = {0};
  assert(subghz_codec_decode_named(name, pulses, count, &result) == ESP_OK);
  assert(result.protocol_name != NULL && strcmp(result.protocol_name, name) == 0);
  assert(result.bit_count == bits && !result.is_format_only && result.key_text[0] != '\0');
  assert(strstr(result.protocol_fields, required_field) != NULL);
  size_t replay_count = 0;
  assert(subghz_protocol_registry_encode_fields(result.protocol_fields,
                                                replay,
                                                SUBGHZ_COUNT_OF(replay),
                                                &replay_count) == ESP_OK);
  assert(replay_count > 0);
  subghz_data_t replay_result = {0};
  assert(subghz_codec_decode_named(name, replay, replay_count, &replay_result) == ESP_OK);
  assert(replay_result.bit_count == result.bit_count);
  char description[512];
  esp_err_t describe_status =
      subghz_protocol_registry_describe(result.protocol_fields, description, sizeof(description));
  assert(describe_status == ESP_OK);
  assert(strstr(description, name) != NULL);
}

static void test_codec_roundtrips(void) {
  static const char PPA_FIELDS[] =
      "Protocol: PPA\nBit: 56\nKey: 00 04 8D 16 5A BC DE F8\n";
  static const char HOLTEK_FIELDS[] =
      "Protocol: Holtek_HT6P20B\nBit: 28\nKey: 00 00 00 00 08 D1 59 D5\nTE: 500\n";
  static const char STAR_FIELDS[] =
      "Protocol: Star Line\nBit: 64\nKey: 01 23 45 67 89 AB CD EF\n";
  static const char KIA_FIELDS[] =
      "Protocol: KIA Seed\nBit: 61\nKey: 10 12 34 23 45 67 85 AA\n";
  static const char SCHER_FIELDS[] =
      "Protocol: Scher-Khan\nBit: 51\nKey: 01 55 55 55 55 55 55\n";
  static const char SCHER_WIDE_FIELDS[] =
      "Protocol: Scher-Khan\nBit: 81\nKey: 00 55 55 55 55 55 55 55 55 55 55\n";
  static const char POCSAG_FIELDS[] =
      "Protocol: POCSAG\nBit: 32\nKey: 00 00 00 00 7C D2 15 D8\n"
      "Baud: 1200\nRIC: 12345\nFunction: 3\nMessage: HIGHBOY\n";
  check_codec_roundtrip("PPA", PPA_FIELDS, 56, "Serial:");
  check_codec_roundtrip("Holtek_HT6P20B", HOLTEK_FIELDS, 28, "Serial:");
  check_codec_roundtrip("Star Line", STAR_FIELDS, 64, "Fix:");
  check_codec_roundtrip("KIA Seed", KIA_FIELDS, 61, "Serial:");
  check_codec_roundtrip("Scher-Khan", SCHER_FIELDS, 51, "Type:");
  check_codec_roundtrip("Scher-Khan", SCHER_WIDE_FIELDS, 81, "Type:");
  check_codec_roundtrip("POCSAG", POCSAG_FIELDS, 32, "Message: HIGHBOY");
  puts("PASS: six decoded payloads and TX round-trips, including Scher-Khan wide keys");
}

static uint32_t fingerprint(const char *text) {
  uint32_t hash = FNV_OFFSET;
  while (*text)
    hash = (hash ^ (uint8_t)*text++) * FNV_PRIME;
  return hash;
}

static void test_bin_raw_segments(void) {
  // The first two right-aligned fragments join to form one byte, 0xB6.
  const char *fields = "Protocol: BinRAW\nBit: 16\nTE: 350\n"
                       "Bit_RAW: 3\nData_RAW: 05\nBit_RAW: 5\nData_RAW: 16\n"
                       "Bit_RAW: 8\nData_RAW: 81\n";
  const int32_t expected[] = {350, -350, 700, -350, 700, -350, 350, -2100, 350};
  int32_t pulses[160];
  char description[128];
  size_t count = SIZE_MAX;
  assert(subghz_protocol_registry_describe(fields, description, sizeof(description)) == ESP_OK);
  assert(strstr(description, "BinRAW 16bit") && strstr(description, "Te:350us"));
  assert(subghz_protocol_registry_encode_fields(fields, pulses, SUBGHZ_COUNT_OF(expected) - 1,
                                                &count) == ESP_ERR_INVALID_SIZE);
  assert(count == 0);
  assert(subghz_protocol_registry_encode_fields(fields, pulses, SUBGHZ_COUNT_OF(expected),
                                                &count) == ESP_OK);
  assert(count == SUBGHZ_COUNT_OF(expected) && memcmp(pulses, expected, sizeof(expected)) == 0);

  const char *missing_te = "Protocol: BinRAW\nBit: 8\nBit_RAW: 8\nData_RAW: AA\n";
  assert(subghz_protocol_registry_describe(missing_te, description, sizeof(description)) ==
         ESP_ERR_INVALID_ARG);
  assert(description[0] == '\0');
  assert(subghz_protocol_registry_encode_fields(missing_te, pulses, SUBGHZ_COUNT_OF(pulses),
                                                &count) == ESP_ERR_INVALID_ARG);
  assert(count == 0);

  for (size_t i = 0; i < SUBGHZ_COUNT_OF(pulses); ++i)
    pulses[i] = i % 2 == 0 ? 250 : -250;
  subghz_data_t result = {.bit_count = UINT16_MAX};
  assert(subghz_codec_decode_named("BinRAW", pulses, 127, &result) == ESP_ERR_NOT_FOUND);
  assert(result.bit_count == UINT16_MAX);
  assert(subghz_codec_decode_named("BinRAW", pulses, SUBGHZ_COUNT_OF(pulses), &result) == ESP_OK);
  assert(result.bit_count == SUBGHZ_COUNT_OF(pulses) && result.te_us == 250);
  assert(strstr(result.protocol_fields, "Bit_RAW: 160\nData_RAW: AA AA") != NULL);
  int32_t replay[SUBGHZ_COUNT_OF(pulses)];
  assert(subghz_protocol_registry_encode_fields(result.protocol_fields, replay,
                                                SUBGHZ_COUNT_OF(replay), &count) == ESP_OK);
  assert(count == SUBGHZ_COUNT_OF(pulses) && memcmp(pulses, replay, sizeof(pulses)) == 0);

  // Repeated gaps delimit identical 66-bit segments, each starting with the gap.
  int32_t burst[512];
  for (size_t i = 0; i < SUBGHZ_COUNT_OF(burst); ++i)
    burst[i] = i % 32 == 31 ? -5000 : (i % 2 == 0 ? 250 : -500);
  assert(subghz_codec_decode_named("BinRAW", burst, SUBGHZ_COUNT_OF(burst), &result) == ESP_OK);
  assert(result.bit_count == 66 && result.te_us == 250);
  assert(subghz_protocol_registry_encode_fields(result.protocol_fields, replay,
                                                SUBGHZ_COUNT_OF(replay), &count) == ESP_OK);
  assert(count == 32 && replay[0] == -5000);
  assert(memcmp(replay + 1, burst, (count - 1) * sizeof(*replay)) == 0);
}

void test_codec_vectors(void) {
  test_bin_raw_segments();
  int32_t pulse = INT32_MIN;
  subghz_data_t result = {.bit_count = 1};
  assert(subghz_codec_decode_named(NULL, &pulse, 1, &result) == ESP_ERR_INVALID_ARG);
  assert(result.bit_count == 1);
  pulse = 0;
  assert(subghz_codec_decode_named(NULL, &pulse, 1, &result) == ESP_ERR_INVALID_ARG);
  pulse = 1;
  assert(subghz_codec_decode_named("Unknown", &pulse, 1, &result) == ESP_ERR_NOT_FOUND);
  assert(subghz_codec_decode_named(NULL, &pulse, SIZE_MAX, &result) == ESP_ERR_INVALID_ARG);
  char oversized[SUBGHZ_FIELDS_CAPACITY + 1];
  memset(oversized, 'X', sizeof(oversized) - 1);
  oversized[sizeof(oversized) - 1] = '\0';
  size_t output_count = SIZE_MAX;
  assert(subghz_protocol_registry_encode_fields(oversized, &pulse, 1, &output_count) ==
         ESP_ERR_INVALID_SIZE);
  assert(output_count == 0 && pulse == 1);
  char description[512];
  const char *short_key = "Protocol: Hormann BiSecur\nBit: 176\nKey: 00 01 02 03 04 05 06 07\n";
  assert(subghz_protocol_registry_describe(short_key, description, sizeof(description)) ==
         ESP_ERR_INVALID_ARG);
  const char *long_key = "Protocol: Princeton\nBit: 24\nKey: 00 01 02 03 04 05 06 07 08\n";
  assert(subghz_protocol_registry_describe(long_key, description, sizeof(description)) ==
         ESP_ERR_INVALID_ARG);
  const char *x10_short = "Protocol: X10\nBit: 32\nKey: 00 01 02\n";
  const char *x10_long = "Protocol: X10\nBit: 32\nKey: 00 01 02 03 04 05 06 07 08\n";
  assert(subghz_protocol_registry_describe(x10_short, description, sizeof(description)) ==
         ESP_ERR_INVALID_ARG);
  assert(description[0] == '\0');
  assert(subghz_protocol_registry_describe(x10_long, description, sizeof(description)) ==
         ESP_ERR_INVALID_ARG);
  assert(description[0] == '\0');
  assert(subghz_protocol_registry_describe("Protocol: X10\nBit: 33\nKey: 00\n",
                                           description, sizeof(description)) == ESP_OK);
  assert(strstr(description, "X10 33bit") != NULL);
  assert(subghz_codec_count() == SUBGHZ_COUNT_OF(VECTORS) + 6U);
  test_codec_roundtrips();
  assert(subghz_codec_at(subghz_codec_count()) == NULL);
  for (size_t i = 0; i < SUBGHZ_COUNT_OF(VECTORS); ++i) {
    const codec_vector_t *vector = &VECTORS[i];
    const subghz_codec_t *codec = subghz_codec_at(i);
    assert(codec != NULL && strcmp(codec->protocol.name, vector->name) == 0);
    assert(codec->is_dynamic == vector->is_dynamic);
    assert(codec->protocol.decode != NULL && codec->ops->feed != NULL);
    assert((codec->protocol.encode != NULL) == vector->can_encode);
    assert((codec->ops->prepare != NULL || codec->ops->build != NULL) == vector->can_encode);
    assert(codec->ops->load != NULL || codec->ops->timing != NULL);
    assert(codec->ops->build == NULL || codec->ops->timing != NULL);
    assert(&codec->protocol == subghz_protocol_registry_get_by_name(vector->name));
    const char *key = vector->bits == 176
        ? "50 01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F 10 11 12 13 14 15"
        : "00 00 00 00 00 00 00 A5";
    char fields[512];
    snprintf(fields, sizeof(fields), "Protocol: %s\nBit: %u\nKey: %s\nTE: 350\n"
             "Guard_time: 30\nData: 00 00 00 00 00 00 00 00\n", vector->name, vector->bits, key);
    int32_t pulses[VECTOR_CAPACITY * VECTOR_REPEATS];
    size_t count = SIZE_MAX;
    esp_err_t status = subghz_protocol_registry_encode_fields(fields, pulses, VECTOR_CAPACITY, &count);
    uint32_t waveform = FNV_OFFSET;
    for (size_t j = 0; j < count; ++j)
      waveform = (waveform ^ (uint32_t)pulses[j]) * FNV_PRIME;
    char description[1024];
    esp_err_t details = subghz_protocol_registry_describe(fields, description, sizeof(description));
    if (count != 0) {
      for (size_t j = 1; j < VECTOR_REPEATS; ++j)
        memcpy(pulses + j * count, pulses, count * sizeof(*pulses));
    } else {
      for (size_t j = 0; j < 128; ++j)
        pulses[j] = (j % 2 == 0) ? 350 : -1050;
    }
    subghz_data_t result = {0};
    size_t length = count ? count * VECTOR_REPEATS : 128;
    esp_err_t rx = subghz_codec_decode_named(vector->name, pulses, length, &result);
    if (status != vector->encode_error || count != vector->count || waveform != vector->waveform ||
        details != vector->describe_error || fingerprint(description) != vector->description ||
        rx != vector->decode_error || fingerprint(result.protocol_fields) != vector->fields) {
      fprintf(stderr, "%s mismatch: encode %d, %zu pulses %08X, describe %d %08X, decode %d %08X\n",
              vector->name, status, count, waveform, details, fingerprint(description), rx,
              fingerprint(result.protocol_fields));
      assert(false);
    }
    subghz_data_t data = {.bit_count = UINT16_MAX};
    assert(codec->protocol.decode(pulses, length, &data) == (rx == ESP_OK));
    subghz_data_t automatic = {.bit_count = UINT16_MAX};
    assert(subghz_protocol_registry_decode_all(pulses, length, &automatic) == (rx == ESP_OK));
    if (rx != ESP_OK) {
      assert(data.bit_count == UINT16_MAX && automatic.bit_count == UINT16_MAX);
      continue;
    }
    assert(strcmp(data.protocol_name, vector->name) == 0);
    assert(strcmp(data.protocol_fields, result.protocol_fields) == 0);
    assert(data.bit_count == result.bit_count && data.raw_value == result.raw_value);
    // Two synthetic bursts also match an earlier entry in the original registry.
    const char *winner = vector->name;
    uint32_t expected = vector->fields;
    if (strcmp(vector->name, "Freezer") == 0) {
      winner = "CAME";
      expected = 0x3EE6B5C3U;
    } else if (strcmp(vector->name, "Faac TM") == 0) {
      winner = "Holtek_HT12X";
      expected = 0xAD86166AU;
    }
    assert(strcmp(automatic.protocol_name, winner) == 0);
    assert(fingerprint(automatic.protocol_fields) == expected);
  }
}
