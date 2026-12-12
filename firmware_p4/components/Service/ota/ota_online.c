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

#include "ota_online.h"
#include "ota_audit.h"

#include <errno.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdatomic.h>

#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_flash.h"
#include "esp_flash_partitions.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "firmware_crypto.h"
#include "nvs.h"

#include "c5_flasher.h"
#include "ethernet_share.h"
#include "led_control.h"
#include "ota_service.h"
#include "ota_migration.h"
#include "battery_service.h"
#include "vfs_core.h"
#include "esp_system.h"
#include "power_manager.h"
#include "spi_bridge.h"
#include "sys_prio.h"
#include "vfs_sdcard.h"

#define ONLINE_VERSION_PARTS         3
#define ONLINE_VERSION_SIDES         2
#define ONLINE_DECIMAL_BASE          10
#define ONLINE_PORT_MAX              65535
#define ONLINE_DNS_LABEL_MAX         63
#define ONLINE_IPV4_OCTETS           4
#define ONLINE_NET_PRIVATE_A         10
#define ONLINE_NET_LOOPBACK          127
#define ONLINE_NET_PRIVATE_B         172
#define ONLINE_NET_PRIVATE_B_MIN     16
#define ONLINE_NET_PRIVATE_B_MAX     31
#define ONLINE_NET_PRIVATE_C         192
#define ONLINE_NET_PRIVATE_C_SECOND  168
#define ONLINE_NET_LINK_LOCAL        169
#define ONLINE_NET_LINK_LOCAL_SECOND 254
#define ONLINE_STACK_SIZE            10240
#define ONLINE_JSON_MAX              8192
#define ONLINE_BUFFER_SIZE           4096
#define ONLINE_MAX_IMAGE             (6 * 1024 * 1024)
#define ONLINE_RPC_MS                1500
#define ONLINE_STALL_US              20000000LL
#define ONLINE_LINK_US               90000000LL
#define ONLINE_STOP_US               10000000LL
#define ONLINE_POLL_MS               20
#define ONLINE_SYNC_MS               500
#define ONLINE_PERCENT_MAX           100
#define ONLINE_HASH_SIZE             32
#define ONLINE_HASH_TEXT_SIZE        64
#define ONLINE_MANIFEST_SCHEMA       1
#define ONLINE_TRANSPORT_VERSION     1
#define ONLINE_C5_PATH               "/sdcard/c5/TentacleOS_C5.bin"
#define ONLINE_P4_PART               "/sdcard/update/online-p4.part"
#define ONLINE_C5_PART               "/sdcard/update/online-c5.part"
#define ONLINE_TARGET_COUNT          2
#define ONLINE_P4                    0
#define ONLINE_C5                    1
#define ONLINE_MIGRATION_MIN_MV      3700U
#define ONLINE_POWER_FRESH_US        5000000LL
#define ONLINE_BACKUP_MARGIN         (1024U * 1024U)
#define ONLINE_MIGRATION_WAIT_US     300000000LL

typedef struct {
  char url[OTA_ONLINE_URL_SIZE];
  uint32_t size;
  uint8_t sha[ONLINE_HASH_SIZE];
  uint8_t partition_sha[ONLINE_HASH_SIZE];
  uint8_t elf_sha[ONLINE_HASH_SIZE];
  uint8_t from_sha[ONLINE_HASH_SIZE];
  char table_url[OTA_ONLINE_URL_SIZE];
} ota_online_image_t;

static const char *TAG = "OTA_ONLINE";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static ota_online_snapshot_t s_snapshot;
static atomic_bool s_cancel;
static ota_online_action_t s_action;
static bool s_use_ethernet;
static bool s_has_download;
static int s_release_order;
static bool s_is_migration;
static bool s_is_committing;
static bool s_has_power_hold;
static char s_server[OTA_ONLINE_URL_SIZE];
static ota_online_image_t s_images[ONLINE_TARGET_COUNT];
static const char *s_paths[ONLINE_TARGET_COUNT] = {ONLINE_P4_PART, ONLINE_C5_PART};
static const char *s_table_paths[ONLINE_TARGET_COUNT] = {"/sdcard/update/online-p4.table",
                                                         "/sdcard/update/online-c5.table"};

static void publish(ota_online_state_t state, uint32_t count, uint32_t total, const char *message) {
  portENTER_CRITICAL(&s_lock);
  s_snapshot.state = state;
  s_snapshot.received = count;
  s_snapshot.total = total;
  s_snapshot.percent = total ? (uint64_t)count * ONLINE_PERCENT_MAX / total : 0;
  snprintf(s_snapshot.message, sizeof(s_snapshot.message), "%s", message);
  portEXIT_CRITICAL(&s_lock);
}

void ota_online_get(ota_online_snapshot_t *out) {
  if (out == NULL)
    return;
  portENTER_CRITICAL(&s_lock);
  *out = s_snapshot;
  portEXIT_CRITICAL(&s_lock);
  if (out->state == OTA_ONLINE_INSTALLING_C5) {
    c5_flasher_progress(&out->received, &out->total);
    out->percent = out->total ? (uint64_t)out->received * ONLINE_PERCENT_MAX / out->total : 0;
  }
}

esp_err_t ota_online_normalize_server(const char *input, char *out, size_t capacity) {
  if (input == NULL || out == NULL || capacity == 0)
    return ESP_ERR_INVALID_ARG;
  while (isspace((unsigned char)*input))
    input++;
  const char *scheme = NULL;
  if (strncmp(input, "http://", sizeof("http://") - 1) == 0) {
    scheme = "http";
    input += sizeof("http://") - 1;
  } else if (strncmp(input, "https://", sizeof("https://") - 1) == 0) {
    scheme = "https";
    input += sizeof("https://") - 1;
  }
  size_t length = strlen(input);
  while (length && isspace((unsigned char)input[length - 1]))
    length--;
  if (length && input[length - 1] == '/')
    length--;
  if (!length || length >= OTA_ONLINE_URL_SIZE)
    return ESP_ERR_INVALID_ARG;
  char authority[OTA_ONLINE_URL_SIZE];
  for (size_t i = 0; i < length; i++) {
    unsigned char ch = (unsigned char)input[i];
    if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
          ch == '-' || ch == '.' || ch == ':'))
      return ESP_ERR_INVALID_ARG;
    authority[i] = (char)tolower(ch);
  }
  authority[length] = 0;
  char *port = strchr(authority, ':');
  size_t host_length = port ? (size_t)(port - authority) : length;
  if (port) {
    uint32_t value = 0;
    if (port[1] == 0)
      return ESP_ERR_INVALID_ARG;
    for (const char *digit = port + 1; *digit; digit++) {
      if (*digit < '0' || *digit > '9')
        return ESP_ERR_INVALID_ARG;
      value = value * ONLINE_DECIMAL_BASE + (uint32_t)(*digit - '0');
      if (value > ONLINE_PORT_MAX)
        return ESP_ERR_INVALID_ARG;
    }
    if (value == 0)
      return ESP_ERR_INVALID_ARG;
  }
  if (host_length == 0)
    return ESP_ERR_INVALID_ARG;
  size_t label_length = 0;
  bool numeric = true;
  for (size_t i = 0; i < host_length; i++) {
    char ch = authority[i];
    if (ch == '.') {
      if (label_length == 0 || authority[i - 1] == '-')
        return ESP_ERR_INVALID_ARG;
      label_length = 0;
    } else {
      if (ch == '-' && label_length == 0)
        return ESP_ERR_INVALID_ARG;
      if (++label_length > ONLINE_DNS_LABEL_MAX)
        return ESP_ERR_INVALID_ARG;
      if (ch < '0' || ch > '9')
        numeric = false;
    }
  }
  if (label_length == 0 || authority[host_length - 1] == '-')
    return ESP_ERR_INVALID_ARG;
  bool local = false;
  if (numeric) {
    unsigned octets[ONLINE_IPV4_OCTETS] = {0};
    unsigned part = 0;
    for (size_t i = 0; i < host_length; i++) {
      if (authority[i] == '.') {
        if (++part >= ONLINE_IPV4_OCTETS)
          return ESP_ERR_INVALID_ARG;
      } else {
        octets[part] = octets[part] * ONLINE_DECIMAL_BASE + (unsigned)(authority[i] - '0');
        if (octets[part] > UINT8_MAX)
          return ESP_ERR_INVALID_ARG;
      }
    }
    if (part != ONLINE_IPV4_OCTETS - 1)
      return ESP_ERR_INVALID_ARG;
    local = octets[0] == ONLINE_NET_PRIVATE_A || octets[0] == ONLINE_NET_LOOPBACK ||
            (octets[0] == ONLINE_NET_PRIVATE_B && octets[1] >= ONLINE_NET_PRIVATE_B_MIN &&
             octets[1] <= ONLINE_NET_PRIVATE_B_MAX) ||
            (octets[0] == ONLINE_NET_PRIVATE_C && octets[1] == ONLINE_NET_PRIVATE_C_SECOND) ||
            (octets[0] == ONLINE_NET_LINK_LOCAL && octets[1] == ONLINE_NET_LINK_LOCAL_SECOND);
  } else {
    local =
        memchr(authority, '.', host_length) == NULL ||
        (host_length > sizeof(".local") - 1 &&
         memcmp(authority + host_length - (sizeof(".local") - 1), ".local", sizeof(".local") - 1) ==
             0);
  }
  int written = snprintf(out,
                         capacity,
                         "%s://%s",
                         scheme  ? scheme
                         : local ? "http"
                                 : "https",
                         authority);
  return written >= 0 && (size_t)written < capacity && written < OTA_ONLINE_URL_SIZE
             ? ESP_OK
             : ESP_ERR_INVALID_ARG;
}

