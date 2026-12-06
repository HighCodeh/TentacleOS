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
/**
 * @file iso14443b.c
 * @brief ISO 14443-B poller: REQB/ATTRIB, T=CL transceive, and T4T-B NDEF read.
 * Reference: ISO/IEC 14443-3B, ISO/IEC 14443-4.
 */
#include "iso14443b.h"

#include <string.h>
#include <limits.h>

#include "esp_log.h"

#include "nfc_poller.h"
#include "nfc_common.h"
#include "t4t.h"
#include "st25r3916_core.h"
#include "st25r3916_reg.h"
#include "hb_nfc_spi.h"
#include "nfc_rf.h"

static const char *TAG = "ISO14443B";

#define NFC_TCL_FRAME_LIMIT    256U
#define NFC_TCL_WTX_MAX        59U
#define NFC_TCL_FRAME_OVERHEAD 3U
/* ISO-DEP block numbering belongs to the active ATTRIB session and must
 * alternate between APDUs,
 * just like the Type A RATS session. */
static uint8_t s_tcl_pcd_block_num;

#define ISO14443B_CMD_REQB       0x05U
#define ISO14443B_CMD_ATTRIB     0x1DU
#define ISO14443B_PARAM_N16      0x04U
#define ISO14443B_SLOT_SHIFT     4U
#define ISO14443B_AM_MOD_PERCENT 10U
#define ISO14443B_TIMEOUT_MS     30
#define ISO14443B_FSDI_DEFAULT   8U
#define ISO14443B_ATQB_LEN       12U
#define ISO14443B_ATQB_RESPONSE  0x50U
#define ISO14443B_ATQB_PUPI_POS  1U
#define ISO14443B_ATQB_APP_POS   5U
#define ISO14443B_ATQB_PROTO_POS 9U
#define ISO14443B_PROTO_FSCI_POS 1U
#define ISO14443B_PROTO_FWI_POS  2U
#define ISO14443B_PROTO_ISO_DEP  0x01U
#define ISO14443B_CID_MAX        14U
#define ISO14443B_ATTRIB_MIN_LEN 9

#define ISO14443B_CRC_LEN       2U
#define ISO14443B_BITS_PER_BYTE 8U
#define ISO14443B_FSC_DEFAULT   32U
#define ISO14443B_FWI_DEFAULT   4U
#define ISO14443B_FSCI_MAX      8U
#define ISO14443B_FWT_MIN_MS    5
#define ISO14443B_GET_RESP_MAX  8

static bool pupi_equal(const nfc_iso14443b_data_t *a, const nfc_iso14443b_data_t *b);
static bool iso14443b_parse_atqb(const uint8_t *rx, int len, nfc_iso14443b_data_t *out);
static uint16_t iso14443b_crc16(const uint8_t *data, size_t len);
static bool iso14443b_check_crc(const uint8_t *data, size_t len);
static int iso14443b_strip_crc(uint8_t *buf, int len);
static size_t iso_dep_fsc_from_fsci(uint8_t fsci);
static int iso_dep_fwt_ms(uint8_t fwi);
static size_t iso14443b_fsc_from_atqb(const nfc_iso14443b_data_t *card);
static uint8_t iso14443b_fwi_from_atqb(const nfc_iso14443b_data_t *card);
static bool iso_dep_is_i_block(uint8_t pcb);
static bool iso_dep_is_r_block(uint8_t pcb);
static bool iso_dep_is_s_block(uint8_t pcb);
static bool iso_dep_is_wtx(uint8_t pcb);
static int iso14443b_apdu_transceive(const nfc_iso14443b_data_t *card,
                                     const uint8_t *apdu,
                                     size_t apdu_len,
                                     uint8_t *rx,
                                     size_t rx_max,
                                     int timeout_ms);
static hb_nfc_err_t t4t_b_apdu(const nfc_iso14443b_data_t *card,
                               const uint8_t *apdu,
                               size_t apdu_len,
                               uint8_t *out,
                               size_t out_max,
                               size_t *out_len,
                               uint16_t *sw);
