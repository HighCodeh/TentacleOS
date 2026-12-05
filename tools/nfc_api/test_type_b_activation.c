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

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <limits.h>

#define HB_NFC_OK 0
#define HB_NFC_ERR_PARAM -1
#define HB_NFC_ERR_PROTOCOL -2
#define HB_NFC_ERR_NO_CARD -3
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
#define nfc_log_hex(...) ((void)0)
typedef int hb_nfc_err_t;
/* TYPES */
typedef struct {
  nfc_iso14443b_data_t card;
  uint8_t slot;
} iso14443b_anticoll_entry_t;
/* CONSTANTS */
static uint8_t s_tcl_pcd_block_num;
static uint8_t reply[32], command[32];
static int reply_len;
static size_t command_len, calls;
typedef struct {
  uint8_t tx[32], rx[32];
  size_t tx_len, rx_len;
} exchange_step_t;
static exchange_step_t sequence[18];
static size_t sequence_count, sequence_cursor;
static uint16_t iso14443b_crc16(const uint8_t *data, size_t len);
static bool iso14443b_check_crc(const uint8_t *data, size_t len);
static int nfc_poller_transceive(const uint8_t *tx, size_t length, bool crc,
                                uint8_t *rx, size_t capacity, size_t minimum, int timeout) {
  assert(crc && minimum == 1 && timeout > 0);
  assert(length <= sizeof(command));
  memcpy(command, tx, length);
  command_len = length;
  calls++;
  if (sequence_count) {
    assert(sequence_cursor < sequence_count);
    const exchange_step_t *step = &sequence[sequence_cursor++];
    assert(step->tx_len == length && memcmp(step->tx, tx, length) == 0);
    assert(step->rx_len <= capacity);
    memcpy(rx, step->rx, step->rx_len);
    return (int)step->rx_len;
  }
  if (reply_len <= 0) return reply_len;
  assert((size_t)reply_len <= capacity);
  memcpy(rx, reply, (size_t)reply_len);
  return reply_len;
}
/* PRODUCTION */
static void response(const uint8_t *data, size_t length) {
  assert(length + 2 <= sizeof(reply));
  memcpy(reply, data, length);
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < length; i++) {
    crc ^= data[i];
    for (unsigned bit = 0; bit < 8; bit++)
      crc = (crc >> 1) ^ ((crc & 1U) ? 0x8408U : 0U);
  }
  crc = (uint16_t)~crc;
  reply[length] = (uint8_t)crc;
  reply[length + 1] = (uint8_t)(crc >> 8);
  reply_len = (int)length + 2;
}
static void enqueue(const uint8_t *tx, size_t tx_len, const uint8_t *rx, size_t rx_len) {
  assert(sequence_count < sizeof(sequence) / sizeof(sequence[0]));
  exchange_step_t *step = &sequence[sequence_count++];
  assert(tx_len <= sizeof(step->tx));
  memcpy(step->tx, tx, tx_len);
  step->tx_len = tx_len;
  step->rx_len = 0;
  if (rx_len) {
    response(rx, rx_len);
    memcpy(step->rx, reply, (size_t)reply_len);
    step->rx_len = (size_t)reply_len;
  }
}
static void test_chaining(void) {
  nfc_iso14443b_data_t card = {.prot_info = {0, 0x01, 0x40}};
  uint8_t command_data[14] = {0}, out[8], first[14] = {0x12};
  const uint8_t ack[] = {0xA2}, last[] = {0x03, 0}, success[] = {0x03, 0x90, 0};
  sequence_count = sequence_cursor = 0;
  s_tcl_pcd_block_num = 0;
  enqueue(first, sizeof(first), ack, sizeof(ack));
  enqueue(last, sizeof(last), success, sizeof(success));
  assert(iso14443b_tcl_transceive(&card, command_data, sizeof(command_data), out, sizeof(out), 30) == 2);
  assert(sequence_cursor == 2 && out[0] == 0x90 && out[1] == 0);
  puts("PASS: Type B chained TX accepts PICC ACK with current block number");
}
static void test_wtx(void) {
  nfc_iso14443b_data_t card = {.prot_info = {0, 0x81, 0x40}};
  const uint8_t apdu[] = {0, 0xB0, 0, 0, 1};
  const uint8_t command_data[] = {0x02, 0, 0xB0, 0, 0, 1};
  const uint8_t invalid[] = {0xC2, 2}, wtx[] = {0xF2, 2}, success[] = {0x02, 0x90, 0};
  uint8_t out[8];
  sequence_count = sequence_cursor = 0;
  s_tcl_pcd_block_num = 0;
  enqueue(command_data, sizeof(command_data), invalid, sizeof(invalid));
  enqueue(wtx, sizeof(wtx), success, sizeof(success));
  assert(iso14443b_tcl_transceive(&card, apdu, sizeof(apdu), out, sizeof(out), 30) == 0);
  assert(sequence_cursor == 1);
  for (unsigned pcb = 0; pcb < 256; pcb++)
    assert(iso_dep_is_wtx((uint8_t)pcb) == (pcb == 0xF2));
  sequence_count = sequence_cursor = 0;
  s_tcl_pcd_block_num = 0;
  enqueue(command_data, sizeof(command_data), wtx, sizeof(wtx));
  enqueue(wtx, sizeof(wtx), success, sizeof(success));
  assert(iso14443b_tcl_transceive(&card, apdu, sizeof(apdu), out, sizeof(out), 30) == 2);
  assert(sequence_cursor == 2 && out[0] == 0x90 && out[1] == 0);
  puts("PASS: Type B WTX excludes DESELECT and reserved S-blocks");
}
static void test_anticollision(void) {
  const uint8_t atqb[] = {0x50, 0x11, 0x22, 0x33, 0x44, 0xAA, 0xBB, 0xCC,
                         0xDD, 0x00, 0x81, 0x40};
  const uint8_t request[] = {0x05, 0, 4};
  uint8_t last_atqb[sizeof(atqb)];
  memcpy(last_atqb, atqb, sizeof(atqb));
  last_atqb[1] = 0x88;
  sequence_count = sequence_cursor = 0;
  enqueue(request, sizeof(request), atqb, sizeof(atqb));
  for (unsigned slot = 1; slot < 16; slot++) {
    uint8_t marker = (uint8_t)((slot << 4) | 5);
    enqueue(&marker, 1, slot == 15 ? last_atqb : NULL, slot == 15 ? sizeof(atqb) : 0);
  }
  iso14443b_anticoll_entry_t found[2] = {0};
  assert(iso14443b_anticoll(0, 16, found, 2) == 2);
  assert(sequence_cursor == 16 && found[0].slot == 0 && found[1].slot == 15);
  assert(found[0].card.pupi[0] == 0x11 && found[1].card.pupi[0] == 0x88);
  puts("PASS: Type B 16-slot REQB and all 15 slot markers");
}
int main(void) {
  const char *selected = getenv("NFCB_TEST_CASE");
  if (selected && strcmp(selected, "chaining") == 0) { test_chaining(); return 0; }
  if (selected && strcmp(selected, "wtx") == 0) { test_wtx(); return 0; }
  if (selected && strcmp(selected, "anticollision") == 0) { test_anticollision(); return 0; }
  /* Ordinary ATQB, including the 0x50 response flag. Matches ST RFAL wire layout. */
  const uint8_t atqb[] = {0x50, 0x11, 0x22, 0x33, 0x44, 0xAA, 0xBB, 0xCC,
                         0xDD, 0x00, 0x81, 0x40};
  const uint8_t reqb[] = {0x05, 0, 0};
  nfc_iso14443b_data_t card;
  response(atqb, sizeof(atqb));
  assert(iso14443b_strip_crc(reply, reply_len) == (int)sizeof(atqb));
  assert(iso14443b_reqb(0, 0, &card) == HB_NFC_OK);
  assert(command_len == sizeof(reqb) && memcmp(command, reqb, sizeof(reqb)) == 0);
  assert(memcmp(card.pupi, atqb + 1, sizeof(card.pupi)) == 0);
  assert(memcmp(card.app_data, atqb + 5, sizeof(card.app_data)) == 0);
  assert(memcmp(card.prot_info, atqb + 9, sizeof(card.prot_info)) == 0);
  assert(iso14443b_fsc_from_atqb(&card) == 256);
  assert(iso14443b_fwi_from_atqb(&card) == 4);
  const uint8_t attrib[] = {0x1D, 0x11, 0x22, 0x33, 0x44, 0, 8, 1, 0};
  const uint8_t ok[] = {0x00};
  response(ok, sizeof(ok));
  s_tcl_pcd_block_num = 1;
  assert(iso14443b_attrib(&card, 8, 0) == HB_NFC_OK);
  assert(command_len == sizeof(attrib) && memcmp(command, attrib, sizeof(attrib)) == 0);
  assert(s_tcl_pcd_block_num == 0);
  /* Proxmark3 9f1423553 armsrc/iso14443b.c: fixed simulator ATQB/ATTRIB,
   * including its published CRC bytes. No local CRC builder supplies this oracle. */
  const uint8_t pm3_atqb[] = {0x50, 0x82, 0x0D, 0xE1, 0x74, 0x20, 0x38,
                            0x19, 0x22, 0x00, 0x21, 0x85, 0x5E, 0xD7};
  const uint8_t pm3_ok[] = {0x00, 0x78, 0xF0};
  const uint8_t pm3_attrib[] = {0x1D, 0x82, 0x0D, 0xE1, 0x74, 0, 8, 1, 0};
  memcpy(reply, pm3_atqb, sizeof(pm3_atqb));
  reply_len = sizeof(pm3_atqb);
  assert(iso14443b_reqb(0, 0, &card) == HB_NFC_OK);
  assert(memcmp(card.pupi, pm3_atqb + 1, sizeof(card.pupi)) == 0);
  assert(memcmp(card.app_data, pm3_atqb + 5, sizeof(card.app_data)) == 0);
  assert(memcmp(card.prot_info, pm3_atqb + 9, sizeof(card.prot_info)) == 0);
  assert(iso14443b_fsc_from_atqb(&card) == 32);
  assert(iso14443b_fwi_from_atqb(&card) == 8);
  memcpy(reply, pm3_ok, sizeof(pm3_ok));
  reply_len = sizeof(pm3_ok);
  assert(iso14443b_attrib(&card, 8, 0) == HB_NFC_OK);
  assert(command_len == sizeof(pm3_attrib) && memcmp(command, pm3_attrib, sizeof(pm3_attrib)) == 0);
  /* FSCI and FWI are separate protocol bytes; FWI=0 is a valid advertised value. */
  const uint16_t sizes[] = {16, 24, 32, 40, 48, 64, 96, 128, 256};
  for (unsigned fsci = 0; fsci < 16; fsci++) {
    card.prot_info[0] = 0x77;
    card.prot_info[1] = (uint8_t)((fsci << 4) | 1);
    assert(iso14443b_fsc_from_atqb(&card) == (fsci < 9 ? sizes[fsci] : 0));
  }
  for (unsigned fwi = 0; fwi < 15; fwi++) {
    card.prot_info[2] = (uint8_t)(fwi << 4);
    assert(iso14443b_fwi_from_atqb(&card) == fwi);
  }
  card.prot_info[1] = 0x81;
  /* Truncation, CRC errors and wrong response codes never publish an identity. */
  for (int length = 0; length < 14; length++) {
    response(atqb, sizeof(atqb));
    reply_len = length;
    memset(&card, 0xA5, sizeof(card));
    assert(iso14443b_reqb(0, 0, &card) != HB_NFC_OK);
    nfc_iso14443b_data_t zero = {0};
    assert(memcmp(&card, &zero, sizeof(card)) == 0);
  }
  uint8_t invalid[sizeof(atqb)];
  memcpy(invalid, atqb, sizeof(invalid));
  invalid[0] = 0x51;
  response(invalid, sizeof(invalid));
  assert(iso14443b_reqb(0, 0, &card) == HB_NFC_ERR_PROTOCOL);
  response(atqb, sizeof(atqb));
  reply[13] ^= 1;
  assert(iso14443b_reqb(0, 0, &card) == HB_NFC_ERR_PROTOCOL);
  response(atqb, sizeof(atqb));
  assert(iso14443b_reqb(0, 0, &card) == HB_NFC_OK);
  /* ATTRIB rejects incorrect CID, bad CRC, empty and oversized replies. */
  const uint8_t bad_cid[] = {1}, long_response[] = {0, 0};
  response(bad_cid, sizeof(bad_cid));
  assert(iso14443b_attrib(&card, 8, 0) == HB_NFC_ERR_PROTOCOL);
  response(long_response, sizeof(long_response));
  assert(iso14443b_attrib(&card, 8, 0) == HB_NFC_ERR_PROTOCOL);
  response(ok, sizeof(ok));
  reply[2] ^= 1;
  assert(iso14443b_attrib(&card, 8, 0) == HB_NFC_ERR_PROTOCOL);
  reply_len = 0;
  assert(iso14443b_attrib(&card, 8, 0) == HB_NFC_ERR_PROTOCOL);
  size_t prior_calls = calls;
  assert(iso14443b_attrib(&card, 9, 0) == HB_NFC_ERR_PARAM);
  assert(iso14443b_attrib(&card, 8, 15) == HB_NFC_ERR_PARAM);
  card.prot_info[1] &= (uint8_t)~1U;
  assert(iso14443b_attrib(&card, 8, 0) == HB_NFC_ERR_PROTOCOL);
  assert(calls == prior_calls);
  puts("PASS: Type B ATQB, ATTRIB, FSCI/FWI and malformed response regressions");
  test_chaining();
  test_wtx();
  test_anticollision();
}
