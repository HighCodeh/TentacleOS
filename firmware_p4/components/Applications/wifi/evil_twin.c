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

#define EVIL_TWIN_MAX_SSID_LEN       32U
#define EVIL_TWIN_MAX_TEMPLATE_LEN   127U
#define EVIL_TWIN_MAX_PASSWORD_LEN   64U
#define EVIL_TWIN_MAX_TEMPLATE_SIZE  SPI_WIFI_EVIL_TWIN_TMPL_MAX_SIZE
#define EVIL_TWIN_MAX_CHUNK_SIZE     252U
#define EVIL_TWIN_PASSWORD_FILE_MAX  16384U
#define EVIL_TWIN_SCAN_CHUNK_BYTES   256U
#define EVIL_TWIN_PATH_BUF_MAX       384U
#define EVIL_TWIN_SPI_TIMEOUT_MS     2000U
#define EVIL_TWIN_HAS_PW_TIMEOUT_MS  1000U
#define EVIL_TWIN_TMPL_BEGIN_PAYLOAD 3U

typedef struct {
  uint8_t remaining;
  uint8_t min_cont;
  uint8_t max_cont;
} utf8_validator_t;

static bool s_has_password = false;
static uint32_t s_session_id = SPI_SESSION_INVALID_ID;

static int compare_template_names(const void *left, const void *right);
static bool has_html_extension(const char *name);
static bool utf8_feed(utf8_validator_t *state, const uint8_t *buf, size_t len);
static bool utf8_finish(const utf8_validator_t *state);
static bool file_is_valid_template(FILE *file,
                                   size_t size,
                                   evil_twin_catalog_cancel_cb_t cancel_cb,
                                   void *cancel_context);
static bool ends_with_ci(const char *str, const char *suffix);
static void catalog_insert_sorted_full(char names[][EVIL_TWIN_TMPL_NAME_MAX],
                                       size_t capacity,
                                       const char *candidate);

void evil_twin_start_attack(const char *ssid) {
  if (ssid == NULL)
    return;
  size_t len = strnlen(ssid, EVIL_TWIN_MAX_SSID_LEN);
  if (len == 0)
    return;
  s_session_id =
      spi_session_start(SPI_ID_WIFI_APP_EVIL_TWIN, (uint8_t *)ssid, (uint8_t)len, NULL, NULL);
  if (s_session_id != SPI_SESSION_INVALID_ID) {
    s_has_password = false;
    led_signal_info();
  } else {
    ESP_LOGW(TAG, "Failed to start Evil Twin over SPI");
    led_signal_error();
  }
}

void evil_twin_start_attack_with_template(const char *ssid, const char *template_path) {
  if (ssid == NULL)
    return;
  size_t ssid_len = strnlen(ssid, EVIL_TWIN_MAX_SSID_LEN);
  size_t tmpl_len = template_path != NULL ? strnlen(template_path, EVIL_TWIN_MAX_TEMPLATE_LEN) : 0;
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
    s_has_password = false;
    led_signal_info();
  } else {
    ESP_LOGW(TAG, "Failed to start Evil Twin (template) over SPI");
    led_signal_error();
  }
}

void evil_twin_stop_attack(void) {
  if (s_session_id != SPI_SESSION_INVALID_ID) {
    spi_session_stop(s_session_id);
    s_session_id = SPI_SESSION_INVALID_ID;
  }
}

void evil_twin_reset_capture(void) {
  spi_bridge_send_command(
      SPI_ID_WIFI_EVIL_TWIN_RESET_CAPTURE, NULL, 0, NULL, NULL, 0, EVIL_TWIN_SPI_TIMEOUT_MS);
  s_has_password = false;
}

bool evil_twin_has_password(void) {
  spi_header_t resp;
  uint8_t payload[1] = {0};
  if (spi_bridge_send_command(SPI_ID_WIFI_EVIL_TWIN_HAS_PASSWORD,
                              NULL,
                              0,
                              &resp,
                              payload,
                              sizeof(payload),
                              EVIL_TWIN_HAS_PW_TIMEOUT_MS) == ESP_OK) {
    s_has_password = (payload[0] != 0);
  }
  return s_has_password;
}

void evil_twin_get_last_password(char *out_buf, size_t len) {
  if (out_buf == NULL || len == 0)
    return;
  spi_header_t resp;
  uint8_t payload[EVIL_TWIN_MAX_PASSWORD_LEN] = {0};
  if (spi_bridge_send_command(SPI_ID_WIFI_EVIL_TWIN_GET_PASSWORD,
                              NULL,
                              0,
                              &resp,
                              payload,
                              sizeof(payload),
                              EVIL_TWIN_SPI_TIMEOUT_MS) == ESP_OK) {
    payload[sizeof(payload) - 1] = '\0';
    strncpy(out_buf, (char *)payload, len - 1);
    out_buf[len - 1] = '\0';
    s_has_password = (out_buf[0] != '\0');
    return;
  }
  out_buf[0] = '\0';
}