static hb_nfc_err_t t4t_b_select_ndef_app(const nfc_iso14443b_data_t *card);
static hb_nfc_err_t t4t_b_select_file(const nfc_iso14443b_data_t *card, uint16_t fid);
static hb_nfc_err_t
t4t_b_read_binary(const nfc_iso14443b_data_t *card, uint16_t offset, uint8_t *out, size_t out_len);
static hb_nfc_err_t t4t_b_read_cc(const nfc_iso14443b_data_t *card, t4t_cc_t *cc);
static hb_nfc_err_t t4t_b_read_ndef(const nfc_iso14443b_data_t *card,
                                    const t4t_cc_t *cc,
                                    uint8_t *out,
                                    size_t out_max,
                                    size_t *out_len);

static bool pupi_equal(const nfc_iso14443b_data_t *a, const nfc_iso14443b_data_t *b) {
  return (memcmp(a->pupi, b->pupi, sizeof(a->pupi)) == 0);
}

static bool iso14443b_parse_atqb(const uint8_t *rx, int len, nfc_iso14443b_data_t *out) {
  if (rx == NULL || out == NULL || len != ISO14443B_ATQB_LEN + ISO14443B_CRC_LEN ||
      rx[0] != ISO14443B_ATQB_RESPONSE || !iso14443b_check_crc(rx, (size_t)len))
    return false;
  memcpy(out->pupi, &rx[ISO14443B_ATQB_PUPI_POS], sizeof(out->pupi));
  memcpy(out->app_data, &rx[ISO14443B_ATQB_APP_POS], sizeof(out->app_data));
  memcpy(out->prot_info, &rx[ISO14443B_ATQB_PROTO_POS], sizeof(out->prot_info));
  return true;
}

/* CRC-B constants per ISO 14443-3B. */
#define CRC_B_INIT 0xFFFFU
#define CRC_B_POLY 0x8408U

/* ISO-DEP PCB helpers (same as 14443-4A). */
#define ISO_DEP_PCB_I_BLOCK  0x02U
#define ISO_DEP_PCB_I_CHAIN  0x10U
#define ISO_DEP_PCB_R_ACK    0xA2U
#define ISO_DEP_PCB_R_NAK    0xB2U
#define ISO_DEP_PCB_S_WTX    0xF2U
#define ISO_DEP_LINK_RETRIES 2

/** PCB block-type mask (upper 2 bits). */
#define ISO_DEP_PCB_BLOCK_MASK 0xC0U
/** PCB value for I-block after masking. */
#define ISO_DEP_PCB_I_BLOCK_ID 0x00U
/** PCB value for R-block after masking. */
#define ISO_DEP_PCB_R_BLOCK_ID 0x80U
/** PCB value for S-block after masking. */
#define ISO_DEP_PCB_S_BLOCK_ID 0xC0U

/** Nibble mask for FSCI / FWI extraction. */
#define ISO14443_NIBBLE_MASK 0x0FU

/** APDU SW1: wrong length - retry with suggested Le. */
#define SW1_WRONG_LENGTH 0x6CU
/** APDU SW1: more data available (GET RESPONSE). */
#define SW1_MORE_DATA 0x61U
/** GET RESPONSE INS byte. */
#define INS_GET_RESPONSE 0xC0U

static uint16_t iso14443b_crc16(const uint8_t *data, size_t len) {
  uint16_t crc = CRC_B_INIT;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (uint8_t b = 0; b < ISO14443B_BITS_PER_BYTE; b++) {
      if (crc & 0x0001U)
        crc = (crc >> 1) ^ CRC_B_POLY;
      else
        crc >>= 1;
    }
  }
  return (uint16_t)~crc;
}

static bool iso14443b_check_crc(const uint8_t *data, size_t len) {
  if (data == NULL || len < ISO14443B_CRC_LEN)
    return false;
  uint16_t calc = iso14443b_crc16(data, len - ISO14443B_CRC_LEN);
  uint16_t rx = (uint16_t)data[len - 2] | ((uint16_t)data[len - 1] << 8);
  return (calc == rx);
}

static int iso14443b_strip_crc(uint8_t *buf, int len) {
  if (len >= (int)(ISO14443B_CRC_LEN + 1U) && iso14443b_check_crc(buf, (size_t)len))
    return len - (int)ISO14443B_CRC_LEN;
  return 0;
}