void ota_online_load_server(char *out, size_t capacity) {
  if (out == NULL || capacity == 0)
    return;
  out[0] = 0;
  ota_recovery_state_t recovery;
  if (ota_migration_recovery_state(&recovery) == ESP_OK && recovery == OTA_RECOVERY_RESTORED) {
    portENTER_CRITICAL(&s_lock);
    bool report = !s_snapshot.is_busy && s_snapshot.state == OTA_ONLINE_IDLE;
    portEXIT_CRITICAL(&s_lock);
    if (report)
      publish(OTA_ONLINE_FAILED,
              0,
              0,
              "Interrupted migration: previous layout restored. Check power and retry.");
  }
  nvs_handle_t handle;
  if (nvs_open("ota_online", NVS_READONLY, &handle) == ESP_OK) {
    if (nvs_get_str(handle, "server", out, &capacity) != ESP_OK)
      out[0] = 0;
    nvs_close(handle);
  }
  const char *host = strstr(out, "://");
  char inferred[OTA_ONLINE_URL_SIZE];
  if (host != NULL && ota_online_normalize_server(host + 3, inferred, sizeof(inferred)) == ESP_OK &&
      strcmp(out, inferred) == 0)
    memmove(out, host + 3, strlen(host + 3) + 1);
}

static esp_err_t save_server(void) {
  nvs_handle_t handle;
  esp_err_t error = nvs_open("ota_online", NVS_READWRITE, &handle);
  if (error != ESP_OK)
    return error;
  error = nvs_set_str(handle, "server", s_server);
  if (error == ESP_OK)
    error = nvs_commit(handle);
  nvs_close(handle);
  return error;
}

void ota_online_cancel(void) {
  portENTER_CRITICAL(&s_lock);
  if (!s_is_committing)
    atomic_store(&s_cancel, true);
  portEXIT_CRITICAL(&s_lock);
}

static esp_err_t
rpc(spi_id_t command, const void *request, size_t size, void *reply, size_t capacity) {
  spi_header_t header = {0};
  esp_err_t error =
      spi_bridge_send_command(command, request, size, &header, reply, capacity, ONLINE_RPC_MS);
  if (error == ESP_OK && capacity != 0 && header.length != capacity)
    return ESP_ERR_INVALID_RESPONSE;
  return error;
}

static bool make_url(const char *path, char *out) {
  if (path == NULL || path[0] != '/' || path[1] == '/' || strstr(path, "..") != NULL ||
      strchr(path, '\\') != NULL || strchr(path, '?') != NULL || strchr(path, '#') != NULL)
    return false;
  for (const char *cursor = path; *cursor; ++cursor)
    if ((unsigned char)*cursor <= ' ')
      return false;
  return snprintf(out, OTA_ONLINE_URL_SIZE, "%s%s", s_server, path) < OTA_ONLINE_URL_SIZE;
}

static esp_err_t
fetch(const char *url, uint32_t limit, FILE *file, char *json, const char *message) {
  publish(
      s_action == OTA_ONLINE_CHECK ? OTA_ONLINE_CHECKING : OTA_ONLINE_DOWNLOADING, 0, 0, message);
  spi_http_begin_t begin = {.token = esp_random() | 1, .limit = limit};
  snprintf(begin.url, sizeof(begin.url), "%s", url);
  spi_http_read_t read = {.token = begin.token};
  esp_err_t error = rpc(SPI_ID_SYSTEM_HTTP_BEGIN, &begin, sizeof(begin), NULL, 0);
  int64_t deadline = esp_timer_get_time() + ONLINE_STALL_US;
  if (error != ESP_OK)
    goto cleanup;
  while (!atomic_load(&s_cancel)) {
    spi_http_reply_t reply = {0};
    error = rpc(SPI_ID_SYSTEM_HTTP_READ, &read, sizeof(read), &reply, sizeof(reply));
    if (error == ESP_ERR_TIMEOUT && esp_timer_get_time() < deadline)
      continue;
    if (error != ESP_OK)
      goto cleanup;
    if (reply.token != read.token || reply.offset != read.offset ||
        reply.length > SPI_HTTP_DATA_SIZE || reply.total > limit || read.offset > limit ||
        reply.length > limit - read.offset) {
      error = ESP_ERR_INVALID_RESPONSE;
      goto cleanup;
    }
    if (reply.error != ESP_OK) {
      error = reply.error;
      goto cleanup;
    }
    if (reply.length != 0) {
      if (file != NULL && fwrite(reply.data, 1, reply.length, file) != reply.length) {
        error = ESP_FAIL;
        goto cleanup;
      }
      if (json != NULL) {
        if (memchr(reply.data, 0, reply.length) != NULL) {
          error = ESP_ERR_INVALID_RESPONSE;
          goto cleanup;
        }
        memcpy(json + read.offset, reply.data, reply.length);
      }
      read.offset += reply.length;
      deadline = esp_timer_get_time() + ONLINE_STALL_US;
      publish(s_action == OTA_ONLINE_CHECK ? OTA_ONLINE_CHECKING : OTA_ONLINE_DOWNLOADING,
              read.offset,
              reply.total,
              message);
    }
    if (reply.flags & SPI_HTTP_FLAG_DONE) {
      error = read.offset == reply.total && read.offset != 0 ? ESP_OK : ESP_ERR_INVALID_SIZE;
      if (json != NULL)
        json[read.offset] = 0;
      goto cleanup;
    }
    if (esp_timer_get_time() >= deadline) {
      error = ESP_ERR_TIMEOUT;
      goto cleanup;
    }
    vTaskDelay(reply.length ? 1 : pdMS_TO_TICKS(ONLINE_POLL_MS));
  }
  error = ESP_ERR_INVALID_STATE;
cleanup:
  (void)rpc(SPI_ID_SYSTEM_HTTP_CLOSE, &read, sizeof(read), NULL, 0);
  vTaskDelay(pdMS_TO_TICKS(ONLINE_POLL_MS * 2));
  return error;
}

