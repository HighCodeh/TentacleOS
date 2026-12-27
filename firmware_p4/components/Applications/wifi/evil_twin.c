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

#include "evil_twin.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "cJSON.h"
#include "led_control.h"
#include "spi_bridge.h"
#include "spi_protocol.h"
#include "spi_session.h"
#include "storage_assets.h"
#include "storage_impl.h"
#include "storage_read.h"
#include "storage_write.h"
#include "tos_path.h"
#include "tos_storage_paths.h"

static const char *TAG = "EVIL_TWIN";

#define EVIL_TWIN_MAX_SSID_LEN          32U
#define EVIL_TWIN_MAX_TEMPLATE_LEN      127U
#define EVIL_TWIN_MAX_TEMPLATE_SIZE     SPI_WIFI_EVIL_TWIN_TMPL_MAX_SIZE
#define EVIL_TWIN_MAX_CHUNK_SIZE        252U
#define EVIL_TWIN_SUBMISSION_FILE_MAX   131072U
#define EVIL_TWIN_SCAN_CHUNK_BYTES      256U
#define EVIL_TWIN_PATH_BUF_MAX          384U
#define EVIL_TWIN_SPI_TIMEOUT_MS        2000U
#define EVIL_TWIN_SUBMISSION_TIMEOUT_MS 1000U
#define EVIL_TWIN_TMPL_BEGIN_PAYLOAD    3U
#define EVIL_TWIN_START_RETRIES         3U
#define EVIL_TWIN_STOP_RETRIES          3U
#define EVIL_TWIN_RETRY_DELAY_MS        75U

typedef struct {
  uint8_t remaining;
  uint8_t min_cont;
  uint8_t max_cont;
} utf8_validator_t;

static size_t s_submission_count = 0;
static uint32_t s_session_id = SPI_SESSION_INVALID_ID;

static int compare_template_names(const void *left, const void *right);
static bool utf8_feed(utf8_validator_t *state, const uint8_t *buf, size_t len);
static bool utf8_finish(const utf8_validator_t *state);
static size_t bounded_string_length(const char *value, size_t max_length);
static bool file_is_valid_template(FILE *file,
                                   size_t size,
                                   evil_twin_catalog_cancel_cb_t cancel_cb,
                                   void *cancel_context);
static void catalog_insert_sorted(char names[][EVIL_TWIN_TMPL_NAME_MAX],
                                  bool has_thanks[],
                                  size_t *count,
                                  size_t capacity,
                                  const char *candidate,
                                  bool candidate_has_thanks,
                                  bool *out_truncated);

void evil_twin_start_attack(const char *ssid) {
  evil_twin_start_attack_with_bssid(ssid, NULL);
}

void evil_twin_start_attack_with_bssid(const char *ssid, const uint8_t *bssid) {
  evil_twin_start_attack_with_bssid_channel(ssid, bssid, 0);
}

void evil_twin_start_attack_with_bssid_channel(const char *ssid,
                                               const uint8_t *bssid,
                                               uint8_t channel) {
  if (ssid == NULL)
    return;
  if (s_session_id != SPI_SESSION_INVALID_ID) {
    evil_twin_stop_attack();
    if (s_session_id != SPI_SESSION_INVALID_ID) {
      ESP_LOGE(TAG, "Cannot start Evil Twin while the previous SPI session is stopping");
      return;
    }
  }
  size_t len = bounded_string_length(ssid, EVIL_TWIN_MAX_SSID_LEN);
  if (len == 0)
    return;
  uint8_t payload[2 + EVIL_TWIN_MAX_SSID_LEN + SPI_WIFI_EVIL_TWIN_BSSID_LEN +
                  SPI_WIFI_EVIL_TWIN_CHANNEL_LEN];
  uint8_t payload_len = (uint8_t)len;
  uint8_t *payload_data = (uint8_t *)ssid;
  if (bssid != NULL) {
    payload[0] = SPI_WIFI_EVIL_TWIN_PAYLOAD_VERSION;
    payload[1] = (uint8_t)len;
    memcpy(payload + 2, ssid, len);
    memcpy(payload + 2 + len, bssid, SPI_WIFI_EVIL_TWIN_BSSID_LEN);
    payload_len = (uint8_t)(2 + len + SPI_WIFI_EVIL_TWIN_BSSID_LEN);
    if (channel != 0) {
      payload[payload_len] = channel;
      payload_len = (uint8_t)(payload_len + SPI_WIFI_EVIL_TWIN_CHANNEL_LEN);
    }
    payload_data = payload;
  }
  uint32_t session_id = SPI_SESSION_INVALID_ID;
  for (uint32_t attempt = 0; attempt < EVIL_TWIN_START_RETRIES; attempt++) {
    session_id =
        spi_session_start(SPI_ID_WIFI_APP_EVIL_TWIN, payload_data, payload_len, NULL, NULL);
    if (session_id != SPI_SESSION_INVALID_ID)
      break;
    if (attempt + 1U < EVIL_TWIN_START_RETRIES)
      vTaskDelay(pdMS_TO_TICKS(EVIL_TWIN_RETRY_DELAY_MS));
  }
  if (session_id != SPI_SESSION_INVALID_ID) {
    s_session_id = session_id;
    s_submission_count = 0;
    led_signal_info();
  } else {
    ESP_LOGW(TAG, "Failed to start Evil Twin over SPI");
    led_signal_error();
  }
}