static int
iso14443b_tcl_request_retransmit(uint8_t block_num, uint8_t *rx, size_t rx_max, int timeout_ms) {
  uint8_t rnak[1] = {(uint8_t)(ISO_DEP_PCB_R_NAK | (block_num & 0x01U))};
  for (int attempt = 1; attempt <= ISO_DEP_LINK_RETRIES; attempt++) {
    ESP_LOGW(TAG,
             "ISO-DEP-B RX recovery: R-NAK PCB=0x%02X attempt=%d/%d",
             rnak[0],
             attempt,
             ISO_DEP_LINK_RETRIES);
    int len = nfc_poller_transceive(rnak, sizeof(rnak), true, rx, rx_max, 1, timeout_ms);
    if (len > 0)
      return iso14443b_strip_crc(rx, len);
  }
  return 0;
}

static size_t iso_dep_fsc_from_fsci(uint8_t fsci) {
  static const uint16_t tbl[] = {16, 24, 32, 40, 48, 64, 96, 128, 256};
  if (fsci > ISO14443B_FSCI_MAX)
    return 0;
  return tbl[fsci];
}

static int iso_dep_fwt_ms(uint8_t fwi) {
  uint32_t us = 302U * (1U << (fwi & ISO14443_NIBBLE_MASK));
  int ms = (int)((us + 999U) / 1000U);
  if (ms < ISO14443B_FWT_MIN_MS)
    ms = ISO14443B_FWT_MIN_MS;
  return ms;
}

static size_t iso14443b_fsc_from_atqb(const nfc_iso14443b_data_t *card) {
  if (card == NULL)
    return ISO14443B_FSC_DEFAULT;
  uint8_t fsci = (uint8_t)((card->prot_info[ISO14443B_PROTO_FSCI_POS] >> 4) & ISO14443_NIBBLE_MASK);
  return iso_dep_fsc_from_fsci(fsci);
}

static uint8_t iso14443b_fwi_from_atqb(const nfc_iso14443b_data_t *card) {
  if (card == NULL)
    return ISO14443B_FWI_DEFAULT;
  return (uint8_t)((card->prot_info[ISO14443B_PROTO_FWI_POS] >> 4) & ISO14443_NIBBLE_MASK);
}

static bool iso_dep_is_i_block(uint8_t pcb) {
  return (pcb & ISO_DEP_PCB_BLOCK_MASK) == ISO_DEP_PCB_I_BLOCK_ID;
}
static bool iso_dep_is_r_block(uint8_t pcb) {
  return (pcb & ISO_DEP_PCB_BLOCK_MASK) == ISO_DEP_PCB_R_BLOCK_ID;
}
static bool iso_dep_is_s_block(uint8_t pcb) {
  return (pcb & ISO_DEP_PCB_BLOCK_MASK) == ISO_DEP_PCB_S_BLOCK_ID;
}
static bool iso_dep_is_wtx(uint8_t pcb) {
  return iso_dep_is_s_block(pcb) && pcb == ISO_DEP_PCB_S_WTX;
}