static cJSON *parse_json(const char *json) {
  unsigned depth = 0;
  bool quoted = false;
  bool escaped = false;
  for (const char *cursor = json; *cursor; ++cursor) {
    if (quoted) {
      if (escaped)
        escaped = false;
      else if (*cursor == '\\')
        escaped = true;
      else if (*cursor == '"')
        quoted = false;
    } else if (*cursor == '"')
      quoted = true;
    else if (*cursor == '{' || *cursor == '[') {
      if (++depth > 8)
        return NULL;
    } else if (*cursor == '}' || *cursor == ']') {
      if (depth == 0)
        return NULL;
      --depth;
    }
  }
  return depth == 0 && !quoted ? cJSON_ParseWithOpts(json, NULL, true) : NULL;
}

static const char *string_field(const cJSON *object, const char *key) {
  const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
  return cJSON_IsString(item) ? item->valuestring : NULL;
}

static bool hash_field(const cJSON *object, const char *key, uint8_t *out) {
  const char *text = string_field(object, key);
  if (text == NULL || strlen(text) != ONLINE_HASH_TEXT_SIZE)
    return false;
  for (size_t index = 0; index < ONLINE_HASH_SIZE; ++index) {
    unsigned value = 0;
    for (size_t digit = 0; digit < 2; ++digit) {
      char c = text[index * 2 + digit];
      unsigned nibble = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : 16;
      if (nibble >= 16)
        return false;
      value = value * 16 + nibble;
    }
    out[index] = value;
  }
  return true;
}

static bool number_equals(const cJSON *object, const char *key, int expected) {
  const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
  return cJSON_IsNumber(item) && item->valuedouble == expected;
}

static bool unique_keys(const cJSON *object, unsigned depth) {
  if (depth > 8)
    return false;
  for (const cJSON *item = object->child; item != NULL; item = item->next) {
    if (cJSON_IsObject(object)) {
      if (item->string == NULL)
        return false;
      for (const cJSON *next = item->next; next != NULL; next = next->next)
        if (next->string == NULL || strcmp(item->string, next->string) == 0)
          return false;
    }
    if (item->child != NULL && !unique_keys(item, depth + 1))
      return false;
  }
  return true;
}

static esp_err_t compatible(void) {
  spi_update_info_t info;
  esp_err_t error = rpc(SPI_ID_SYSTEM_UPDATE_INFO, NULL, 0, &info, sizeof(info));
  if (error != ESP_OK)
    return error;
  const esp_partition_t *slot = esp_ota_get_next_update_partition(NULL);
  if (slot == NULL || info.revision != SPI_HTTP_REVISION ||
      (!s_is_migration &&
       (s_images[ONLINE_P4].size > slot->size || s_images[ONLINE_C5].size > info.slot_size)) ||
      memcmp(info.partition_sha256,
             s_is_migration ? s_images[ONLINE_C5].from_sha : s_images[ONLINE_C5].partition_sha,
             ONLINE_HASH_SIZE) != 0)
    return ESP_ERR_NOT_SUPPORTED;
  uint8_t *table =
      heap_caps_malloc(ESP_PARTITION_TABLE_MAX_LEN, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (table == NULL) {
    ESP_LOGE(TAG, "Cannot allocate partition check");
    return ESP_ERR_NO_MEM;
  }
  uint8_t digest[ONLINE_HASH_SIZE];
  error = esp_flash_read(NULL, table, CONFIG_PARTITION_TABLE_OFFSET, ESP_PARTITION_TABLE_MAX_LEN);
  if (error == ESP_OK &&
      firmware_crypto_sha256((firmware_crypto_span_t){table, ESP_PARTITION_TABLE_MAX_LEN},
                             digest) != 0)
    error = ESP_FAIL;
  free(table);
  if (error == ESP_OK &&
      memcmp(digest,
             s_is_migration ? s_images[ONLINE_P4].from_sha : s_images[ONLINE_P4].partition_sha,
             sizeof(digest)) != 0)
    error = ESP_ERR_NOT_SUPPORTED;
  if (error == ESP_OK && s_is_migration) {
    spi_migration_info_t migration;
    error = rpc(SPI_ID_SYSTEM_MIGRATION_INFO, NULL, 0, &migration, sizeof(migration));
    if (error == ESP_OK &&
        (!ota_migration_available() || migration.revision != OTA_RECOVERY_REVISION))
      error = ESP_ERR_NOT_SUPPORTED;
  }
  return error;
}

// Reject unsupported versions instead of guessing an upgrade order.
static esp_err_t compare_release(const char *remote, const char *installed, int *out_order) {
  int order = 0;
  for (unsigned part = 0; part < ONLINE_VERSION_PARTS; part++) {
    uint32_t values[ONLINE_VERSION_SIDES] = {0};
    const char **inputs[ONLINE_VERSION_SIDES] = {&remote, &installed};
    for (unsigned side = 0; side < ONLINE_VERSION_SIDES; side++) {
      const char *cursor = *inputs[side];
      if (*cursor < '0' || *cursor > '9' ||
          (*cursor == '0' && cursor[1] >= '0' && cursor[1] <= '9'))
        return ESP_ERR_INVALID_RESPONSE;
      while (*cursor >= '0' && *cursor <= '9') {
        uint32_t digit = (uint32_t)(*cursor++ - '0');
        if (values[side] > (UINT32_MAX - digit) / ONLINE_DECIMAL_BASE)
          return ESP_ERR_INVALID_RESPONSE;
        values[side] = values[side] * ONLINE_DECIMAL_BASE + digit;
      }
      if ((part < ONLINE_VERSION_PARTS - 1 && *cursor != '.') ||
          (part == ONLINE_VERSION_PARTS - 1 && *cursor != 0))
        return ESP_ERR_INVALID_RESPONSE;
      *inputs[side] = part < ONLINE_VERSION_PARTS - 1 ? cursor + 1 : cursor;
    }
    if (!order && values[0] != values[1])
      order = values[0] > values[1] ? 1 : -1;
  }
  *out_order = order;
  return ESP_OK;
}

static esp_err_t check_release(void) {
  char *json = heap_caps_malloc(ONLINE_JSON_MAX + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  cJSON *root = NULL;
  char url[OTA_ONLINE_URL_SIZE];
  char version[sizeof(s_snapshot.version)];
  esp_err_t error = ESP_ERR_NO_MEM;
  if (json == NULL) {
    ESP_LOGE(TAG, "Cannot allocate manifest buffer");
    goto cleanup;
  }
  error = ESP_ERR_INVALID_ARG;
  if (!make_url("/latest.json", url))
    goto cleanup;
  error = fetch(url, ONLINE_JSON_MAX, NULL, json, "Checking release catalog");
  if (error != ESP_OK)
    goto cleanup;
  root = parse_json(json);
  const char *name = string_field(root, "version");
  if (root == NULL || !unique_keys(root, 0) || name == NULL || strlen(name) >= sizeof(version) ||
      !make_url(string_field(root, "manifest_url"), url)) {
    error = ESP_ERR_INVALID_RESPONSE;
    goto cleanup;
  }
  snprintf(version, sizeof(version), "%s", name);
  cJSON_Delete(root);
  root = NULL;
  error = fetch(url, ONLINE_JSON_MAX, NULL, json, "Reading update manifest");
  if (error != ESP_OK)
    goto cleanup;
  root = parse_json(json);
  name = string_field(root, "version");
  error = ESP_ERR_INVALID_RESPONSE;
  if (root == NULL || !unique_keys(root, 0) ||
      !number_equals(root, "schema_version", ONLINE_MANIFEST_SCHEMA) ||
      !number_equals(root, "protocol_version", SPI_PROTOCOL_VERSION) ||
      !number_equals(root, "spi_transport_revision", ONLINE_TRANSPORT_VERSION) ||
      (!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "app_only")) &&
       (!cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(root, "app_only")) ||
        !number_equals(root, "migration_revision", OTA_RECOVERY_REVISION))) ||
      (strncmp(s_server, "http://", 7) == 0 &&
       !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "development_only"))) ||
      name == NULL || strcmp(version, name) != 0)
    goto cleanup;
  s_is_migration = cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(root, "app_only"));
  const cJSON *targets = cJSON_GetObjectItemCaseSensitive(root, "targets");
  for (size_t index = 0; index < ONLINE_TARGET_COUNT; ++index) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(targets, index == ONLINE_P4 ? "p4" : "c5");
    const cJSON *size = cJSON_GetObjectItemCaseSensitive(item, "size");
    ota_online_image_t *image = &s_images[index];
    if (!cJSON_IsNumber(size) ||
        size->valuedouble < sizeof(esp_image_header_t) + sizeof(esp_app_desc_t) ||
        size->valuedouble > ONLINE_MAX_IMAGE || size->valuedouble != size->valueint ||
        !make_url(string_field(item, "url"), image->url) ||
        !hash_field(item, "sha256", image->sha) ||
        !hash_field(item, "partition_table_sha256", image->partition_sha) ||
        !hash_field(item, "elf_sha256", image->elf_sha))
      goto cleanup;
    if (s_is_migration && (!make_url(string_field(item, "partition_table_url"), image->table_url) ||
                           !hash_field(item, "from_partition_table_sha256", image->from_sha)))
      goto cleanup;
    image->size = size->valueint;
  }
  error = compare_release(version, ota_get_current_version(), &s_release_order);
  if (error == ESP_OK && s_release_order > 0)
    error = compatible();
  if (error == ESP_OK) {
    portENTER_CRITICAL(&s_lock);
    s_snapshot.is_migration = s_is_migration;
    snprintf(s_snapshot.version, sizeof(s_snapshot.version), "%s", version);
    portEXIT_CRITICAL(&s_lock);
  }