void evil_twin_start_attack_with_template(const char *ssid, const char *template_path) {
  if (ssid == NULL)
    return;
  size_t ssid_len = bounded_string_length(ssid, EVIL_TWIN_MAX_SSID_LEN);
  size_t tmpl_len =
      template_path != NULL ? bounded_string_length(template_path, EVIL_TWIN_MAX_TEMPLATE_LEN) : 0;
  if (ssid_len == 0)
    return;
  if (tmpl_len > EVIL_TWIN_MAX_TEMPLATE_LEN)
    tmpl_len = EVIL_TWIN_MAX_TEMPLATE_LEN;

  uint8_t payload[1 + EVIL_TWIN_MAX_SSID_LEN + 1 + EVIL_TWIN_MAX_TEMPLATE_LEN];
  payload[0] = (uint8_t)ssid_len;
  memcpy(payload + 1, ssid, ssid_len);
  payload[1 + ssid_len] = (uint8_t)tmpl_len;
  if (tmpl_len > 0) {
    memcpy(payload + 1 + ssid_len + 1, template_path, tmpl_len);
  }
  if (spi_bridge_send_command(SPI_ID_WIFI_EVIL_TWIN_TEMPLATE,
                              payload,
                              (uint8_t)(1 + ssid_len + 1 + tmpl_len),
                              NULL,
                              NULL,
                              0,
                              EVIL_TWIN_SPI_TIMEOUT_MS) == ESP_OK) {
    s_submission_count = 0;
    led_signal_info();
  } else {
    ESP_LOGW(TAG, "Failed to start Evil Twin (template) over SPI");
    led_signal_error();
  }
}

void evil_twin_stop_attack(void) {
  if (s_session_id != SPI_SESSION_INVALID_ID) {
    uint32_t session_id = s_session_id;
    esp_err_t stop_error = ESP_FAIL;
    for (uint32_t attempt = 0; attempt < EVIL_TWIN_STOP_RETRIES; attempt++) {
      stop_error = spi_session_stop(session_id);
      if (stop_error == ESP_OK || stop_error == ESP_ERR_NOT_FOUND) {
        s_session_id = SPI_SESSION_INVALID_ID;
        return;
      }
      if (attempt + 1U < EVIL_TWIN_STOP_RETRIES)
        vTaskDelay(pdMS_TO_TICKS(EVIL_TWIN_RETRY_DELAY_MS));
    }
    ESP_LOGE(TAG,
             "Failed to stop Evil Twin SPI session 0x%08lx after %u attempts: %s",
             (unsigned long)session_id,
             EVIL_TWIN_STOP_RETRIES,
             esp_err_to_name(stop_error));
    led_signal_error();
  }
}

void evil_twin_reset_submissions(void) {
  spi_bridge_send_command(
      SPI_ID_WIFI_EVIL_TWIN_RESET_SUBMISSIONS, NULL, 0, NULL, NULL, 0, EVIL_TWIN_SPI_TIMEOUT_MS);
  s_submission_count = 0;
}

size_t evil_twin_get_submission_count(void) {
  spi_header_t resp;
  uint8_t payload[1] = {0};
  if (spi_bridge_send_command(SPI_ID_WIFI_EVIL_TWIN_GET_SUBMISSION_COUNT,
                              NULL,
                              0,
                              &resp,
                              payload,
                              sizeof(payload),
                              EVIL_TWIN_SUBMISSION_TIMEOUT_MS) == ESP_OK)
    s_submission_count = payload[0];
  return s_submission_count;
}