int iso14443b_tcl_transceive(const nfc_iso14443b_data_t *card,
                             const uint8_t *tx,
                             size_t tx_len,
                             uint8_t *rx,
                             size_t rx_max,
                             int timeout_ms) {
  if (tx == NULL || rx == NULL || tx_len == 0)
    return 0;

  size_t fsc = iso14443b_fsc_from_atqb(card);
  size_t max_inf = (fsc > NFC_TCL_FRAME_OVERHEAD) ? (fsc - NFC_TCL_FRAME_OVERHEAD) : 0;
  if (max_inf == 0 || max_inf > 256 || rx_max == 0)
    return 0;
  int base_timeout = (timeout_ms > 0) ? timeout_ms : iso_dep_fwt_ms(iso14443b_fwi_from_atqb(card));

  uint8_t rbuf[260] = {0};
  int rlen = 0;
  uint8_t block_num = s_tcl_pcd_block_num;

  size_t off = 0;
  while (off < tx_len) {
    size_t chunk = tx_len - off;
    bool chaining = chunk > max_inf;
    if (chaining)
      chunk = max_inf;

    uint8_t frame[1 + 256];
    frame[0] = (uint8_t)(ISO_DEP_PCB_I_BLOCK | (block_num & 0x01U));
    if (chaining)
      frame[0] |= ISO_DEP_PCB_I_CHAIN;
    memcpy(&frame[1], &tx[off], chunk);

    rlen = nfc_poller_transceive(frame, 1 + chunk, true, rbuf, sizeof(rbuf), 1, base_timeout);
    if (rlen <= 0) {
      rlen = iso14443b_tcl_request_retransmit(block_num, rbuf, sizeof(rbuf), base_timeout);
      if (rlen <= 0)
        return 0;
    } else {
      rlen = iso14443b_strip_crc(rbuf, rlen);
    }

    if (chaining) {
      if (rlen != 1 || rbuf[0] != (ISO_DEP_PCB_R_ACK | block_num)) {
        ESP_LOGW(TAG, "Expected R-block, got 0x%02X", rbuf[0]);
        return 0;
      }
      off += chunk;
      block_num ^= 1U;
      continue;
    }

    off += chunk;
    break;
  }

  int out_len = 0;
  for (size_t frames = 0; frames < NFC_TCL_FRAME_LIMIT; frames++) {
    if (rlen <= 0)
      return 0;
    uint8_t pcb = rbuf[0];

    if (iso_dep_is_wtx(pcb)) {
      uint8_t wtxm = (rlen >= 2) ? rbuf[1] : 0x01U;
      if (rlen != 2 || wtxm == 0 || wtxm > NFC_TCL_WTX_MAX || base_timeout > INT_MAX / wtxm)
        return 0;
      uint8_t wtx_resp[2] = {ISO_DEP_PCB_S_WTX, wtxm};
      int tmo = base_timeout * (wtxm != 0U ? wtxm : 1U);
      rlen = nfc_poller_transceive(wtx_resp, sizeof(wtx_resp), true, rbuf, sizeof(rbuf), 1, tmo);
      if (rlen <= 0)
        return 0;
      rlen = iso14443b_strip_crc(rbuf, rlen);
      continue;
    }

    if (iso_dep_is_i_block(pcb)) {
      if ((pcb & 0xEEU) != ISO_DEP_PCB_I_BLOCK || (pcb & 1U) != block_num)
        return 0;
      bool chaining = (pcb & ISO_DEP_PCB_I_CHAIN) != 0U;
      size_t inf_len = (rlen > 1) ? (size_t)(rlen - 1) : 0;
      if ((size_t)out_len + inf_len > rx_max) {
        return 0;
      }
      if (inf_len > 0)
        memcpy(&rx[out_len], &rbuf[1], inf_len);
      out_len += (int)inf_len;

      if (!chaining) {
        s_tcl_pcd_block_num = block_num ^ 1U;
        return out_len;
      }

      block_num ^= 1U;
      uint8_t rack[1] = {(uint8_t)(ISO_DEP_PCB_R_ACK | block_num)};
      rlen = nfc_poller_transceive(rack, sizeof(rack), true, rbuf, sizeof(rbuf), 1, base_timeout);
      if (rlen <= 0)
        return 0;
      rlen = iso14443b_strip_crc(rbuf, rlen);
      continue;
    }

    if (iso_dep_is_r_block(pcb)) {
      ESP_LOGW(TAG, "Unexpected R-block 0x%02X", pcb);
      return 0;
    }

    ESP_LOGW(TAG, "Unknown PCB 0x%02X", pcb);
    return 0;
  }
  return 0;
}

