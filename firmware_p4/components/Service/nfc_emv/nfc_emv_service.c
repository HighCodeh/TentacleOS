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

#include "nfc_emv_service.h"

#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "power_manager.h"
#include "sys_prio.h"
#include "nfc_archive.h"
#include "highboy_nfc.h"
#include "nfc_poller.h"
#include "led_control.h"
#include "rf_frontend.h"

#define EMV_APDU_TIMEOUT     600U
#define EMV_SCAN_ATTEMPTS    100U
#define EMV_SCAN_DELAY_MS    100U
#define EMV_RADIO_DELAY_MS   180U
#define EMV_TASK_STACK       8192U
#define EMV_ISO_DEP_SAK      0x20U
#define EMV_CLEANUP_RETRY_MS 100U

static const char *TAG = "NFC_EMV_SERVICE";
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static const void *s_owner;
static bool s_is_running;
static bool s_cancel;
static nfc_emv_service_stage_t s_stage;
static nfc_emv_service_result_t s_result;
EXT_RAM_BSS_ATTR static nfc_emv_card_t s_cards[NFC_EMV_SERVICE_MAX_APPS];
static char s_load_path[NFC_ARCHIVE_PATH_SIZE];

static void scan_task(void *arg);
static void set_stage(nfc_emv_service_stage_t stage);
static bool cancel_requested(void);
static esp_err_t save_profile(const nfc_emv_card_t *card, char *out_name, size_t capacity);

esp_err_t nfc_emv_service_start(const void *owner, const char *filename) {
  if (owner == NULL)
    return ESP_ERR_INVALID_ARG;
  char path[NFC_ARCHIVE_PATH_SIZE] = {0};
  if (filename != NULL) {
    if (!*filename || strchr(filename, '/') || strchr(filename, '\\') || strstr(filename, "..") ||
        strpbrk(filename, "\r\n"))
      return ESP_ERR_INVALID_ARG;
    int count = snprintf(path, sizeof(path), NFC_ARCHIVE_DIRECTORY "/%s", filename);
    if (count < 0 || (size_t)count >= sizeof(path))
      return ESP_ERR_INVALID_SIZE;
  }
  portENTER_CRITICAL(&s_mux);
  if (s_is_running) {
    portEXIT_CRITICAL(&s_mux);
    return ESP_ERR_INVALID_STATE;
  }
  s_is_running = true;
  s_owner = owner;
  s_cancel = false;
  s_stage = NFC_EMV_STAGE_INIT;
  memset(&s_result, 0, sizeof(s_result));
  memcpy(s_load_path, path, sizeof(path));
  portEXIT_CRITICAL(&s_mux);
  if (xTaskCreatePinnedToCore(
          scan_task, "emv_scan", EMV_TASK_STACK, NULL, SYS_PRIO_SERVICE_HI, NULL, SYS_CORE_RADIO) !=
      pdPASS) {
    ESP_LOGE(TAG, "Cannot create EMV worker");
    led_signal_error();
    portENTER_CRITICAL(&s_mux);
    s_result.err = ESP_ERR_NO_MEM;
    s_result.failed_stage = NFC_EMV_STAGE_INIT;
    s_is_running = false;
    portEXIT_CRITICAL(&s_mux);
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}

esp_err_t nfc_emv_service_cancel(const void *owner) {
  portENTER_CRITICAL(&s_mux);
  esp_err_t error = owner != NULL && owner == s_owner ? ESP_OK : ESP_ERR_INVALID_STATE;
  if (error == ESP_OK && s_is_running)
    s_cancel = true;
  portEXIT_CRITICAL(&s_mux);
  return error;
}

bool nfc_emv_service_is_active(const void *owner) {
  portENTER_CRITICAL(&s_mux);
  bool active = owner != NULL && owner == s_owner && s_is_running;
  portEXIT_CRITICAL(&s_mux);
  return active;
}

esp_err_t nfc_emv_service_status(const void *owner, nfc_emv_service_status_t *out) {
  if (owner == NULL || out == NULL)
    return ESP_ERR_INVALID_ARG;
  memset(out, 0, sizeof(*out));
  portENTER_CRITICAL(&s_mux);
  if (owner != s_owner) {
    portEXIT_CRITICAL(&s_mux);
    return ESP_ERR_INVALID_STATE;
  }
  out->running = s_is_running;
  out->cancelled = s_cancel;
  out->stage = s_stage;
  out->result = s_result;
  portEXIT_CRITICAL(&s_mux);
  return ESP_OK;
}

esp_err_t nfc_emv_service_card(const void *owner, size_t index, nfc_emv_card_t *out) {
  if (owner == NULL || out == NULL || index >= NFC_EMV_SERVICE_MAX_APPS)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_mux);
  if (owner != s_owner || s_is_running || index >= s_result.app_count) {
    portEXIT_CRITICAL(&s_mux);
    return ESP_ERR_INVALID_STATE;
  }
  *out = s_cards[index];
  portEXIT_CRITICAL(&s_mux);
  return ESP_OK;
}