cleanup:
  cJSON_Delete(root);
  free(json);
  return error;
}

static esp_err_t verify_image(size_t index) {
  ota_online_image_t *image = &s_images[index];
  uint8_t *buffer = NULL;
  FILE *file = fopen(s_paths[index], "rb");
  esp_err_t error = ESP_ERR_NOT_FOUND;
  psa_hash_operation_t sha = PSA_HASH_OPERATION_INIT;
  const char *failure = "file open failed";
  if (file == NULL)
    goto cleanup;
  failure = "invalid image header or ELF hash";
  esp_image_header_t header;
  esp_app_desc_t app;
  error = ESP_ERR_INVALID_RESPONSE;
  if (fread(&header, 1, sizeof(header), file) != sizeof(header) ||
      header.magic != ESP_IMAGE_HEADER_MAGIC ||
      header.chip_id != (index == ONLINE_P4 ? ESP_CHIP_ID_ESP32P4 : ESP_CHIP_ID_ESP32C5) ||
      fseek(file, sizeof(header) + sizeof(esp_image_segment_header_t), SEEK_SET) != 0 ||
      fread(&app, 1, sizeof(app), file) != sizeof(app) ||
      app.magic_word != ESP_APP_DESC_MAGIC_WORD ||
      memcmp(app.app_elf_sha256, image->elf_sha, ONLINE_HASH_SIZE) != 0 ||
      fseek(file, 0, SEEK_SET) != 0)
    goto cleanup;
  buffer = heap_caps_malloc(ONLINE_BUFFER_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (buffer == NULL) {
    ESP_LOGE(TAG, "Cannot allocate verification buffer");
    failure = "verification buffer unavailable";
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  error = ESP_FAIL;
  failure = "SHA-256 initialization failed";
  if (psa_crypto_init() != PSA_SUCCESS || psa_hash_setup(&sha, PSA_ALG_SHA_256) != PSA_SUCCESS)
    goto cleanup;
  uint32_t count = 0;
  size_t length;
  while ((length = fread(buffer, 1, ONLINE_BUFFER_SIZE, file)) != 0) {
    failure = "file larger than manifest";
    error = ESP_ERR_INVALID_SIZE;
    if (count > image->size || length > image->size - count)
      goto cleanup;
    failure = "SHA-256 processing failed";
    error = ESP_FAIL;
    if (psa_hash_update(&sha, buffer, length) != PSA_SUCCESS)
      goto cleanup;
    count += length;
    publish(OTA_ONLINE_DOWNLOADING,
            count,
            image->size,
            index == ONLINE_P4 ? "Verifying P4 SHA-256" : "Verifying C5 SHA-256");
    vTaskDelay(1);
  }
  uint8_t digest[ONLINE_HASH_SIZE];
  size_t digest_length = 0;
  failure = "microSD read failed";
  if (ferror(file))
    goto cleanup;
  failure = "file size differs from manifest";
  error = ESP_ERR_INVALID_SIZE;
  if (count != image->size)
    goto cleanup;
  failure = "SHA-256 finalization failed";
  error = ESP_FAIL;
  if (psa_hash_finish(&sha, digest, sizeof(digest), &digest_length) != PSA_SUCCESS ||
      digest_length != sizeof(digest))
    goto cleanup;
  failure = "SHA-256 mismatch";
  error = ESP_ERR_INVALID_RESPONSE;
  if (memcmp(digest, image->sha, sizeof(digest)) != 0)
    goto cleanup;
  error = ESP_OK;
cleanup:
  psa_hash_abort(&sha);
  free(buffer);
  if (file != NULL && fclose(file) != 0 && error == ESP_OK) {
    failure = "microSD close failed";
    error = ESP_FAIL;
  }
  if (error != ESP_OK) {
    char message[OTA_ONLINE_MESSAGE_SIZE];
    snprintf(message, sizeof(message), "%s: %s", index == ONLINE_P4 ? "P4" : "C5", failure);
    ESP_LOGE(TAG, "%s (%s)", message, s_paths[index]);
    publish(OTA_ONLINE_DOWNLOADING, 0, 0, message);
  }
  return error;
}

static esp_err_t download_images(void) {
  publish(OTA_ONLINE_DOWNLOADING, 0, 0, "Preparing microSD download files");
  if (mkdir("/sdcard/update", 0775) != 0 && errno != EEXIST)
    return ESP_FAIL;
  if (mkdir("/sdcard/c5", 0775) != 0 && errno != EEXIST)
    return ESP_FAIL;
  for (size_t index = 0; index < ONLINE_TARGET_COUNT; ++index) {
    if (s_is_migration) {
      FILE *table = fopen(s_table_paths[index], "wb");
      if (table == NULL)
        return ESP_FAIL;
      esp_err_t table_error = fetch(s_images[index].table_url,
                                    OTA_MIGRATION_TABLE_SIZE,
                                    table,
                                    NULL,
                                    "Downloading migration layout");
      if (fflush(table) != 0 || fsync(fileno(table)) != 0)
        table_error = ESP_FAIL;
      if (fclose(table) != 0)
        table_error = ESP_FAIL;
      if (table_error != ESP_OK)
        return table_error;
    }
    FILE *file = fopen(s_paths[index], "wb");
    if (file == NULL)
      return ESP_FAIL;
    esp_err_t error =
        fetch(s_images[index].url,
              s_images[index].size,
              file,
              NULL,
              index == ONLINE_P4 ? "Downloading P4 firmware" : "Downloading C5 firmware");
    if (fflush(file) != 0 || fsync(fileno(file)) != 0)
      error = ESP_FAIL;
    if (fclose(file) != 0)
      error = ESP_FAIL;
    if (error == ESP_OK)
      error = verify_image(index);
    if (error != ESP_OK) {
      unlink(s_paths[index]);
      return error;
    }
  }
  return ESP_OK;
}

static esp_err_t stop_ethernet(void) {
  ethernet_share_stop();
  int64_t deadline = esp_timer_get_time() + ONLINE_STOP_US;
  do {
    ethernet_share_snapshot_t state;
    ethernet_share_get(&state);
    if (state.state == ETHERNET_SHARE_IDLE)
      return ESP_OK;
    vTaskDelay(pdMS_TO_TICKS(ONLINE_POLL_MS));
  } while (esp_timer_get_time() < deadline);
  return ESP_ERR_TIMEOUT;
}

static void p4_progress(int percent, const char *message) {
  publish(OTA_ONLINE_INSTALLING_P4, percent, ONLINE_PERCENT_MAX, message);
}

static esp_err_t migration_power(void) {
  battery_charge_snapshot_t power;
  int64_t now = esp_timer_get_time();
  if (!battery_service_get_charge(&power) || !power.valid || !power.voltage_valid ||
      !power.charger.adc_valid || power.sampled_at_us > now ||
      now - power.sampled_at_us > ONLINE_POWER_FRESH_US || !power.charger.power_good ||
      !power.charger.vbus_good || power.charger.otg_enabled ||
      power.battery_voltage_mv < ONLINE_MIGRATION_MIN_MV) {
    publish(OTA_ONLINE_MIGRATING,
            0,
            0,
            "Migration needs external power and battery >= 3.70 V; restart if already writing");
    return ESP_ERR_INVALID_STATE;
  }
  return ESP_OK;
}

static esp_err_t
migration_rpc(spi_id_t command, const void *request, size_t size, void *reply, size_t capacity) {
  int64_t deadline = esp_timer_get_time() + ONLINE_STALL_US;
  esp_err_t error;
  do {
    error = migration_power();
    if (error != ESP_OK)
      return error;
    error = rpc(command, request, size, reply, capacity);
    if (error != ESP_ERR_TIMEOUT && error != ESP_ERR_INVALID_STATE)
      return error;
    vTaskDelay(pdMS_TO_TICKS(ONLINE_POLL_MS));
  } while (esp_timer_get_time() < deadline);
  return error;
}

static esp_err_t migration_table(size_t index, uint8_t *out) {
  FILE *file = fopen(s_table_paths[index], "rb");
  if (file == NULL)
    return ESP_ERR_NOT_FOUND;
  bool valid = fread(out, 1, OTA_MIGRATION_TABLE_SIZE, file) == OTA_MIGRATION_TABLE_SIZE &&
               fgetc(file) == EOF && !ferror(file);
  if (fclose(file) != 0)
    valid = false;
  uint8_t digest[ONLINE_HASH_SIZE];
  if (!valid ||
      firmware_crypto_sha256((firmware_crypto_span_t){out, OTA_MIGRATION_TABLE_SIZE}, digest) !=
          ESP_OK ||
      memcmp(digest, s_images[index].partition_sha, sizeof(digest)) != 0)
    return ESP_ERR_INVALID_CRC;
  return ESP_OK;
}

static esp_err_t backup_read(size_t index, uint32_t offset, uint8_t *out, uint32_t count) {
  if (index == ONLINE_P4)
    return esp_flash_read(NULL, out, offset, count);
  spi_http_read_t request = {.token = 1, .offset = offset};
  uint32_t done = 0;
  while (done < count) {
    spi_http_reply_t reply;
    esp_err_t error =
        migration_rpc(SPI_ID_SYSTEM_FLASH_READ, &request, sizeof(request), &reply, sizeof(reply));
    if (error != ESP_OK)
      return error;
    if (reply.error != ESP_OK || reply.offset != request.offset || reply.token != request.token ||
        reply.length == 0 || reply.length > SPI_HTTP_DATA_SIZE)
      return ESP_ERR_INVALID_RESPONSE;
    uint32_t length = reply.length < count - done ? reply.length : count - done;
    memcpy(out + done, reply.data, length);
    done += length;
    request.offset += length;
  }
  return ESP_OK;
}

static esp_err_t
backup_flash(size_t index, uint32_t size, const char *directory, uint8_t *out_digest) {
  uint8_t *buffer = NULL, *verify = NULL;
  FILE *file = NULL;
  psa_hash_operation_t hash = PSA_HASH_OPERATION_INIT;
  char path[128];
  esp_err_t error = ESP_ERR_NO_MEM;
  buffer = heap_caps_malloc(ONLINE_BUFFER_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  verify = heap_caps_malloc(ONLINE_BUFFER_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (buffer == NULL || verify == NULL) {
    ESP_LOGE(TAG, "Cannot allocate backup verification buffers");
    goto cleanup;
  }
  snprintf(path, sizeof(path), "%s/%s.bin", directory, index == ONLINE_P4 ? "p4" : "c5");
  file = fopen(path, "wb");
  error = ESP_FAIL;
  if (file == NULL || psa_crypto_init() != PSA_SUCCESS ||
      psa_hash_setup(&hash, PSA_ALG_SHA_256) != PSA_SUCCESS)
    goto cleanup;
  for (uint32_t offset = 0; offset < size; offset += ONLINE_BUFFER_SIZE) {
    error = migration_power();
    if (error == ESP_OK)
      error = backup_read(index, offset, buffer, ONLINE_BUFFER_SIZE);
    if (error != ESP_OK)
      goto cleanup;
    if (fwrite(buffer, 1, ONLINE_BUFFER_SIZE, file) != ONLINE_BUFFER_SIZE ||
        psa_hash_update(&hash, buffer, ONLINE_BUFFER_SIZE) != PSA_SUCCESS) {
      error = ESP_FAIL;
      goto cleanup;
    }
    publish(OTA_ONLINE_BACKING_UP,
            offset + ONLINE_BUFFER_SIZE,
            size,
            index == ONLINE_P4 ? "Backing up complete P4 flash to microSD"
                               : "Backing up complete C5 flash to microSD");
    vTaskDelay(1);
  }
  size_t digest_size = 0;
  error = ESP_FAIL;
  if (psa_hash_finish(&hash, out_digest, ONLINE_HASH_SIZE, &digest_size) != PSA_SUCCESS ||
      digest_size != ONLINE_HASH_SIZE || fflush(file) != 0 || fsync(fileno(file)) != 0)
    goto cleanup;
  if (fclose(file) != 0) {
    file = NULL;
    goto cleanup;
  }
  file = fopen(path, "rb");
  if (file == NULL)
    goto cleanup;
  for (uint32_t offset = 0; offset < size; offset += ONLINE_BUFFER_SIZE) {
    error = migration_power();
    if (error == ESP_OK)
      error = backup_read(index, offset, verify, ONLINE_BUFFER_SIZE);
    if (error != ESP_OK)
      goto cleanup;
    if (fread(buffer, 1, ONLINE_BUFFER_SIZE, file) != ONLINE_BUFFER_SIZE ||
        memcmp(buffer, verify, ONLINE_BUFFER_SIZE) != 0) {
      error = ESP_ERR_INVALID_CRC;
      goto cleanup;
    }
    publish(OTA_ONLINE_BACKING_UP,
            offset + ONLINE_BUFFER_SIZE,
            size,
            index == ONLINE_P4 ? "Verifying P4 backup against flash"
                               : "Verifying C5 backup against flash");
    vTaskDelay(1);
  }
  error = ESP_OK;
cleanup:
  psa_hash_abort(&hash);
  if (file != NULL && fclose(file) != 0)
    error = ESP_FAIL;
  free(buffer);
  free(verify);
  return error;
}

static esp_err_t backup_pair(void) {
  spi_migration_info_t info;
  uint32_t size[ONLINE_TARGET_COUNT];
  uint64_t free_bytes = 0;
  uint8_t digest[ONLINE_TARGET_COUNT][ONLINE_HASH_SIZE];
  char directory[96], path[128];
  esp_err_t error = rpc(SPI_ID_SYSTEM_MIGRATION_INFO, NULL, 0, &info, sizeof(info));
  if (error != ESP_OK)
    return error;
  size[ONLINE_C5] = info.flash_size;
  error = esp_flash_get_size(NULL, &size[ONLINE_P4]);
  if (error == ESP_OK) {
    publish(OTA_ONLINE_MIGRATING, 0, 0, "Checking microSD backup space");
    error = vfs_get_free_space("/sdcard", &free_bytes);
  }
  if (error != ESP_OK)
    return error;
  if (info.revision != OTA_RECOVERY_REVISION || size[ONLINE_C5] == 0 ||
      size[ONLINE_C5] % ONLINE_BUFFER_SIZE != 0 || size[ONLINE_P4] % ONLINE_BUFFER_SIZE != 0 ||
      free_bytes < (uint64_t)size[ONLINE_P4] + size[ONLINE_C5] + ONLINE_BACKUP_MARGIN)
    return ESP_ERR_INVALID_SIZE;
  snprintf(
      directory, sizeof(directory), "/sdcard/update/recovery-%08lx", (unsigned long)esp_random());
  if (mkdir(directory, 0700) != 0)
    return ESP_FAIL;
  for (size_t index = 0; index < ONLINE_TARGET_COUNT; index++) {
    error = backup_flash(index, size[index], directory, digest[index]);
    if (error != ESP_OK)
      return error;
  }
  snprintf(path, sizeof(path), "%s/manifest.json", directory);
  FILE *file = fopen(path, "wb");
  if (file == NULL)
    return ESP_FAIL;
  char hex[ONLINE_TARGET_COUNT][ONLINE_HASH_TEXT_SIZE + 1];
  for (size_t index = 0; index < ONLINE_TARGET_COUNT; index++)
    for (size_t byte = 0; byte < ONLINE_HASH_SIZE; byte++)
      snprintf(hex[index] + byte * 2, 3, "%02x", digest[index][byte]);
  int count = fprintf(file,
                      "{\"schema_version\":1,\"private_backup\":true,\"p4\":{\"size\":%lu,"
                      "\"sha256\":\"%s\"},\"c5\":{\"size\":%lu,\"sha256\":\"%s\"}}\n",
                      (unsigned long)size[ONLINE_P4],
                      hex[ONLINE_P4],
                      (unsigned long)size[ONLINE_C5],
                      hex[ONLINE_C5]);
  error = count > 0 && fflush(file) == 0 && fsync(fileno(file)) == 0 ? ESP_OK : ESP_FAIL;
  if (fclose(file) != 0)
    error = ESP_FAIL;
  if (error == ESP_OK) {
    ESP_LOGI(TAG, "Verified private recovery backup: %s", directory);
    led_signal_info();
  }
  return error;
}

static esp_err_t migration_status(uint32_t token, spi_migration_status_t *out) {
  spi_http_read_t request = {.token = token};
  esp_err_t error =
      rpc(SPI_ID_SYSTEM_MIGRATION_STATUS, &request, sizeof(request), out, sizeof(*out));
  if (error == ESP_OK && (out->token != token || out->error != ESP_OK))
    error = out->token != token ? ESP_ERR_INVALID_RESPONSE : out->error;
  return error;
}

static esp_err_t migrate_c5(const uint8_t *table) {
  spi_migration_begin_t begin = {.token = esp_random() | 1, .size = s_images[ONLINE_C5].size};
  memcpy(begin.sha256, s_images[ONLINE_C5].sha, sizeof(begin.sha256));
  esp_err_t error = migration_rpc(SPI_ID_SYSTEM_MIGRATION_BEGIN, &begin, sizeof(begin), NULL, 0);
  FILE *file = NULL;
  if (error != ESP_OK)
    return error;
  spi_migration_data_t chunk = {.token = begin.token, .phase = SPI_MIGRATION_TABLE};
  while (chunk.offset < OTA_MIGRATION_TABLE_SIZE) {
    chunk.length = OTA_MIGRATION_TABLE_SIZE - chunk.offset < sizeof(chunk.data)
                       ? OTA_MIGRATION_TABLE_SIZE - chunk.offset
                       : sizeof(chunk.data);
    memcpy(chunk.data, table + chunk.offset, chunk.length);
    error = migration_rpc(SPI_ID_SYSTEM_MIGRATION_DATA, &chunk, sizeof(chunk), NULL, 0);
    if (error != ESP_OK)
      return error;
    chunk.offset += chunk.length;
  }
  file = fopen(s_paths[ONLINE_C5], "rb");
  if (file == NULL)
    return ESP_FAIL;
  chunk.offset = 0;
  chunk.phase = SPI_MIGRATION_IMAGE;
  int64_t deadline = esp_timer_get_time() + ONLINE_MIGRATION_WAIT_US;
  while (chunk.offset < begin.size) {
    spi_migration_status_t status;
    error = migration_power();
    if (error == ESP_OK)
      error = migration_status(begin.token, &status);
    if (error != ESP_OK)
      goto cleanup;
    if (status.state != SPI_MIGRATION_STATE_IMAGE) {
      if (esp_timer_get_time() >= deadline) {
        error = ESP_ERR_TIMEOUT;
        goto cleanup;
      }
      vTaskDelay(pdMS_TO_TICKS(ONLINE_POLL_MS));
      continue;
    }
    uint32_t length = begin.size - chunk.offset;
    uint32_t in_block = OTA_RECOVERY_SECTOR - chunk.offset % OTA_RECOVERY_SECTOR;
    if (length > in_block)
      length = in_block;
    if (length > sizeof(chunk.data))
      length = sizeof(chunk.data);
    chunk.length = length;
    if (fread(chunk.data, 1, length, file) != length) {
      error = ESP_FAIL;
      goto cleanup;
    }
    error = migration_rpc(SPI_ID_SYSTEM_MIGRATION_DATA, &chunk, sizeof(chunk), NULL, 0);
    if (error != ESP_OK)
      goto cleanup;
    chunk.offset += length;
    deadline = esp_timer_get_time() + ONLINE_MIGRATION_WAIT_US;
    publish(OTA_ONLINE_MIGRATING, chunk.offset, begin.size, "Writing C5 migration image");
  }
  while (true) {
    spi_migration_status_t status;
    error = migration_power();
    if (error == ESP_OK)
      error = migration_status(begin.token, &status);
    if (error != ESP_OK)
      goto cleanup;
    if (status.written == begin.size)
      break;
    if (esp_timer_get_time() >= deadline) {
      error = ESP_ERR_TIMEOUT;
      goto cleanup;
    }
    vTaskDelay(pdMS_TO_TICKS(ONLINE_POLL_MS));
  }
  spi_http_read_t request = {.token = begin.token};
  spi_migration_status_t status;
  error = rpc(SPI_ID_SYSTEM_MIGRATION_COMMIT, &request, sizeof(request), &status, sizeof(status));
  if (error == ESP_ERR_TIMEOUT)
    error = ESP_OK; /* Verify the reboot identity instead of replaying commit. */
cleanup:
  if (fclose(file) != 0)
    error = ESP_FAIL;
  return error;
}

static esp_err_t migrate_p4(const uint8_t *table) {
  uint8_t *buffer = NULL;
  FILE *file = NULL;
  ota_migration_plan_t plan = {.table = table, .image_size = s_images[ONLINE_P4].size};
  memcpy(plan.image_sha, s_images[ONLINE_P4].sha, sizeof(plan.image_sha));
  esp_err_t error = migration_power();
  if (error != ESP_OK)
    return error;
  buffer = heap_caps_malloc(OTA_RECOVERY_SECTOR, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (buffer == NULL) {
    ESP_LOGE(TAG, "Cannot allocate migration image buffer");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  file = fopen(s_paths[ONLINE_P4], "rb");
  if (file == NULL) {
    error = ESP_FAIL;
    goto cleanup;
  }
  (void)ota_audit_record(
      "migration", "p4", "migration_started", ESP_OK, "Backup and layout transition");
  error = ota_migration_begin(&plan);
  if (error != ESP_OK)
    goto cleanup;
  for (uint32_t offset = 0; offset < plan.image_size; offset += OTA_RECOVERY_SECTOR) {
    uint32_t count = plan.image_size - offset;
    if (count > OTA_RECOVERY_SECTOR)
      count = OTA_RECOVERY_SECTOR;
    error = migration_power();
    if (error != ESP_OK)
      goto cleanup;
    if (fread(buffer, 1, count, file) != count) {
      error = ESP_FAIL;
      goto cleanup;
    }
    error = ota_migration_write(offset, buffer, count);
    if (error != ESP_OK)
      goto cleanup;
    publish(OTA_ONLINE_MIGRATING, offset + count, plan.image_size, "Writing P4 migration image");
    vTaskDelay(1);
  }
  error = migration_power();
  if (error == ESP_OK)
    error = ota_migration_finish();
cleanup:
  if (file != NULL && fclose(file) != 0)
    error = ESP_FAIL;
  free(buffer);
  if (error == ESP_OK) {
    (void)ota_audit_record(
        "migration", "p4", "migration_staged", ESP_OK, "Next boot must confirm layout and image");
    esp_restart();
  }
  return error;
}

static esp_err_t install_migration(void) {
  esp_err_t maintenance = spi_bridge_maintenance_begin();
  if (maintenance != ESP_OK)
    return maintenance;
  uint8_t *tables = heap_caps_malloc(OTA_MIGRATION_TABLE_SIZE * ONLINE_TARGET_COUNT,
                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (tables == NULL) {
    ESP_LOGE(TAG, "Cannot allocate migration layouts");
    spi_bridge_maintenance_end();
    return ESP_ERR_NO_MEM;
  }
  esp_err_t error = migration_power();
  for (size_t index = 0; error == ESP_OK && index < ONLINE_TARGET_COUNT; index++)
    error = migration_table(index, tables + index * OTA_MIGRATION_TABLE_SIZE);
  ota_migration_plan_t plan = {.table = tables, .image_size = s_images[ONLINE_P4].size};
  memcpy(plan.image_sha, s_images[ONLINE_P4].sha, sizeof(plan.image_sha));
  uint32_t address = 0;
  if (error == ESP_OK)
    error = ota_migration_validate(&plan, &address);
  if (error == ESP_OK)
    error = backup_pair();
  if (error == ESP_OK)
    error = migration_power();
  if (error == ESP_OK)
    error = migrate_c5(tables + OTA_MIGRATION_TABLE_SIZE);
  if (error == ESP_OK) {
    publish(OTA_ONLINE_WAITING_C5, 0, 0, "C5 rebooting: preserving data and verifying migration");
    int64_t deadline = esp_timer_get_time() + ONLINE_MIGRATION_WAIT_US;
    error = ESP_ERR_TIMEOUT;
    while (esp_timer_get_time() < deadline) {
      vTaskDelay(pdMS_TO_TICKS(ONLINE_SYNC_MS));
      spi_update_info_t info;
      spi_migration_info_t recovery;
      if (c5_flasher_sync() == ESP_OK &&
          rpc(SPI_ID_SYSTEM_UPDATE_INFO, NULL, 0, &info, sizeof(info)) == ESP_OK &&
          rpc(SPI_ID_SYSTEM_MIGRATION_INFO, NULL, 0, &recovery, sizeof(recovery)) == ESP_OK &&
          recovery.recovery_state == OTA_RECOVERY_ACCEPTED &&
          info.boot_state == ESP_OTA_IMG_VALID &&
          memcmp(info.elf_sha256, s_images[ONLINE_C5].elf_sha, ONLINE_HASH_SIZE) == 0 &&
          memcmp(info.partition_sha256, s_images[ONLINE_C5].partition_sha, ONLINE_HASH_SIZE) == 0) {
        (void)ota_audit_record(
            "migration", "c5", "boot_confirmed", ESP_OK, "Expected ELF and layout hashes matched");
        error = migration_power();
        if (error == ESP_OK)
          error = migrate_p4(tables);
        break;
      }
    }
  }
  free(tables);
  spi_bridge_maintenance_end();
  return error;
}

static esp_err_t prepare_installer_file(const char *source, const char *destination) {
  if (rename(source, destination) == 0)
    return ESP_OK;
  // FatFS does not replace existing files like POSIX rename.
  if (errno == EEXIST) {
    if (unlink(destination) == 0 && rename(source, destination) == 0)
      return ESP_OK;
  }
  int file_error = errno;
  ESP_LOGE(TAG,
           "Installer file %s -> %s failed: errno=%d (%s)",
           source,
           destination,
           file_error,
           strerror(file_error));
  return ESP_FAIL;
}

static esp_err_t install_images(void) {
  esp_err_t error = compatible();
  for (size_t index = 0; error == ESP_OK && index < ONLINE_TARGET_COUNT; ++index)
    error = verify_image(index);
  if (error != ESP_OK)
    return error;
  if (atomic_load(&s_cancel))
    return ESP_ERR_INVALID_STATE;
  portENTER_CRITICAL(&s_lock);
  bool cancelled = atomic_load(&s_cancel);
  if (!cancelled)
    s_is_committing = true;
  portEXIT_CRITICAL(&s_lock);
  if (cancelled)
    return ESP_ERR_INVALID_STATE;
  if (s_is_migration)
    return install_migration();
  // Existing installers own these paths; publish only after both hashes pass.
  s_has_download = false;
  publish(OTA_ONLINE_DOWNLOADING, 0, 0, "Preparing C5 installer file on microSD");
  error = prepare_installer_file(ONLINE_C5_PART, ONLINE_C5_PATH);
  if (error != ESP_OK)
    return error;
  publish(OTA_ONLINE_DOWNLOADING, 0, 0, "Preparing P4 installer file on microSD");
  error = prepare_installer_file(ONLINE_P4_PART, OTA_UPDATE_PATH);
  if (error != ESP_OK)
    return error;
  publish(OTA_ONLINE_INSTALLING_C5, 0, 0, "Installing C5 • do not power off");
  error = c5_flasher_update(NULL, 0, SPI_OTA_TRANSPORT_SPI);
  if (error != ESP_OK)
    return error;
  publish(OTA_ONLINE_WAITING_C5, 0, 0, "Waiting for C5 boot validation");
  int64_t deadline = esp_timer_get_time() + ONLINE_LINK_US;
  while (esp_timer_get_time() < deadline) {
    vTaskDelay(pdMS_TO_TICKS(ONLINE_SYNC_MS));
    if (c5_flasher_sync() != ESP_OK)
      continue;
    spi_update_info_t info;
    if (rpc(SPI_ID_SYSTEM_UPDATE_INFO, NULL, 0, &info, sizeof(info)) == ESP_OK &&
        info.boot_state == ESP_OTA_IMG_VALID &&
        memcmp(info.elf_sha256, s_images[ONLINE_C5].elf_sha, ONLINE_HASH_SIZE) == 0) {
      (void)ota_audit_record(s_use_ethernet ? "ethernet" : "wifi",
                             "c5",
                             "boot_confirmed",
                             ESP_OK,
                             "Expected ELF hash matched; C5 image valid");
      return ota_start_update(p4_progress);
    }
  }
  return ESP_ERR_TIMEOUT;
}

static esp_err_t prepare_storage(void) {
  if (s_action == OTA_ONLINE_CHECK)
    return ESP_OK;
  if (!vfs_sdcard_is_mounted()) {
    publish(OTA_ONLINE_CHECKING, 0, 0, "microSD unavailable; insert card and exit USB Storage");
    return ESP_ERR_INVALID_STATE;
  }
  return ESP_OK;
}

static void worker(void *argument) {
  (void)argument;
  bool owns_ethernet = false;
  const char *audit_source = s_action == OTA_ONLINE_LOCAL ? "local"
                             : s_use_ethernet             ? "ethernet"
                                                          : "wifi";
  (void)ota_audit_record(audit_source, "p4", "operation_started", ESP_OK, "Online update workflow");
  esp_err_t error = s_has_power_hold ? ESP_OK : power_manager_no_sleep_acquire();
  if (error != ESP_OK) {
    publish(OTA_ONLINE_CHECKING, 0, 0, "Could not keep device awake for update");
    goto cleanup;
  }
  s_has_power_hold = true;
  error = prepare_storage();
  if (error != ESP_OK)
    goto cleanup;
  if (s_action != OTA_ONLINE_INSTALL && s_action != OTA_ONLINE_LOCAL) {
    error = save_server();
    if (error != ESP_OK)
      goto cleanup;
    if (s_use_ethernet) {
      error = ethernet_share_start();
      if (error != ESP_OK)
        goto cleanup;
      owns_ethernet = true;
      int64_t deadline = esp_timer_get_time() + ONLINE_LINK_US;
      while (!atomic_load(&s_cancel)) {
        ethernet_share_snapshot_t state;
        ethernet_share_get(&state);
        if (state.state == ETHERNET_SHARE_ONLINE)
          break;
        if (state.state == ETHERNET_SHARE_ERROR) {
          error = state.error;
          goto cleanup;
        }
        if (esp_timer_get_time() >= deadline) {
          error = ESP_ERR_TIMEOUT;
          goto cleanup;
        }
        publish(OTA_ONLINE_CHECKING,
                0,
                0,
                state.state == ETHERNET_SHARE_UNPLUG ? "Unplug computer; connect Ethernet adapter"
                                                     : "Waiting for Ethernet link / DHCP");
        vTaskDelay(pdMS_TO_TICKS(ONLINE_POLL_MS));
      }
    }
  }
  if (atomic_load(&s_cancel)) {
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  if (s_action == OTA_ONLINE_CHECK) {
    s_has_download = false;
    error = check_release();
  } else if (s_action == OTA_ONLINE_DOWNLOAD) {
    s_has_download = false;
    error = download_images();
    s_has_download = error == ESP_OK;
  } else if (s_action == OTA_ONLINE_LOCAL) {
    portENTER_CRITICAL(&s_lock);
    bool cancelled = atomic_load(&s_cancel);
    if (!cancelled)
      s_is_committing = true;
    portEXIT_CRITICAL(&s_lock);
    error = cancelled ? ESP_ERR_INVALID_STATE : ota_start_update(p4_progress);
  } else {
    error = install_images();
  }
cleanup:
  if (owns_ethernet) {
    esp_err_t stop = stop_ethernet();
    if (stop != ESP_OK)
      error = stop;
  }
  if (s_has_power_hold) {
    esp_err_t release = power_manager_no_sleep_release();
    if (release == ESP_OK)
      s_has_power_hold = false;
    else
      error = release;
  }
  if (atomic_load(&s_cancel)) {
    (void)ota_audit_record(audit_source, "p4", "cancelled", error, "User cancelled");
    publish(OTA_ONLINE_CANCELLED, 0, 0, "Cancelled. Installed firmware unchanged.");
  } else if (error != ESP_OK) {
    char message[OTA_ONLINE_MESSAGE_SIZE];
    ota_online_snapshot_t last;
    ota_online_get(&last);
    snprintf(message, sizeof(message), "%.60s: %s", last.message, esp_err_to_name(error));
    publish(OTA_ONLINE_FAILED, 0, 0, message);
    (void)ota_audit_record(audit_source, "p4", "operation_failed", error, message);
    ESP_LOGE(TAG, "%s", message);
    led_signal_error();
  } else {
    ota_online_state_t state = OTA_ONLINE_READY;
    const char *message = "Both images verified. Ready to install.";
    if (s_action == OTA_ONLINE_CHECK) {
      state = s_release_order > 0    ? OTA_ONLINE_AVAILABLE
              : s_release_order == 0 ? OTA_ONLINE_CURRENT
                                     : OTA_ONLINE_NEWER_INSTALLED;
      message = s_release_order > 0    ? "New release available for P4 and C5."
                : s_release_order == 0 ? "You have the latest version on this server."
                                       : "Installed version is newer than this server's release.";
    }
    publish(state, 0, 0, message);
    (void)ota_audit_record(audit_source, "p4", "step_completed", ESP_OK, message);
    ESP_LOGI(TAG, "Update step complete");
    led_signal_info();
  }
  portENTER_CRITICAL(&s_lock);
  s_snapshot.is_busy = false;
  s_is_committing = false;
  portEXIT_CRITICAL(&s_lock);
  vTaskDelete(NULL);
}

esp_err_t ota_online_start(ota_online_action_t action, const char *server, bool ethernet) {
  if (action == OTA_ONLINE_LOCAL)
    server = "http://local";
  char origin[OTA_ONLINE_URL_SIZE];
  if (action >= OTA_ONLINE_ACTION_COUNT ||
      ota_online_normalize_server(server, origin, sizeof(origin)) != ESP_OK)
    return ESP_ERR_INVALID_ARG;
  server = origin;
  portENTER_CRITICAL(&s_lock);
  if (s_snapshot.is_busy ||
      ((action == OTA_ONLINE_DOWNLOAD || action == OTA_ONLINE_INSTALL) &&
       strcmp(server, s_server) != 0) ||
      (action == OTA_ONLINE_DOWNLOAD && s_snapshot.state != OTA_ONLINE_AVAILABLE) ||
      (action == OTA_ONLINE_INSTALL && (!s_has_download || s_snapshot.state != OTA_ONLINE_READY))) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  s_snapshot.is_busy = true;
  s_snapshot.is_local_http = strncmp(server, "http://", 7) == 0;
  s_action = action;
  s_use_ethernet = ethernet;
  snprintf(s_server, sizeof(s_server), "%s", server);
  atomic_store(&s_cancel, false);
  portEXIT_CRITICAL(&s_lock);
  publish(OTA_ONLINE_CHECKING, 0, 0, "Preparing update");
  if (xTaskCreatePinnedToCore(worker,
                              "ota_online",
                              ONLINE_STACK_SIZE,
                              NULL,
                              SYS_PRIO_SERVICE_LO,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    ESP_LOGE(TAG, "Cannot start updater");
    portENTER_CRITICAL(&s_lock);
    s_snapshot.is_busy = false;
    portEXIT_CRITICAL(&s_lock);
    publish(OTA_ONLINE_FAILED, 0, 0, "Not enough memory to start updater");
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}