static int iso14443b_apdu_transceive(const nfc_iso14443b_data_t *card,
                                     const uint8_t *apdu,
                                     size_t apdu_len,
                                     uint8_t *rx,
                                     size_t rx_max,
                                     int timeout_ms) {
  if (apdu == NULL || rx == NULL || apdu_len == 0)
    return 0;

  uint8_t cmd_buf[300];
  if (apdu_len > sizeof(cmd_buf))
    return 0;
  memcpy(cmd_buf, apdu, apdu_len);

  int len = iso14443b_tcl_transceive(card, cmd_buf, apdu_len, rx, rx_max, timeout_ms);
  if (len < 2)
    return len;

  uint8_t sw1 = rx[len - 2];
  uint8_t sw2 = rx[len - 1];

  if (sw1 == SW1_WRONG_LENGTH && apdu_len >= 5) {
    cmd_buf[apdu_len - 1] = sw2;
    len = iso14443b_tcl_transceive(card, cmd_buf, apdu_len, rx, rx_max, timeout_ms);
    return len;
  }

  if (sw1 == SW1_MORE_DATA) {
    size_t out_pos = (size_t)(len - 2);
    uint8_t le = (sw2 != 0U) ? sw2 : 0x00U;

    for (int i = 0; i < ISO14443B_GET_RESP_MAX; i++) {
      uint8_t get_resp[5] = {0x00, INS_GET_RESPONSE, 0x00, 0x00, le};
      uint8_t tmp[260] = {0};
      int rlen =
          iso14443b_tcl_transceive(card, get_resp, sizeof(get_resp), tmp, sizeof(tmp), timeout_ms);
      if (rlen < 2)
        return 0;

      uint8_t rsw1 = tmp[rlen - 2];
      uint8_t rsw2 = tmp[rlen - 1];
      int data_len = rlen - 2;
      if (data_len > 0) {
        size_t copy = (out_pos + (size_t)data_len <= rx_max)
                          ? (size_t)data_len
                          : (rx_max > out_pos ? (rx_max - out_pos) : 0);
        if (copy != (size_t)data_len)
          return 0;
        if (copy > 0) {
          memcpy(&rx[out_pos], tmp, copy);
          out_pos += copy;
        }
      }

      sw1 = rsw1;
      sw2 = rsw2;
      if (sw1 != SW1_MORE_DATA) {
        break;
      }
      le = (sw2 != 0U) ? sw2 : 0x00U;
    }

    if (sw1 == SW1_MORE_DATA || out_pos + 2 > rx_max)
      return 0;
    if (out_pos + 2 <= rx_max) {
      rx[out_pos++] = sw1;
      rx[out_pos++] = sw2;
    }
    return (int)out_pos;
  }

  return len;
}

static hb_nfc_err_t t4t_b_apdu(const nfc_iso14443b_data_t *card,
                               const uint8_t *apdu,
                               size_t apdu_len,
                               uint8_t *out,
                               size_t out_max,
                               size_t *out_len,
                               uint16_t *sw) {
  if (card == NULL || apdu == NULL || apdu_len == 0 || out == NULL)
    return HB_NFC_ERR_PARAM;

  int len = iso14443b_apdu_transceive(card, apdu, apdu_len, out, out_max, 0);
  if (len < 2)
    return HB_NFC_ERR_PROTOCOL;

  uint16_t status = (uint16_t)((out[len - 2] << 8) | out[len - 1]);
  if (sw != NULL)
    *sw = status;
  if (out_len != NULL)
    *out_len = (size_t)(len - 2);
  return HB_NFC_OK;
}

static hb_nfc_err_t t4t_b_select_ndef_app(const nfc_iso14443b_data_t *card) {
  static const uint8_t aid[] = {0xD2, 0x76, 0x00, 0x00, 0x85, 0x01, 0x01};
  uint8_t apdu[5 + sizeof(aid) + 1];
  size_t pos = 0;
  apdu[pos++] = 0x00;
  apdu[pos++] = 0xA4;
  apdu[pos++] = 0x04;
  apdu[pos++] = 0x00;
  apdu[pos++] = sizeof(aid);
  memcpy(&apdu[pos], aid, sizeof(aid));
  pos += sizeof(aid);
  apdu[pos++] = 0x00;

  uint8_t rsp[64] = {0};
  size_t rsp_len = 0;
  uint16_t sw = 0;
  hb_nfc_err_t err = t4t_b_apdu(card, apdu, pos, rsp, sizeof(rsp), &rsp_len, &sw);
  if (err != HB_NFC_OK)
    return err;
  if (sw != 0x9000 && (sw & 0xFF00U) != 0x6100U) {
    ESP_LOGW(TAG, "SELECT NDEF APP failed SW=0x%04X", sw);
    return HB_NFC_ERR_PROTOCOL;
  }
  return HB_NFC_OK;
}