bool evil_twin_is_template_name_valid(const char *name) {
  if (name == NULL || name[0] == '\0' || name[0] == '.')
    return false;
  size_t len = strnlen(name, EVIL_TWIN_TMPL_NAME_MAX);
  if (len == 0 || len >= EVIL_TWIN_TMPL_NAME_MAX)
    return false;
  if (!evil_twin_is_valid_utf8((const uint8_t *)name, len))
    return false;
  for (size_t i = 0; i < len; ++i) {
    unsigned char ch = (unsigned char)name[i];
    if (ch < 0x20U || ch == '/' || ch == '\\')
      return false;
  }
  return has_html_extension(name);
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

  size_t count = 0;
  size_t skipped = 0;
  bool is_truncated = false;
  bool is_sorted_full = false;
  struct dirent *entry;

  while ((entry = readdir(dir)) != NULL) {
    if (options->is_cancelled != NULL && options->is_cancelled(options->cancel_context)) {
      closedir(dir);
      free(names);
      return ESP_ERR_INVALID_STATE;
    }
    if (!evil_twin_is_template_name_valid(entry->d_name))
      continue;

    char full_path[EVIL_TWIN_PATH_BUF_MAX];
    if (tos_path_join(base_dir, entry->d_name, full_path, sizeof(full_path)) != ESP_OK) {
      skipped++;
      continue;
    }

    struct stat st;
    if (stat(full_path, &st) != 0 || !S_ISREG(st.st_mode))
      continue;
    if (st.st_size <= 0 || (size_t)st.st_size > EVIL_TWIN_MAX_TEMPLATE_SIZE) {
      skipped++;
      continue;
    }

    FILE *file = fopen(full_path, "rb");
    bool is_valid = false;
    if (file != NULL) {
      is_valid = file_is_valid_template(
          file, (size_t)st.st_size, options->is_cancelled, options->cancel_context);
      fclose(file);
    }
    if (options->is_cancelled != NULL && options->is_cancelled(options->cancel_context)) {
      closedir(dir);
      free(names);
      return ESP_ERR_INVALID_STATE;
    }
    if (!is_valid) {
      skipped++;
      continue;
    }

    if (count < options->capacity) {
      strncpy(names[count], entry->d_name, EVIL_TWIN_TMPL_NAME_MAX - 1);
      names[count][EVIL_TWIN_TMPL_NAME_MAX - 1] = '\0';
      count++;
    } else {
      if (!is_sorted_full) {
        qsort(names, count, sizeof(names[0]), compare_template_names);
        is_sorted_full = true;
      }
      is_truncated = true;
      catalog_insert_sorted_full(names, options->capacity, entry->d_name);
    }
  }
  closedir(dir);

  if (count > 1 && !is_sorted_full)
    qsort(names, count, sizeof(names[0]), compare_template_names);

  out_catalog->names = names;
  out_catalog->count = count;
  out_catalog->capacity = options->capacity;
  out_catalog->skipped_html_count = skipped;
  out_catalog->is_truncated = is_truncated;
  return ESP_OK;
}

