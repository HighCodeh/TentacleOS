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

#include "host_link_ir_files.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

#include "host_link_ir.h"
#include "ir_file.h"
#include "ir_store.h"
#include "led_control.h"
#include "spi_protocol.h"

#define IR_LIBRARY_PATH_MAX    256U
#define IR_LIBRARY_ROOT        "/sdcard/ir/"
#define IR_LIBRARY_ASSETS_ROOT "/assets/ir/"
#define IR_LIBRARY_PAGE_ROWS   32U
#define IR_LIBRARY_LIST_HEADER 3U
#define IR_LIBRARY_ROW_HEADER  17U
#define IR_LIBRARY_INDEX_BYTES 2U
#define IR_LIBRARY_BYTE_SHIFT  8U

static const char *TAG = "HOST_IR_FILES";
static ir_file_t s_file;

static void write_u16(uint8_t *out, uint16_t value) {
  out[0] = (uint8_t)value;
  out[1] = (uint8_t)(value >> IR_LIBRARY_BYTE_SHIFT);
}

static uint16_t read_u16(const uint8_t *data) {
  return (uint16_t)data[0] | ((uint16_t)data[1] << IR_LIBRARY_BYTE_SHIFT);
}

void host_ir_files_close(void) {
  ir_file_free(&s_file);
}