static hb_nfc_err_t t4t_b_select_file(const nfc_iso14443b_data_t *card, uint16_t fid) {
  uint8_t apdu[7];
  apdu[0] = 0x00;
  apdu[1] = 0xA4;
  apdu[2] = 0x00;
  apdu[3] = 0x0C;
  apdu[4] = 0x02;
  apdu[5] = (uint8_t)((fid >> 8) & 0xFFU);
  apdu[6] = (uint8_t)(fid & 0xFFU);

  uint8_t rsp[32] = {0};
  size_t rsp_len = 0;
  uint16_t sw = 0;
  hb_nfc_err_t err = t4t_b_apdu(card, apdu, sizeof(apdu), rsp, sizeof(rsp), &rsp_len, &sw);
  if (err != HB_NFC_OK)
    return err;
  if (sw != 0x9000) {
    ESP_LOGW(TAG, "SELECT FILE 0x%04X failed SW=0x%04X", fid, sw);
    return HB_NFC_ERR_PROTOCOL;
  }
  return HB_NFC_OK;
}

static hb_nfc_err_t
t4t_b_read_binary(const nfc_iso14443b_data_t *card, uint16_t offset, uint8_t *out, size_t out_len) {
  if (out == NULL || out_len == 0 || out_len > 0xFF)
    return HB_NFC_ERR_PARAM;

  uint8_t apdu[5];
  apdu[0] = 0x00;
  apdu[1] = 0xB0;
  apdu[2] = (uint8_t)((offset >> 8) & 0xFFU);
  apdu[3] = (uint8_t)(offset & 0xFFU);
  apdu[4] = (uint8_t)out_len;

  uint8_t rsp[260] = {0};
  size_t rsp_len = 0;
  uint16_t sw = 0;
  hb_nfc_err_t err = t4t_b_apdu(card, apdu, sizeof(apdu), rsp, sizeof(rsp), &rsp_len, &sw);
  if (err != HB_NFC_OK)
    return err;
  if (sw != 0x9000) {
    ESP_LOGW(TAG, "READ_BINARY failed SW=0x%04X", sw);
    return HB_NFC_ERR_PROTOCOL;
  }
  if (rsp_len < out_len)
    return HB_NFC_ERR_PROTOCOL;
  memcpy(out, rsp, out_len);
  return HB_NFC_OK;
}

static hb_nfc_err_t t4t_b_read_cc(const nfc_iso14443b_data_t *card, t4t_cc_t *cc) {
  if (card == NULL || cc == NULL)
    return HB_NFC_ERR_PARAM;
  memset(cc, 0, sizeof(*cc));

  hb_nfc_err_t err = t4t_b_select_ndef_app(card);
  if (err != HB_NFC_OK)
    return err;

  err = t4t_b_select_file(card, 0xE103U);
  if (err != HB_NFC_OK)
    return err;

  uint8_t buf[15] = {0};
  err = t4t_b_read_binary(card, 0x0000, buf, sizeof(buf));
  if (err != HB_NFC_OK)
    return err;

  if (((buf[0] << 8) | buf[1]) < sizeof(buf) || (buf[2] >> 4) != 2 || buf[7] != 0x04U ||
      buf[8] != 0x06U)
    return HB_NFC_ERR_PROTOCOL;
  cc->cc_len = (uint16_t)((buf[0] << 8) | buf[1]);
  cc->mle = (uint16_t)((buf[3] << 8) | buf[4]);
  cc->mlc = (uint16_t)((buf[5] << 8) | buf[6]);
  cc->ndef_fid = (uint16_t)((buf[9] << 8) | buf[10]);
  cc->ndef_max = (uint16_t)((buf[11] << 8) | buf[12]);
  cc->read_access = buf[13];
  cc->write_access = buf[14];

  ESP_LOGI(TAG,
           "CC: ndef_fid=0x%04X ndef_max=%u mle=%u mlc=%u",
           cc->ndef_fid,
           cc->ndef_max,
           cc->mle,
           cc->mlc);
  return HB_NFC_OK;
}