esp_err_t evil_twin_get_submission(size_t index, char *out_buf, size_t len) {
  if (out_buf == NULL || len == 0 || index > UINT8_MAX)
    return ESP_ERR_INVALID_ARG;
  size_t offset = 0;
  size_t total_size = 0;
  while (offset < total_size || offset == 0) {
    uint8_t request[3] = {(uint8_t)index, (uint8_t)(offset & 0xFFU), (uint8_t)(offset >> 8)};
    uint8_t response[SPI_MAX_PAYLOAD] = {0};
    spi_header_t resp;
    esp_err_t err = spi_bridge_send_command(SPI_ID_WIFI_EVIL_TWIN_GET_SUBMISSION,
                                            request,
                                            sizeof(request),
                                            &resp,
                                            response,
                                            sizeof(response),
                                            EVIL_TWIN_SPI_TIMEOUT_MS);
    if (err != ESP_OK)
      return err;
    if (resp.length < SPI_WIFI_EVIL_TWIN_SUBMISSION_META_SIZE ||
        response[2] > resp.length - SPI_WIFI_EVIL_TWIN_SUBMISSION_META_SIZE)
      return ESP_ERR_INVALID_RESPONSE;
    size_t returned_total = (size_t)response[0] | ((size_t)response[1] << 8);
    size_t chunk_len = response[2];
    if (returned_total == 0 || returned_total >= len || offset + chunk_len > returned_total ||
        chunk_len == 0)
      return ESP_ERR_INVALID_SIZE;
    if (offset == 0)
      total_size = returned_total;
    else if (returned_total != total_size)
      return ESP_ERR_INVALID_RESPONSE;
    memcpy(out_buf + offset, response + SPI_WIFI_EVIL_TWIN_SUBMISSION_META_SIZE, chunk_len);
    offset += chunk_len;
    if (offset == total_size) {
      out_buf[offset] = '\0';
      return ESP_OK;
    }
  }
  return ESP_ERR_INVALID_RESPONSE;
}

bool evil_twin_is_hotspot_active(void) {
  return s_session_id != SPI_SESSION_INVALID_ID && spi_session_is_active(s_session_id);
}

esp_err_t evil_twin_get_hotspot_mac(uint8_t out_mac[6]) {
  if (out_mac == NULL)
    return ESP_ERR_INVALID_ARG;
  uint8_t interface = 1U;
  uint8_t payload[6] = {0};
  spi_header_t response;
  esp_err_t err = spi_bridge_send_command(SPI_ID_WIFI_GET_MAC,
                                          &interface,
                                          sizeof(interface),
                                          &response,
                                          payload,
                                          sizeof(payload),
                                          EVIL_TWIN_SUBMISSION_TIMEOUT_MS);
  if (err != ESP_OK)
    return err;
  if (response.length != sizeof(payload))
    return ESP_ERR_INVALID_RESPONSE;
  memcpy(out_mac, payload, sizeof(payload));
  return ESP_OK;
}

esp_err_t evil_twin_get_hotspot_client_count(uint8_t *out_count) {
  if (out_count == NULL)
    return ESP_ERR_INVALID_ARG;
  uint8_t payload[1] = {0};
  spi_header_t response;
  esp_err_t err = spi_bridge_send_command(SPI_ID_WIFI_GET_AP_CLIENT_COUNT,
                                          NULL,
                                          0,
                                          &response,
                                          payload,
                                          sizeof(payload),
                                          EVIL_TWIN_SUBMISSION_TIMEOUT_MS);
  if (err != ESP_OK)
    return err;
  if (response.length != sizeof(payload))
    return ESP_ERR_INVALID_RESPONSE;
  *out_count = payload[0];
  return ESP_OK;
}

