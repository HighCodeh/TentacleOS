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

#include "nfc_flipper_file.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void fixture(const char *path, const char *type, int blocks, int fault) {
  FILE *f = fopen(path, "w");
  assert(f);
  fprintf(f, "# Fixture\r\nFiletype: Flipper NFC device\r\nVersion: 4\r\n"
          "Device type: Mifare Classic\nUID: 04 11 22 33 44 55 66\n"
          "ATQA: 00 44\nSAK: 08\nMifare Classic type: %s\nData format version: 2\n", type);
  for (int block = 0; block < blocks; block++) {
    if (fault == 1 && block == 2) continue;
    fprintf(f, "Block %d:", fault == 2 && block == 2 ? 0 : block);
    for (int byte = 0; byte < 16; byte++) {
      if (fault == 3 && block == 2 && byte == 0) fprintf(f, " ??");
      else fprintf(f, " %02X", (block + byte) & 255);
    }
    fputc('\n', f);
  }
  if (fault == 4) fprintf(f, "Version: 4\n");
  if (fault == 5) fprintf(f, "Block 256: 00\n");
  if (fault == 6) {
    /* A valid field padded beyond the data-line capacity must still fail. */
    for (int i = 0; i < 300; i++) fputc(' ', f);
    fprintf(f, "Version: 4");
    fputc('\n', f);
  }
  assert(fclose(f) == 0);
}

int main(int argc, char **argv) {
  assert(argc == 2);
  mfc_emu_card_data_t card;
  const char *types[] = {"MINI", "1K", "4K"};
  const int sizes[] = {20, 64, 256};
  const int sectors[] = {5, 16, 40};
  for (int t = 0; t < 3; t++) {
    fixture(argv[1], types[t], sizes[t], 0);
    assert(nfc_flipper_file_load_classic(argv[1], &card) == ESP_OK);
    assert(card.total_blocks == sizes[t] && card.sector_count == sectors[t]);
    assert(card.uid_len == 7 && card.uid[6] == 0x66);
    assert(card.atqa[0] == 0x44 && card.atqa[1] == 0);
    mfc_emu_card_data_t without_comments = card;
    FILE *comments = fopen(argv[1], "a");
    assert(comments);
    fprintf(comments, "  # ");
    for (int i = 0; i < 400; i++) fputc('A', comments);
    fprintf(comments, "Version: 99\r\n# ");
    for (int i = 0; i < 300; i++) fputc('B', comments);
    assert(fclose(comments) == 0);
    assert(nfc_flipper_file_load_classic(argv[1], &card) == ESP_OK);
    assert(!memcmp(&card, &without_comments, sizeof(card)));
    for (int s = 0; s < sectors[t]; s++) {
      int trailer = s < 32 ? s * 4 + 3 : 128 + (s - 32) * 16 + 15;
      assert(card.keys[s].key_a[0] == (uint8_t)trailer);
      assert(card.keys[s].key_b[0] == (uint8_t)(trailer + 10));
    }
    assert(nfc_flipper_file_save_classic(argv[1], &card) != ESP_OK);
    assert(remove(argv[1]) == 0);
    assert(nfc_flipper_file_save_classic(argv[1], &card) == ESP_OK);
    mfc_emu_card_data_t roundtrip;
    assert(nfc_flipper_file_load_classic(argv[1], &roundtrip) == ESP_OK);
    assert(!memcmp(&card, &roundtrip, sizeof(card)));
    for (int fault = 1; fault <= 6; fault++) {
      fixture(argv[1], types[t], sizes[t], fault);
      assert(nfc_flipper_file_load_classic(argv[1], &card) != ESP_OK);
      mfc_emu_card_data_t zero = {0};
      assert(!memcmp(&card, &zero, sizeof(card)));
    }
  }
  fixture(argv[1], "1K", 65, 0);
  assert(nfc_flipper_file_load_classic(argv[1], &card) != ESP_OK);
  fixture(argv[1], "1K EV1", 72, 0);
  assert(nfc_flipper_file_load_classic(argv[1], &card) != ESP_OK);
  fixture(argv[1], "1K", 64, 0);
  FILE *oversized_comment = fopen(argv[1], "a");
  assert(oversized_comment);
  fputs("# ", oversized_comment);
  for (int i = 0; i < 100000; i++) fputc('A', oversized_comment);
  assert(fclose(oversized_comment) == 0);
  assert(nfc_flipper_file_load_classic(argv[1], &card) != ESP_OK);
  assert(nfc_flipper_file_load_classic(NULL, &card) == ESP_ERR_INVALID_ARG);
  char binary_path[512];
  assert(snprintf(binary_path, sizeof(binary_path), "%s.bin", argv[1]) < (int)sizeof(binary_path));
  for (size_t length = 1023; length <= 1025; ++length) {
    FILE *binary = fopen(binary_path, "wb");
    assert(binary);
    for (size_t index = 0; index < length; ++index)
      assert(fputc((int)(index & 255), binary) != EOF);
    assert(fclose(binary) == 0);
    memset(&card, 0xa5, sizeof(card));
    esp_err_t error = nfc_flipper_file_load_classic_dump(binary_path, &card);
    if (length != 1024) {
      assert(error == ESP_ERR_INVALID_SIZE);
      mfc_emu_card_data_t zero = {0};
      assert(memcmp(&card, &zero, sizeof(card)) == 0);
    } else {
      assert(error == ESP_OK && card.uid_len == 4 && card.uid[3] == 3);
      assert(card.total_blocks == 64 && card.sector_count == 16 && card.sak == 8);
      for (int sector = 0; sector < 16; ++sector) {
        assert(card.keys[sector].key_a[0] == (uint8_t)((sector * 4 + 3) * 16));
        assert(card.keys[sector].key_b[0] == (uint8_t)((sector * 4 + 3) * 16 + 10));
        assert(card.keys[sector].key_a_known && card.keys[sector].key_b_known);
      }
    }
  }
  fixture(argv[1], "1K", 64, 0);
  assert(nfc_flipper_file_load_classic_dump(argv[1], &card) == ESP_OK);
  assert(card.uid_len == 7);
  assert(nfc_flipper_file_load_classic_dump(NULL, &card) == ESP_ERR_INVALID_ARG);
  assert(nfc_flipper_file_load_classic_dump(binary_path, NULL) == ESP_ERR_INVALID_ARG);
  assert(remove(binary_path) == 0);
  puts("Classic .nfc: Mini/1K/4K, geometry, UID, ATQA, malformed and incomplete files passed");
}