static hb_nfc_err_t t4t_b_read_ndef(const nfc_iso14443b_data_t *card,
                                    const t4t_cc_t *cc,
                                    uint8_t *out,
                                    size_t out_max,
                                    size_t *out_len) {
  if (card == NULL || cc == NULL || out == NULL || out_max < 2)
    return HB_NFC_ERR_PARAM;

  hb_nfc_err_t err = t4t_b_select_ndef_app(card);
  if (err != HB_NFC_OK)
    return err;

  if (cc->read_access != 0x00U) {
    ESP_LOGW(TAG, "NDEF read not allowed (access=0x%02X)", cc->read_access);
    return HB_NFC_ERR_PROTOCOL;
  }

  err = t4t_b_select_file(card, cc->ndef_fid);
  if (err != HB_NFC_OK)
    return err;

  uint8_t len_buf[2] = {0};
  err = t4t_b_read_binary(card, 0x0000, len_buf, sizeof(len_buf));
  if (err != HB_NFC_OK)
    return err;

  uint16_t ndef_len = (uint16_t)((len_buf[0] << 8) | len_buf[1]);
  if (cc->ndef_max < sizeof(len_buf) || ndef_len > cc->ndef_max - sizeof(len_buf))
    return HB_NFC_ERR_PROTOCOL;
  if ((size_t)ndef_len > out_max)
    return HB_NFC_ERR_PARAM;

  uint16_t offset = 2;
  uint16_t remaining = ndef_len;
  uint16_t mle = cc->mle ? cc->mle : 0xFFU;
  if (mle > 0xFFU)
    mle = 0xFFU;

  while (remaining > 0) {
    uint16_t chunk = remaining;
    if (chunk > mle)
      chunk = mle;
    err = t4t_b_read_binary(card, offset, &out[ndef_len - remaining], chunk);
    if (err != HB_NFC_OK)
      return err;
    offset += chunk;
    remaining -= chunk;
  }

  if (out_len != NULL)
    *out_len = ndef_len;
  return HB_NFC_OK;
}

hb_nfc_err_t iso14443b_poller_init(void) {
  nfc_rf_config_t cfg = {
      .tech = NFC_RF_TECH_B,
      .tx_rate = NFC_RF_BR_106,
      .rx_rate = NFC_RF_BR_106,
      .am_mod_percent = ISO14443B_AM_MOD_PERCENT,
      .tx_parity = true,
      .rx_raw_parity = false,
      .guard_time_us = 0,
      .fdt_min_us = 0,
      .validate_fdt = false,
  };
  hb_nfc_err_t err = nfc_rf_apply(&cfg);
  if (err != HB_NFC_OK)
    return err;

  if (!st25r3916_core_field_is_on()) {
    err = st25r3916_core_field_on();
    if (err != HB_NFC_OK)
      return err;
  }

  ESP_LOGI(TAG, "NFC-B poller ready (106 kbps)");
  return HB_NFC_OK;
}

hb_nfc_err_t iso14443b_reqb(uint8_t afi, uint8_t param, nfc_iso14443b_data_t *out) {
  if (out == NULL)
    return HB_NFC_ERR_PARAM;
  memset(out, 0, sizeof(*out));

  uint8_t cmd[3] = {ISO14443B_CMD_REQB, afi, param};
  uint8_t rx[32] = {0};
  int len = nfc_poller_transceive(cmd, sizeof(cmd), true, rx, sizeof(rx), 1, ISO14443B_TIMEOUT_MS);
  if (len <= 0)
    return HB_NFC_ERR_NO_CARD;

  if (!iso14443b_parse_atqb(rx, len, out))
    return HB_NFC_ERR_PROTOCOL;

  ESP_LOGI(
      TAG, "ATQB: PUPI=%02X%02X%02X%02X", out->pupi[0], out->pupi[1], out->pupi[2], out->pupi[3]);
  return HB_NFC_OK;
}

