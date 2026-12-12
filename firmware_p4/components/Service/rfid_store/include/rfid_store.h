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

#ifndef RFID_STORE_H
#define RFID_STORE_H

#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RFID_STORE_CAPACITY      16U
#define RFID_STORE_NAME_SIZE     24U
#define RFID_STORE_PROTOCOL_SIZE 16U
#define RFID_STORE_UID_SIZE      24U
#define RFID_STORE_BITS_SIZE     28U

typedef struct {
  uint32_t id;
  char name[RFID_STORE_NAME_SIZE];
  char proto[RFID_STORE_PROTOCOL_SIZE];
  char uid[RFID_STORE_UID_SIZE];
  char bits[RFID_STORE_BITS_SIZE];
} rfid_store_card_t;

esp_err_t rfid_store_snapshot(rfid_store_card_t *out_cards, size_t capacity, uint32_t *out_count);
esp_err_t rfid_store_add(const rfid_store_card_t *card, uint32_t *out_id);
esp_err_t rfid_store_delete(uint32_t id);

#ifdef __cplusplus
}
#endif
#endif