void evil_twin_catalog_free(evil_twin_template_catalog_t *catalog) {
  if (catalog == NULL)
    return;
  free(catalog->names);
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

int evil_twin_find_paired_thanks(const char *index_name,
                                 const char names[][EVIL_TWIN_TMPL_NAME_MAX],
                                 size_t count) {
  if (index_name == NULL || names == NULL || count == 0)
    return -1;

  const char *dot = strrchr(index_name, '.');
  size_t stem_len = (dot != NULL) ? (size_t)(dot - index_name) : strlen(index_name);
  if (stem_len == 0 || stem_len >= EVIL_TWIN_TMPL_NAME_MAX)
    return -1;

  char stem[EVIL_TWIN_TMPL_NAME_MAX];
  memcpy(stem, index_name, stem_len);
  stem[stem_len] = '\0';

  if (ends_with_ci(stem, "_index")) {
    stem[stem_len - 6] = '\0';
  }

  static const char *const SUFFIXES[] = {
      "_thank_you.html",
      "_thank_you.htm",
      "_thanks.html",
      "_thanks.htm",
      "_obrigado.html",
      "_obrigado.htm",
  };

  char candidate[EVIL_TWIN_TMPL_NAME_MAX];
  for (size_t s = 0; s < sizeof(SUFFIXES) / sizeof(SUFFIXES[0]); ++s) {
    int written = snprintf(candidate, sizeof(candidate), "%s%s", stem, SUFFIXES[s]);
    if (written < 0 || (size_t)written >= sizeof(candidate))
      continue;
    for (size_t i = 0; i < count; ++i) {
      if (strcasecmp(names[i], candidate) == 0 && strcasecmp(names[i], index_name) != 0)
        return (int)i;
    }
  }
  return -1;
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

esp_err_t evil_twin_save_password(const char *password) {
  if (password == NULL || password[0] == '\0')
    return ESP_ERR_INVALID_ARG;

  const char *json_path = TOS_PATH_CAPTIVE "/passwords.json";
  char *buf = NULL;
  cJSON *root = NULL;
  char *json_str = NULL;
  esp_err_t err = ESP_FAIL;

  size_t file_size = 0;
  if (storage_file_get_size(json_path, &file_size) == ESP_OK && file_size > 0) {
    if (file_size >= EVIL_TWIN_PASSWORD_FILE_MAX) {
      ESP_LOGE(TAG, "passwords.json exceeds %u bytes", EVIL_TWIN_PASSWORD_FILE_MAX);
      led_signal_error();
      err = ESP_ERR_INVALID_SIZE;
      goto cleanup;
    }
    buf = heap_caps_malloc(file_size + 1U, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buf == NULL) {
      ESP_LOGE(TAG, "Failed to allocate %zu bytes in PSRAM for passwords.json", file_size + 1U);
      led_signal_error();
      err = ESP_ERR_NO_MEM;
      goto cleanup;
    }
    if (storage_read_string(json_path, buf, file_size + 1U) == ESP_OK) {
      root = cJSON_Parse(buf);
      if (root != NULL && !cJSON_IsArray(root)) {
        ESP_LOGW(TAG, "passwords.json root is not an array; recreating");
        cJSON_Delete(root);
        root = NULL;
      }
    }
  }

  if (root == NULL) {
    root = cJSON_CreateArray();
    if (root == NULL) {
      ESP_LOGE(TAG, "Failed to create passwords JSON array");
      led_signal_error();
      err = ESP_ERR_NO_MEM;
      goto cleanup;
    }
  }

  cJSON *entry = cJSON_CreateObject();
  if (entry == NULL || cJSON_AddStringToObject(entry, "password", password) == NULL) {
    cJSON_Delete(entry);
    ESP_LOGE(TAG, "Failed to allocate password JSON entry");
    led_signal_error();
    err = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  cJSON_AddItemToArray(root, entry);

  json_str = cJSON_PrintUnformatted(root);
  if (json_str == NULL) {
    ESP_LOGE(TAG, "Failed to serialize passwords JSON");
    led_signal_error();
    err = ESP_ERR_NO_MEM;
    goto cleanup;
  }

  err = storage_write_string(json_path, json_str);
  if (err == ESP_OK) {
    ESP_LOGI(TAG, "Password saved to SD: %s", json_path);
    led_signal_info();
  } else {
    ESP_LOGE(TAG, "Failed to save password to SD: %s (%s)", json_path, esp_err_to_name(err));
    led_signal_error();
  }

cleanup:
  free(json_str);
  cJSON_Delete(root);
  free(buf);
  return err;
}

static int compare_template_names(const void *left, const void *right) {
  int cmp = strcasecmp((const char *)left, (const char *)right);
  return (cmp != 0) ? cmp : strcmp((const char *)left, (const char *)right);
}

static void catalog_insert_sorted_full(char names[][EVIL_TWIN_TMPL_NAME_MAX],
                                       size_t capacity,
                                       const char *candidate) {
  if (capacity == 0 || compare_template_names(candidate, names[capacity - 1]) >= 0)
    return;
  size_t pos = capacity - 1;
  while (pos > 0 && compare_template_names(candidate, names[pos - 1]) < 0) {
    memcpy(names[pos], names[pos - 1], EVIL_TWIN_TMPL_NAME_MAX);
    pos--;
  }
  strncpy(names[pos], candidate, EVIL_TWIN_TMPL_NAME_MAX - 1);
  names[pos][EVIL_TWIN_TMPL_NAME_MAX - 1] = '\0';
}

static bool has_html_extension(const char *name) {
  return ends_with_ci(name, ".html") || ends_with_ci(name, ".htm");
}

static bool ends_with_ci(const char *str, const char *suffix) {
  size_t str_len = strlen(str);
  size_t suffix_len = strlen(suffix);
  if (str_len <= suffix_len)
    return false;
  return strcasecmp(str + (str_len - suffix_len), suffix) == 0;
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