hb_nfc_err_t iso14443b_attrib(const nfc_iso14443b_data_t *card, uint8_t fsdi, uint8_t cid) {
  if (card == NULL || fsdi > ISO14443B_FSCI_MAX || cid > ISO14443B_CID_MAX)
    return HB_NFC_ERR_PARAM;
  if (!(card->prot_info[ISO14443B_PROTO_FSCI_POS] & ISO14443B_PROTO_ISO_DEP))
    return HB_NFC_ERR_PROTOCOL;

  uint8_t cmd[1 + 4 + 4] = {0};
  cmd[0] = ISO14443B_CMD_ATTRIB;
  memcpy(&cmd[1], card->pupi, 4);
  cmd[5] = 0x00U;
  cmd[6] = fsdi;
  cmd[7] = ISO14443B_PROTO_ISO_DEP;
  cmd[8] = (uint8_t)(cid & ISO14443_NIBBLE_MASK);

  uint8_t rx[8] = {0};
  int len = nfc_poller_transceive(cmd, sizeof(cmd), true, rx, sizeof(rx), 1, ISO14443B_TIMEOUT_MS);
  len = iso14443b_strip_crc(rx, len);
  if (len != 1 || (rx[0] & ISO14443_NIBBLE_MASK) != cid)
    return HB_NFC_ERR_PROTOCOL;

  ESP_LOGI(TAG, "ATTRIB OK");
  s_tcl_pcd_block_num = 0U;
  return HB_NFC_OK;
}

hb_nfc_err_t iso14443b_select(nfc_iso14443b_data_t *out, uint8_t afi, uint8_t param) {
  hb_nfc_err_t err = iso14443b_reqb(afi, param, out);
  if (err != HB_NFC_OK)
    return err;
  return iso14443b_attrib(out, ISO14443B_FSDI_DEFAULT, 0);
}

hb_nfc_err_t
iso14443b_read_ndef(uint8_t afi, uint8_t param, uint8_t *out, size_t out_max, size_t *out_len) {
  if (out == NULL || out_max < 2)
    return HB_NFC_ERR_PARAM;

  hb_nfc_err_t err = iso14443b_poller_init();
  if (err != HB_NFC_OK)
    return err;

  nfc_iso14443b_data_t card = {0};
  err = iso14443b_select(&card, afi, param);
  if (err != HB_NFC_OK)
    return err;

  t4t_cc_t cc = {0};
  err = t4t_b_read_cc(&card, &cc);
  if (err != HB_NFC_OK)
    return err;

  return t4t_b_read_ndef(&card, &cc, out, out_max, out_len);
}

int iso14443b_anticoll(uint8_t afi,
                       uint8_t slots,
                       iso14443b_anticoll_entry_t *out,
                       size_t max_out) {
  if (out == NULL || max_out == 0)
    return 0;

  uint8_t use_slots = (slots >= 16) ? 16 : 1;
  uint8_t param = (use_slots == 16) ? ISO14443B_PARAM_N16 : 0x00U;

  uint8_t cmd[3] = {ISO14443B_CMD_REQB, afi, param};
  uint8_t rx[32] = {0};

  int count = 0;
  int len = nfc_poller_transceive(cmd, sizeof(cmd), true, rx, sizeof(rx), 1, ISO14443B_TIMEOUT_MS);
  if (len >= (int)(ISO14443B_ATQB_LEN + ISO14443B_CRC_LEN)) {
    iso14443b_anticoll_entry_t ent = {0};
    if (iso14443b_parse_atqb(rx, len, &ent.card)) {
      ent.slot = 0;
      out[count++] = ent;
      if (count >= (int)max_out)
        return count;
    }
  }

  if (use_slots == 16) {
    for (uint8_t slot = 1; slot < 16; slot++) {
      uint8_t sm = (uint8_t)((slot << ISO14443B_SLOT_SHIFT) | ISO14443B_CMD_REQB);
      memset(rx, 0, sizeof(rx));
      len = nfc_poller_transceive(&sm, 1, true, rx, sizeof(rx), 1, ISO14443B_TIMEOUT_MS);
      if (len < (int)(ISO14443B_ATQB_LEN + ISO14443B_CRC_LEN))
        continue;

      iso14443b_anticoll_entry_t ent = {0};
      if (!iso14443b_parse_atqb(rx, len, &ent.card))
        continue;

      bool dup = false;
      for (int i = 0; i < count; i++) {
        if (pupi_equal(&out[i].card, &ent.card)) {
          dup = true;
          break;
        }
      }
      if (dup)
        continue;

      ent.slot = slot;
      out[count++] = ent;
      if (count >= (int)max_out)
        break;
    }
  }

  return count;
}