static uint8_t load_file(const uint8_t *payload, uint16_t length) {
  if (payload == NULL || length <= strlen(IR_LIBRARY_ASSETS_ROOT) ||
      length >= IR_LIBRARY_PATH_MAX || memchr(payload, 0, length) != NULL)
    return SPI_STATUS_INVALID_ARG;
  char path[IR_LIBRARY_PATH_MAX];
  memcpy(path, payload, length);
  path[length] = '\0';
  if ((strncmp(path, IR_LIBRARY_ROOT, strlen(IR_LIBRARY_ROOT)) != 0 &&
       strncmp(path, IR_LIBRARY_ASSETS_ROOT, strlen(IR_LIBRARY_ASSETS_ROOT)) != 0) ||
      strstr(path, "..") != NULL || strcasecmp(path + length - 3, ".ir") != 0)
    return SPI_STATUS_INVALID_ARG;
  FILE *file = NULL;
  char *content = NULL;
  uint8_t result = SPI_STATUS_ERROR;
  host_ir_files_close();
  file = fopen(path, "rb");
  if (file == NULL || fseek(file, 0, SEEK_END) != 0)
    goto cleanup;
  long size = ftell(file);
  if (size <= 0 || size > IR_FILE_CONTENT_MAX || fseek(file, 0, SEEK_SET) != 0)
    goto cleanup;
  content = heap_caps_malloc((size_t)size + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (content == NULL) {
    ESP_LOGE(TAG, "Cannot allocate IR file buffer");
    goto cleanup;
  }
  if (fread(content, 1, (size_t)size, file) != (size_t)size || ferror(file))
    goto cleanup;
  content[size] = '\0';
  if (ir_file_parse(content, &s_file) != ESP_OK || s_file.count > UINT16_MAX)
    goto cleanup;
  result = SPI_STATUS_OK;
cleanup:
  free(content);
  if (file != NULL && fclose(file) != 0)
    result = SPI_STATUS_ERROR;
  if (result != SPI_STATUS_OK) {
    host_ir_files_close();
    ESP_LOGW(TAG, "IR library load failed");
    led_signal_warning();
  }
  return result;
}

uint8_t host_ir_files_handle(uint16_t command,
                             const uint8_t *payload,
                             uint16_t length,
                             uint8_t *out,
                             uint16_t capacity,
                             uint16_t *out_length) {
  if (out == NULL || out_length == NULL || (length != 0 && payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command == SPI_ID_IR_FILE_RENAME) {
    if (length < IR_LIBRARY_INDEX_BYTES)
      return SPI_STATUS_INVALID_ARG;
    uint8_t old_length = payload[0];
    uint8_t new_length = payload[1];
    if (old_length == 0 || old_length >= IR_STORE_NAME_MAX || new_length == 0 ||
        new_length >= IR_STORE_NAME_MAX ||
        length != IR_LIBRARY_INDEX_BYTES + old_length + new_length ||
        memchr(payload + IR_LIBRARY_INDEX_BYTES, '\0', old_length + new_length) != NULL)
      return SPI_STATUS_INVALID_ARG;
    if (host_ir_is_active())
      return SPI_STATUS_BUSY;
    char old_name[IR_STORE_NAME_MAX] = {0};
    char new_name[IR_STORE_NAME_MAX] = {0};
    memcpy(old_name, payload + IR_LIBRARY_INDEX_BYTES, old_length);
    memcpy(new_name, payload + IR_LIBRARY_INDEX_BYTES + old_length, new_length);
    host_ir_files_close();
    esp_err_t error = ir_store_rename(old_name, new_name);
    if (error != ESP_OK) {
      ESP_LOGW(TAG, "IR rename failed: %s", esp_err_to_name(error));
      led_signal_warning();
      return SPI_STATUS_ERROR;
    }
    ESP_LOGI(TAG, "IR signal renamed");
    led_signal_info();
    return SPI_STATUS_OK;
  }
  if (command == SPI_ID_IR_FILE_CLOSE) {
    if (length != 0)
      return SPI_STATUS_INVALID_ARG;
    host_ir_files_close();
    return SPI_STATUS_OK;
  }
  if (command == SPI_ID_IR_FILE_OPEN) {
    if (capacity < IR_LIBRARY_INDEX_BYTES)
      return SPI_STATUS_ERROR;
    uint8_t status = load_file(payload, length);
    if (status == SPI_STATUS_OK) {
      write_u16(out, (uint16_t)s_file.count);
      *out_length = IR_LIBRARY_INDEX_BYTES;
    }
    return status;
  }
  if (length != IR_LIBRARY_INDEX_BYTES)
    return SPI_STATUS_INVALID_ARG;
  uint16_t index = read_u16(payload);
  if (command == SPI_ID_IR_FILE_SEND) {
    if (index >= s_file.count)
      return SPI_STATUS_INVALID_ARG;
    if (host_ir_is_active())
      return SPI_STATUS_BUSY;
    esp_err_t error = ir_tx_init();
    if (error == ESP_OK)
      error = ir_file_send(&s_file.signals[index]);
    esp_err_t close_error = host_ir_close_tx();
    if (error == ESP_OK)
      error = close_error;
    if (error == ESP_OK) {
      ESP_LOGI(TAG, "IR signal transmitted");
      led_signal_info();
    } else {
      ESP_LOGW(TAG, "IR transmit failed: %s", esp_err_to_name(error));
      led_signal_warning();
    }
    return error == ESP_OK ? SPI_STATUS_OK : SPI_STATUS_ERROR;
  }
  if (command != SPI_ID_IR_FILE_LIST || capacity < IR_LIBRARY_LIST_HEADER)
    return SPI_STATUS_INVALID_ARG;
  write_u16(out, (uint16_t)s_file.count);
  out[2] = 0;
  size_t offset = IR_LIBRARY_LIST_HEADER;
  for (size_t i = index; i < s_file.count && out[2] < IR_LIBRARY_PAGE_ROWS; ++i) {
    const ir_signal_t *signal = &s_file.signals[i];
    size_t name_length = strnlen(signal->name, sizeof(signal->name));
    if (offset + IR_LIBRARY_ROW_HEADER + name_length > capacity)
      break;
    write_u16(out + offset, (uint16_t)i);
    out[offset + 2] = signal->is_raw;
    out[offset + 3] = (uint8_t)signal->data.protocol;
    memcpy(out + offset + 4, &signal->frequency, sizeof(uint32_t));
    memcpy(out + offset + 8, &signal->data.address, sizeof(uint32_t));
    memcpy(out + offset + 12, &signal->data.command, sizeof(uint32_t));
    out[offset + 16] = (uint8_t)name_length;
    memcpy(out + offset + IR_LIBRARY_ROW_HEADER, signal->name, name_length);
    offset += IR_LIBRARY_ROW_HEADER + name_length;
    ++out[2];
  }
  *out_length = (uint16_t)offset;
  return SPI_STATUS_OK;
}