static void set_stage(nfc_emv_service_stage_t stage) {
  portENTER_CRITICAL(&s_mux);
  s_stage = stage;
  portEXIT_CRITICAL(&s_mux);
}

static bool cancel_requested(void) {
  portENTER_CRITICAL(&s_mux);
  bool cancel = s_cancel;
  portEXIT_CRITICAL(&s_mux);
  return cancel;
}

static esp_err_t save_profile(const nfc_emv_card_t *card, char *out_name, size_t capacity) {
  if (mkdir("/sdcard/nfc", 0775) && errno != EEXIST)
    return ESP_FAIL;
  if (mkdir(NFC_ARCHIVE_DIRECTORY, 0775) && errno != EEXIST)
    return ESP_FAIL;
  for (unsigned i = 0; i < 10000; i++) {
    char path[NFC_ARCHIVE_PATH_SIZE];
    snprintf(path, sizeof(path), NFC_ARCHIVE_DIRECTORY "/emv_%04u.nfc", i);
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0664);
    if (fd < 0) {
      if (errno == EEXIST)
        continue;
      return ESP_FAIL;
    }
    if (close(fd) != 0) {
      unlink(path);
      return ESP_FAIL;
    }
    esp_err_t error = nfc_emv_save(path, card);
    if (error != ESP_OK)
      unlink(path);
    else
      snprintf(out_name, capacity, "emv_%04u.nfc", i);
    return error;
  }
  return ESP_ERR_NO_MEM;
}

