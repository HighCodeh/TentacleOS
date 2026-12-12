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

#include "rfid_store.h"

#include <stdbool.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

static const char *TAG = "RFID_STORE";
EXT_RAM_BSS_ATTR static rfid_store_card_t s_cards[RFID_STORE_CAPACITY];
static uint32_t s_count;
static uint32_t s_next_id;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

static bool valid_text(const char *text, size_t size) {
  return text[0] != '\0' && memchr(text, '\0', size) != NULL;
}

esp_err_t rfid_store_snapshot(rfid_store_card_t *out_cards, size_t capacity, uint32_t *out_count) {
  if (out_cards == NULL || out_count == NULL)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  if (capacity < s_count) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_SIZE;
  }
  memcpy(out_cards, s_cards, s_count * sizeof(*out_cards));
  *out_count = s_count;
  portEXIT_CRITICAL(&s_lock);
  return ESP_OK;
}

esp_err_t rfid_store_add(const rfid_store_card_t *card, uint32_t *out_id) {
  if (card == NULL || out_id == NULL || !valid_text(card->name, sizeof(card->name)) ||
      !valid_text(card->proto, sizeof(card->proto)) || !valid_text(card->uid, sizeof(card->uid)) ||
      !valid_text(card->bits, sizeof(card->bits)))
    return ESP_ERR_INVALID_ARG;
  rfid_store_card_t copy = {0};
  memcpy(copy.name, card->name, strlen(card->name));
  memcpy(copy.proto, card->proto, strlen(card->proto));
  memcpy(copy.uid, card->uid, strlen(card->uid));
  memcpy(copy.bits, card->bits, strlen(card->bits));
  portENTER_CRITICAL(&s_lock);
  if (s_count == RFID_STORE_CAPACITY || s_next_id == UINT32_MAX) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_NO_MEM;
  }
  copy.id = ++s_next_id;
  s_cards[s_count++] = copy;
  *out_id = copy.id;
  portEXIT_CRITICAL(&s_lock);
  ESP_LOGI(TAG, "Saved session tag %lu", (unsigned long)copy.id);
  return ESP_OK;
}

esp_err_t rfid_store_delete(uint32_t id) {
  if (id == 0)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  uint32_t index = 0;
  while (index < s_count && s_cards[index].id != id)
    ++index;
  if (index == s_count) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_NOT_FOUND;
  }
  memmove(s_cards + index, s_cards + index + 1, (s_count - index - 1) * sizeof(*s_cards));
  memset(&s_cards[--s_count], 0, sizeof(*s_cards));
  portEXIT_CRITICAL(&s_lock);
  ESP_LOGI(TAG, "Deleted session tag %lu", (unsigned long)id);
  return ESP_OK;
}