esp_err_t evil_twin_get_hotspot_clients(evil_twin_hotspot_client_t out_clients[],
                                        size_t capacity,
                                        size_t *out_count) {
  if (out_clients == NULL || out_count == NULL || capacity == 0)
    return ESP_ERR_INVALID_ARG;
  uint8_t payload[1U + SPI_WIFI_AP_CLIENT_MAX * sizeof(spi_wifi_ap_client_t)] = {0};
  spi_header_t response;
  esp_err_t err = spi_bridge_send_command(SPI_ID_WIFI_GET_AP_CLIENTS,
                                          NULL,
                                          0,
                                          &response,
                                          payload,
                                          sizeof(payload),
                                          EVIL_TWIN_SUBMISSION_TIMEOUT_MS);
  if (err != ESP_OK)
    return err;
  size_t count = payload[0];
  if (count > SPI_WIFI_AP_CLIENT_MAX || count > capacity ||
      response.length < 1U + count * sizeof(spi_wifi_ap_client_t))
    return ESP_ERR_INVALID_RESPONSE;
  for (size_t index = 0; index < count; ++index) {
    spi_wifi_ap_client_t client;
    memcpy(&client, payload + 1U + index * sizeof(client), sizeof(client));
    memcpy(out_clients[index].mac, client.mac, sizeof(out_clients[index].mac));
    out_clients[index].rssi = client.rssi;
  }
  *out_count = count;
  return ESP_OK;
}

bool evil_twin_is_template_name_valid(const char *name) {
  if (name == NULL || name[0] == '\0' || name[0] == '.')
    return false;
  size_t len = bounded_string_length(name, EVIL_TWIN_TMPL_NAME_MAX);
  if (len == 0 || len >= EVIL_TWIN_TMPL_NAME_MAX)
    return false;
  if (!evil_twin_is_valid_utf8((const uint8_t *)name, len))
    return false;
  for (size_t i = 0; i < len; ++i) {
    unsigned char ch = (unsigned char)name[i];
    if (ch < 0x20U || ch == '/' || ch == '\\')
      return false;
  }
  return true;
}

bool evil_twin_is_valid_utf8(const uint8_t *data, size_t len) {
  if (data == NULL && len > 0)
    return false;
  utf8_validator_t state = {0, 0x80U, 0xBFU};
  if (len > 0 && !utf8_feed(&state, data, len))
    return false;
  return utf8_finish(&state);
}

bool evil_twin_is_template_file_valid(const char *path, size_t *out_size) {
  if (out_size != NULL)
    *out_size = 0;
  if (path == NULL || path[0] == '\0')
    return false;

  struct stat st;
  if (stat(path, &st) != 0 || !S_ISREG(st.st_mode))
    return false;
  if (st.st_size <= 0 || (size_t)st.st_size > EVIL_TWIN_MAX_TEMPLATE_SIZE)
    return false;

  FILE *file = fopen(path, "rb");
  if (file == NULL)
    return false;

  size_t size = (size_t)st.st_size;
  bool valid = file_is_valid_template(file, size, NULL, NULL);
  fclose(file);
  if (!valid)
    return false;

  if (out_size != NULL)
    *out_size = size;
  return true;
}

esp_err_t evil_twin_catalog_load(const char *dir_path, evil_twin_template_catalog_t *out_catalog) {
  return evil_twin_catalog_load_cap(dir_path, EVIL_TWIN_CATALOG_MAX, out_catalog);
}

esp_err_t evil_twin_catalog_load_cap(const char *dir_path,
                                     size_t capacity,
                                     evil_twin_template_catalog_t *out_catalog) {
  evil_twin_catalog_options_t options = {
      .dir_path = dir_path,
      .capacity = capacity,
      .is_cancelled = NULL,
      .cancel_context = NULL,
  };
  return evil_twin_catalog_load_with_options(&options, out_catalog);
}