static void scan_task(void *arg) {
  (void)arg;
  nfc_emv_service_result_t result = {.err = HB_NFC_ERR_NOT_FOUND};
  bool no_sleep_held = false;
  bool poller_attempted = false;
  bool antenna_reserved = false;

  memset(s_cards, 0, sizeof(s_cards));
  if (cancel_requested()) {
    result.err = ESP_ERR_INVALID_STATE;
    goto done;
  }
  if (s_load_path[0]) {
    result.err = nfc_emv_load(s_load_path, &s_cards[0]);
    if (result.err == ESP_OK && !cancel_requested()) {
      result.app_count = 1;
      result.failed_stage = NFC_EMV_STAGE_DONE;
      result.apps[0] = s_cards[0].profile.app;
      result.app_sw[0] = s_cards[0].profile.status;
      result.app_error[0] = s_cards[0].profile.is_complete ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
      memcpy(result.card.uid, s_cards[0].identity.uid, s_cards[0].identity.uid_len);
      result.card.uid_len = s_cards[0].identity.uid_len;
      strlcpy(result.saved[0], strrchr(s_load_path, '/') + 1, sizeof(result.saved[0]));
    } else if (cancel_requested())
      result.err = ESP_ERR_INVALID_STATE;
    goto done;
  }

  set_stage(NFC_EMV_STAGE_INIT);
  result.err = rf_frontend_reserve(RF_FRONTEND_NFC_13MHZ);
  if (result.err != ESP_OK) {
    result.failed_stage = NFC_EMV_STAGE_INIT;
    goto done;
  }
  antenna_reserved = true;
  if (!highboy_nfc_is_initialized()) {
    highboy_nfc_config_t cfg = HIGHBOY_NFC_CONFIG_DEFAULT();
    if (highboy_nfc_init(&cfg) != ESP_OK) {
      result.err = HB_NFC_ERR_INTERNAL;
      result.failed_stage = NFC_EMV_STAGE_INIT;
      goto done;
    }
  }

  if (power_manager_no_sleep_acquire() != ESP_OK) {
    result.err = HB_NFC_ERR_INTERNAL;
    result.failed_stage = NFC_EMV_STAGE_INIT;
    goto done;
  }
  no_sleep_held = true;

  poller_attempted = true;
  if (nfc_poller_start() != HB_NFC_OK) {
    result.err = HB_NFC_ERR_FIELD;
    result.failed_stage = NFC_EMV_STAGE_INIT;
    goto done;
  }
  vTaskDelay(pdMS_TO_TICKS(EMV_RADIO_DELAY_MS));

  set_stage(NFC_EMV_STAGE_SEARCH);
  for (int i = 0; i < EMV_SCAN_ATTEMPTS && !cancel_requested(); i++) {
    if (iso14443a_poller_select(&result.card) == HB_NFC_OK)
      break;
    vTaskDelay(pdMS_TO_TICKS(EMV_SCAN_DELAY_MS));
  }
  if (cancel_requested()) {
    result.err = ESP_ERR_INVALID_STATE;
    result.failed_stage = NFC_EMV_STAGE_SEARCH;
    goto done;
  }
  if (result.card.uid_len == 0) {
    result.err = HB_NFC_ERR_NOT_FOUND;
    result.failed_stage = NFC_EMV_STAGE_SEARCH;
    goto done;
  }
  if ((result.card.sak & EMV_ISO_DEP_SAK) == 0U) {
    result.err = HB_NFC_ERR_PROTOCOL;
    result.failed_stage = NFC_EMV_STAGE_ACTIVATE;
    goto done;
  }

  set_stage(NFC_EMV_STAGE_ACTIVATE);
  result.err = iso_dep_rats(8, 0, &result.dep);
  if (result.err != HB_NFC_OK) {
    result.failed_stage = NFC_EMV_STAGE_ACTIVATE;
    goto done;
  }

  set_stage(NFC_EMV_STAGE_PPSE);
  uint8_t fci[512] = {0};
  size_t fci_len = 0;
  result.err = emv_select_ppse(HB_PROTO_ISO14443_4A,
                               &result.dep,
                               fci,
                               sizeof(fci),
                               &fci_len,
                               &result.ppse_sw,
                               EMV_APDU_TIMEOUT);
  if (result.err != HB_NFC_OK || result.ppse_sw != 0x9000U) {
    if (result.err == HB_NFC_OK)
      result.err = HB_NFC_ERR_PROTOCOL;
    result.failed_stage = NFC_EMV_STAGE_PPSE;
    goto done;
  }

  result.app_count = emv_extract_aids(fci, fci_len, result.apps, NFC_EMV_SERVICE_MAX_APPS);
  if (result.app_count == 0) {
    result.err = HB_NFC_ERR_NOT_FOUND;
    result.failed_stage = NFC_EMV_STAGE_PPSE;
    goto done;
  }

  set_stage(NFC_EMV_STAGE_SELECT);
  if ((result.card.uid_len != 4 && result.card.uid_len != 7) ||
      result.dep.ats_len > T4T_EMU_ATS_CAPACITY) {
    result.err = ESP_ERR_NOT_SUPPORTED;
    result.failed_stage = NFC_EMV_STAGE_ACTIVATE;
    goto done;
  }
  for (size_t i = 0; i < result.app_count && !cancel_requested(); i++) {
    nfc_emv_card_t *card = &s_cards[i];
    memcpy(card->identity.uid, result.card.uid, result.card.uid_len);
    card->identity.uid_len = result.card.uid_len;
    memcpy(card->identity.atqa, result.card.atqa, 2);
    card->identity.sak = result.card.sak;
    memcpy(card->identity.ats, result.dep.ats, result.dep.ats_len);
    card->identity.ats_len = result.dep.ats_len;
    card->profile.app = result.apps[i];
    result.app_error[i] = emv_read_application(
        HB_PROTO_ISO14443_4A, &result.dep, &card->profile, cancel_requested, EMV_APDU_TIMEOUT);
    result.app_sw[i] = card->profile.status;
    if (cancel_requested())
      break;
    if (save_profile(card, result.saved[i], sizeof(result.saved[i])) != ESP_OK)
      strlcpy(result.saved[i], "SD save failed; data in RAM", sizeof(result.saved[i]));
  }

  if (cancel_requested()) {
    result.err = ESP_ERR_INVALID_STATE;
    result.failed_stage = NFC_EMV_STAGE_SELECT;
    goto done;
  }
  result.err = HB_NFC_ERR_PROTOCOL;
  for (size_t i = 0; i < result.app_count; i++)
    if (s_cards[i].profile.is_complete)
      result.err = HB_NFC_OK;
  result.failed_stage = NFC_EMV_STAGE_DONE;
  set_stage(NFC_EMV_STAGE_DONE);

done:
  if (poller_attempted) {
    bool warned = false;
    while (highboy_nfc_field_off() != ESP_OK) {
      if (!warned) {
        ESP_LOGW(TAG, "RF field shutdown pending; retaining antenna ownership");
        led_signal_warning();
        warned = true;
      }
      vTaskDelay(pdMS_TO_TICKS(EMV_CLEANUP_RETRY_MS));
    }
  }
  if (antenna_reserved) {
    bool warned = false;
    while (rf_frontend_unreserve(RF_FRONTEND_NFC_13MHZ) != ESP_OK) {
      if (!warned) {
        ESP_LOGW(TAG, "Antenna release pending");
        led_signal_warning();
        warned = true;
      }
      vTaskDelay(pdMS_TO_TICKS(EMV_CLEANUP_RETRY_MS));
    }
  }
  if (no_sleep_held)
    (void)power_manager_no_sleep_release();
  if (cancel_requested()) {
    ESP_LOGI(TAG, "Card inspection stopped");
    led_signal_info();
  } else if (result.err != HB_NFC_OK) {
    ESP_LOGW(TAG,
             "Card inspection failed at stage %u: %s",
             (unsigned)result.failed_stage,
             esp_err_to_name(result.err));
    led_signal_warning();
  } else {
    ESP_LOGI(TAG, "Card inspection complete");
    led_signal_info();
  }
  portENTER_CRITICAL(&s_mux);
  s_result = result;
  s_is_running = false;
  portEXIT_CRITICAL(&s_mux);
  vTaskDelete(NULL);
}