esp_err_t evil_twin_catalog_load_with_options(const evil_twin_catalog_options_t *options,
                                              evil_twin_template_catalog_t *out_catalog) {
  if (options == NULL || out_catalog == NULL || options->capacity == 0)
    return ESP_ERR_INVALID_ARG;
  memset(out_catalog, 0, sizeof(*out_catalog));

  const char *base_dir = (options->dir_path != NULL && options->dir_path[0] != '\0')
                             ? options->dir_path
                             : TOS_PATH_CAPTIVE_TMPL;
  if (options->is_cancelled != NULL && options->is_cancelled(options->cancel_context))
    return ESP_ERR_INVALID_STATE;
  DIR *dir = opendir(base_dir);
  if (dir == NULL) {
    ESP_LOGW(TAG, "Cannot open templates dir %s (errno=%d)", base_dir, errno);
    return (errno == ENOENT) ? ESP_ERR_NOT_FOUND : ESP_FAIL;
  }

  char (*names)[EVIL_TWIN_TMPL_NAME_MAX] =
      heap_caps_calloc(options->capacity, sizeof(*names), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (names == NULL) {
    closedir(dir);
    ESP_LOGE(TAG, "Failed to allocate %zu template slots in PSRAM", options->capacity);
    return ESP_ERR_NO_MEM;
  }
  bool *has_thanks =
      heap_caps_calloc(options->capacity, sizeof(*has_thanks), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (has_thanks == NULL) {
    free(names);
    closedir(dir);
    ESP_LOGE(TAG, "Failed to allocate template metadata in PSRAM");
    return ESP_ERR_NO_MEM;
  }

  size_t count = 0;
  size_t skipped = 0;
  bool is_truncated = false;
  struct dirent *entry;

  while ((entry = readdir(dir)) != NULL) {
    if (options->is_cancelled != NULL && options->is_cancelled(options->cancel_context)) {
      closedir(dir);
      free(names);
      free(has_thanks);
      return ESP_ERR_INVALID_STATE;
    }
    if (!evil_twin_is_template_name_valid(entry->d_name))
      continue;

    char template_dir[EVIL_TWIN_PATH_BUF_MAX];
    if (tos_path_join(base_dir, entry->d_name, template_dir, sizeof(template_dir)) != ESP_OK) {
      skipped++;
      continue;
    }

    struct stat st;
    if (stat(template_dir, &st) != 0 || !S_ISDIR(st.st_mode))
      continue;

    char index_path[EVIL_TWIN_PATH_BUF_MAX];
    if (tos_path_join(template_dir, "index.html", index_path, sizeof(index_path)) != ESP_OK) {
      skipped++;
      continue;
    }

    struct stat index_st;
    if (stat(index_path, &index_st) != 0 || !S_ISREG(index_st.st_mode) || index_st.st_size <= 0 ||
        (size_t)index_st.st_size > EVIL_TWIN_MAX_TEMPLATE_SIZE) {
      skipped++;
      continue;
    }

    FILE *file = fopen(index_path, "rb");
    bool is_valid = false;
    if (file != NULL) {
      is_valid = file_is_valid_template(
          file, (size_t)index_st.st_size, options->is_cancelled, options->cancel_context);
      fclose(file);
    }
    if (options->is_cancelled != NULL && options->is_cancelled(options->cancel_context)) {
      closedir(dir);
      free(names);
      free(has_thanks);
      return ESP_ERR_INVALID_STATE;
    }
    if (!is_valid) {
      skipped++;
      continue;
    }

    char thanks_path[EVIL_TWIN_PATH_BUF_MAX];
    bool candidate_has_thanks = false;
    if (tos_path_join(template_dir, "thank_you.html", thanks_path, sizeof(thanks_path)) == ESP_OK) {
      struct stat thanks_st;
      if (stat(thanks_path, &thanks_st) == 0 && S_ISREG(thanks_st.st_mode)) {
        if (thanks_st.st_size > 0 && (size_t)thanks_st.st_size <= EVIL_TWIN_MAX_TEMPLATE_SIZE) {
          FILE *thanks_file = fopen(thanks_path, "rb");
          if (thanks_file != NULL) {
            candidate_has_thanks = file_is_valid_template(thanks_file,
                                                          (size_t)thanks_st.st_size,
                                                          options->is_cancelled,
                                                          options->cancel_context);
            fclose(thanks_file);
          }
          if (!candidate_has_thanks)
            skipped++;
        } else {
          skipped++;
        }
      }
    }
    if (options->is_cancelled != NULL && options->is_cancelled(options->cancel_context)) {
      closedir(dir);
      free(names);
      free(has_thanks);
      return ESP_ERR_INVALID_STATE;
    }

    catalog_insert_sorted(names,
                          has_thanks,
                          &count,
                          options->capacity,
                          entry->d_name,
                          candidate_has_thanks,
                          &is_truncated);
  }
  closedir(dir);

  out_catalog->names = names;
  out_catalog->has_thanks = has_thanks;
  out_catalog->count = count;
  out_catalog->capacity = options->capacity;
  out_catalog->skipped_template_count = skipped;
  out_catalog->is_truncated = is_truncated;
  return ESP_OK;
}

void evil_twin_catalog_free(evil_twin_template_catalog_t *catalog) {
  if (catalog == NULL)
    return;
  free(catalog->names);
  free(catalog->has_thanks);
  memset(catalog, 0, sizeof(*catalog));
}

esp_err_t evil_twin_list_templates(const char *dir_path,
                                   char out_names[][EVIL_TWIN_TMPL_NAME_MAX],
                                   size_t max_count,
                                   size_t *out_count) {
  if (out_names == NULL || out_count == NULL || max_count == 0)
    return ESP_ERR_INVALID_ARG;
  *out_count = 0;

  evil_twin_template_catalog_t catalog;
  esp_err_t err = evil_twin_catalog_load(dir_path, &catalog);
  if (err != ESP_OK)
    return err;

  size_t copy_count = (catalog.count < max_count) ? catalog.count : max_count;
  for (size_t i = 0; i < copy_count; ++i)
    memcpy(out_names[i], catalog.names[i], EVIL_TWIN_TMPL_NAME_MAX);
  *out_count = copy_count;
  evil_twin_catalog_free(&catalog);
  return ESP_OK;
}

bool evil_twin_upload_template(const char *path) {
  return evil_twin_upload_template_slot(path, SPI_WIFI_EVIL_TWIN_TMPL_INDEX);
}

bool evil_twin_upload_template_slot(const char *path, uint8_t slot) {
  if (path == NULL || path[0] == '\0' || slot > SPI_WIFI_EVIL_TWIN_TMPL_THANKS)
    return false;

  char *html = NULL;
  size_t size = 0;
  bool is_ok = false;

  FILE *f = fopen(path, "rb");
  if (f != NULL) {
    if (fseek(f, 0, SEEK_END) == 0) {
      long file_len = ftell(f);
      if (file_len > 0 && (size_t)file_len <= EVIL_TWIN_MAX_TEMPLATE_SIZE &&
          fseek(f, 0, SEEK_SET) == 0) {
        size = (size_t)file_len;
        html = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (html == NULL) {
          ESP_LOGE(TAG, "Failed to allocate %zu bytes in PSRAM for template", size);
          fclose(f);
          goto cleanup;
        }
        size_t got = fread(html, 1, size, f);
        if (got != size) {
          ESP_LOGE(TAG, "Incomplete template read: %zu/%zu", got, size);
          fclose(f);
          goto cleanup;
        }
      }
    }
    fclose(f);
  }

  if (html == NULL) {
    html = (char *)storage_assets_load_file(path, &size);
  }

  if (html == NULL || size == 0 || size > EVIL_TWIN_MAX_TEMPLATE_SIZE) {
    ESP_LOGE(TAG, "Failed to read valid template: %s (size=%zu)", path, size);
    goto cleanup;
  }

  if (!evil_twin_is_valid_utf8((const uint8_t *)html, size)) {
    ESP_LOGE(TAG, "Template is not valid UTF-8: %s", path);
    goto cleanup;
  }

  uint8_t begin_payload[EVIL_TWIN_TMPL_BEGIN_PAYLOAD];
  begin_payload[0] = (uint8_t)(size & 0xFFU);
  begin_payload[1] = (uint8_t)((size >> 8) & 0xFFU);
  begin_payload[2] = slot;
  if (spi_bridge_send_command(SPI_ID_WIFI_EVIL_TWIN_TMPL_BEGIN,
                              begin_payload,
                              sizeof(begin_payload),
                              NULL,
                              NULL,
                              0,
                              EVIL_TWIN_SPI_TIMEOUT_MS) != ESP_OK) {
    ESP_LOGE(TAG, "Template BEGIN failed for slot %u", slot);
    goto cleanup;
  }

  size_t offset = 0;
  while (offset < size) {
    size_t chunk = size - offset;
    if (chunk > EVIL_TWIN_MAX_CHUNK_SIZE)
      chunk = EVIL_TWIN_MAX_CHUNK_SIZE;
    if (spi_bridge_send_command(SPI_ID_WIFI_EVIL_TWIN_TMPL_CHUNK,
                                (uint8_t *)(html + offset),
                                (uint8_t)chunk,
                                NULL,
                                NULL,
                                0,
                                EVIL_TWIN_SPI_TIMEOUT_MS) != ESP_OK) {
      ESP_LOGE(TAG, "Template CHUNK failed for slot %u at offset %u", slot, (unsigned)offset);
      (void)evil_twin_clear_templates(slot);
      goto cleanup;
    }
    offset += chunk;
  }

  ESP_LOGI(TAG, "Template uploaded: slot=%u size=%u bytes", slot, (unsigned)size);
  is_ok = true;

cleanup:
  free(html);
  return is_ok;
}

bool evil_twin_clear_templates(uint8_t slot) {
  if (slot > SPI_WIFI_EVIL_TWIN_TMPL_ALL)
    return false;
  uint8_t payload[1] = {slot};
  if (spi_bridge_send_command(SPI_ID_WIFI_EVIL_TWIN_TMPL_CLEAR,
                              payload,
                              sizeof(payload),
                              NULL,
                              NULL,
                              0,
                              EVIL_TWIN_SPI_TIMEOUT_MS) != ESP_OK) {
    ESP_LOGW(TAG, "Template CLEAR failed for slot %u", slot);
    return false;
  }
  return true;
}

esp_err_t evil_twin_save_submission(const char *submission_json) {
  if (submission_json == NULL || submission_json[0] == '\0')
    return ESP_ERR_INVALID_ARG;

  const char *json_path = TOS_PATH_WIFI_LOOT_CAPTIVE "/subs.json";
  char *buf = NULL;
  cJSON *root = NULL;
  cJSON *entry = NULL;
  char *json_str = NULL;
  esp_err_t err = ESP_FAIL;

  entry = cJSON_Parse(submission_json);
  if (entry == NULL || !cJSON_IsObject(entry)) {
    cJSON_Delete(entry);
    return ESP_ERR_INVALID_ARG;
  }

  size_t file_size = 0;
  esp_err_t file_status = storage_file_get_size(json_path, &file_size);
  if (file_status == ESP_OK && file_size > 0) {
    if (file_size >= EVIL_TWIN_SUBMISSION_FILE_MAX) {
      ESP_LOGE(TAG, "subs.json exceeds %u bytes", EVIL_TWIN_SUBMISSION_FILE_MAX);
      led_signal_error();
      err = ESP_ERR_INVALID_SIZE;
      goto cleanup;
    }
    buf = heap_caps_malloc(file_size + 1U, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buf == NULL) {
      ESP_LOGE(TAG, "Failed to allocate %zu bytes in PSRAM for subs.json", file_size + 1U);
      led_signal_error();
      err = ESP_ERR_NO_MEM;
      goto cleanup;
    }
    if (storage_read_string(json_path, buf, file_size + 1U) != ESP_OK) {
      err = ESP_FAIL;
      goto cleanup;
    }
    root = cJSON_Parse(buf);
    if (root == NULL || !cJSON_IsArray(root)) {
      ESP_LOGE(TAG, "subs.json is not a JSON array; refusing to overwrite it");
      err = ESP_ERR_INVALID_STATE;
      goto cleanup;
    }
  } else if (file_status != ESP_OK && file_status != ESP_ERR_NOT_FOUND) {
    ESP_LOGE(TAG, "Failed to inspect subs.json: %s", esp_err_to_name(file_status));
    err = file_status;
    goto cleanup;
  }

  if (root == NULL) {
    root = cJSON_CreateArray();
    if (root == NULL) {
      ESP_LOGE(TAG, "Failed to create subs JSON array");
      led_signal_error();
      err = ESP_ERR_NO_MEM;
      goto cleanup;
    }
  }

  cJSON_AddItemToArray(root, entry);
  entry = NULL;

  json_str = cJSON_PrintUnformatted(root);
  if (json_str == NULL) {
    ESP_LOGE(TAG, "Failed to serialize subs JSON");
    led_signal_error();
    err = ESP_ERR_NO_MEM;
    goto cleanup;
  }

  if (strlen(json_str) >= EVIL_TWIN_SUBMISSION_FILE_MAX) {
    ESP_LOGE(TAG, "subs.json would exceed %u bytes", EVIL_TWIN_SUBMISSION_FILE_MAX);
    led_signal_error();
    err = ESP_ERR_INVALID_SIZE;
    goto cleanup;
  }

  err = storage_write_string(json_path, json_str);
  if (err == ESP_OK) {
    ESP_LOGI(TAG, "Submission saved to SD: %s", json_path);
    led_signal_info();
  } else {
    ESP_LOGE(TAG, "Failed to save submission to SD: %s (%s)", json_path, esp_err_to_name(err));
    led_signal_error();
  }

cleanup:
  cJSON_Delete(entry);
  free(json_str);
  cJSON_Delete(root);
  free(buf);
  return err;
}

static size_t bounded_string_length(const char *value, size_t max_length) {
  size_t length = 0U;
  while (length < max_length && value[length] != '\0')
    length++;
  return length;
}

static int compare_template_names(const void *left, const void *right) {
  int cmp = strcasecmp((const char *)left, (const char *)right);
  return (cmp != 0) ? cmp : strcmp((const char *)left, (const char *)right);
}

static void catalog_insert_sorted(char names[][EVIL_TWIN_TMPL_NAME_MAX],
                                  bool has_thanks[],
                                  size_t *count,
                                  size_t capacity,
                                  const char *candidate,
                                  bool candidate_has_thanks,
                                  bool *out_truncated) {
  if (count == NULL || out_truncated == NULL || capacity == 0)
    return;

  if (*count == capacity) {
    *out_truncated = true;
    if (compare_template_names(candidate, names[capacity - 1]) >= 0)
      return;
  } else {
    (*count)++;
  }

  size_t pos = *count - 1;
  while (pos > 0 && compare_template_names(candidate, names[pos - 1]) < 0) {
    memcpy(names[pos], names[pos - 1], EVIL_TWIN_TMPL_NAME_MAX);
    has_thanks[pos] = has_thanks[pos - 1];
    pos--;
  }
  strncpy(names[pos], candidate, EVIL_TWIN_TMPL_NAME_MAX - 1);
  names[pos][EVIL_TWIN_TMPL_NAME_MAX - 1] = '\0';
  has_thanks[pos] = candidate_has_thanks;
}

static bool utf8_feed(utf8_validator_t *state, const uint8_t *buf, size_t len) {
  for (size_t i = 0; i < len; ++i) {
    uint8_t byte = buf[i];
    if (byte == 0x00U)
      return false;

    if (state->remaining > 0) {
      if (byte < state->min_cont || byte > state->max_cont)
        return false;
      state->remaining--;
      state->min_cont = 0x80U;
      state->max_cont = 0xBFU;
      continue;
    }

    if (byte <= 0x7FU) {
      continue;
    }
    if (byte >= 0xC2U && byte <= 0xDFU) {
      state->remaining = 1;
      state->min_cont = 0x80U;
      state->max_cont = 0xBFU;
    } else if (byte == 0xE0U) {
      state->remaining = 2;
      state->min_cont = 0xA0U;
      state->max_cont = 0xBFU;
    } else if ((byte >= 0xE1U && byte <= 0xECU) || byte == 0xEEU || byte == 0xEFU) {
      state->remaining = 2;
      state->min_cont = 0x80U;
      state->max_cont = 0xBFU;
    } else if (byte == 0xEDU) {
      state->remaining = 2;
      state->min_cont = 0x80U;
      state->max_cont = 0x9FU;
    } else if (byte == 0xF0U) {
      state->remaining = 3;
      state->min_cont = 0x90U;
      state->max_cont = 0xBFU;
    } else if (byte >= 0xF1U && byte <= 0xF3U) {
      state->remaining = 3;
      state->min_cont = 0x80U;
      state->max_cont = 0xBFU;
    } else if (byte == 0xF4U) {
      state->remaining = 3;
      state->min_cont = 0x80U;
      state->max_cont = 0x8FU;
    } else {
      return false;
    }
  }
  return true;
}

static bool utf8_finish(const utf8_validator_t *state) {
  return state->remaining == 0;
}

static bool file_is_valid_template(FILE *file,
                                   size_t size,
                                   evil_twin_catalog_cancel_cb_t cancel_cb,
                                   void *cancel_context) {
  uint8_t *data = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (data == NULL) {
    ESP_LOGE(TAG, "Failed to allocate %zu bytes for template validation", size);
    return false;
  }
  size_t offset = 0;
  bool is_valid = true;
  while (offset < size) {
    if (cancel_cb != NULL && cancel_cb(cancel_context)) {
      is_valid = false;
      break;
    }
    size_t want = size - offset;
    if (want > EVIL_TWIN_SCAN_CHUNK_BYTES)
      want = EVIL_TWIN_SCAN_CHUNK_BYTES;
    size_t got = fread(data + offset, 1, want, file);
    if (got == 0) {
      is_valid = false;
      break;
    }
    offset += got;
  }
  if (is_valid)
    is_valid = evil_twin_is_valid_utf8(data, size);
  free(data);
  return is_valid;
}
