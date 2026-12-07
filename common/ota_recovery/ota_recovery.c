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

#include "ota_recovery.h"

#include <string.h>

#define CRC_POLYNOMIAL 0xedb88320U
#define CRC_INITIAL UINT32_MAX
#define CRC_BITS 8U
#define STAMP_WORDS 4U

typedef struct {
  uint32_t magic;
  uint32_t address;
  uint32_t inverse;
  uint32_t crc;
} ota_recovery_stamp_t;

static const uint32_t SNAPSHOT_ADDRESSES[] = {
    OTA_RECOVERY_OLD_TABLE, OTA_RECOVERY_OLD_OTA,
    OTA_RECOVERY_NEW_TABLE, OTA_RECOVERY_NEW_OTA};
static const uint32_t SNAPSHOT_SIZES[] = {
    OTA_RECOVERY_SECTOR, OTA_RECOVERY_SECTOR * 2,
    OTA_RECOVERY_SECTOR, OTA_RECOVERY_SECTOR * 2};

uint32_t ota_recovery_crc(uint32_t crc, const void *data, size_t size) {
  const uint8_t *bytes = data;
  for (size_t index = 0; index < size; index++) {
    crc ^= bytes[index];
    for (uint32_t bit = 0; bit < CRC_BITS; bit++)
      crc = (crc >> 1) ^ ((0U - (crc & 1U)) & CRC_POLYNOMIAL);
  }
  return crc;
}

static esp_err_t stamp_read(const ota_recovery_io_t *io, uint32_t address,
                            bool *out_valid, bool *out_dirty) {
  ota_recovery_stamp_t stamp;
  esp_err_t error = io->read(address, &stamp, sizeof(stamp));
  if (error != ESP_OK)
    return error;
  *out_dirty = stamp.magic != UINT32_MAX || stamp.address != UINT32_MAX ||
               stamp.inverse != UINT32_MAX || stamp.crc != UINT32_MAX;
  *out_valid = stamp.magic == OTA_RECOVERY_STAMP && stamp.address == address &&
               stamp.inverse == ~address &&
               stamp.crc == ota_recovery_crc(CRC_INITIAL, &stamp, offsetof(ota_recovery_stamp_t, crc));
  return ESP_OK;
}

static esp_err_t stamp_write(const ota_recovery_io_t *io, uint32_t address) {
  ota_recovery_stamp_t stamp = {.magic = OTA_RECOVERY_STAMP, .address = address,
                                .inverse = ~address};
  stamp.crc = ota_recovery_crc(CRC_INITIAL, &stamp, offsetof(ota_recovery_stamp_t, crc));
  esp_err_t error = io->write(address, &stamp, sizeof(stamp));
  bool valid = false, dirty = false;
  if (error == ESP_OK)
    error = stamp_read(io, address, &valid, &dirty);
  return error != ESP_OK ? error : valid ? ESP_OK : ESP_ERR_INVALID_CRC;
}

static esp_err_t verify_snapshots(const ota_recovery_io_t *io,
                                  const ota_recovery_descriptor_t *descriptor) {
  uint32_t buffer[OTA_RECOVERY_CHUNK / sizeof(uint32_t)];
  for (uint32_t index = 0; index < OTA_RECOVERY_SNAPSHOT_COUNT; index++) {
    uint32_t crc = CRC_INITIAL;
    for (uint32_t offset = 0; offset < SNAPSHOT_SIZES[index]; offset += sizeof(buffer)) {
      esp_err_t error = io->read(SNAPSHOT_ADDRESSES[index] + offset, buffer, sizeof(buffer));
      if (error != ESP_OK)
        return error;
      crc = ota_recovery_crc(crc, buffer, sizeof(buffer));
    }
    if (crc != descriptor->snapshot_crc[index])
      return ESP_ERR_INVALID_CRC;
  }
  return ESP_OK;
}

esp_err_t ota_recovery_inspect(const ota_recovery_io_t *io,
                                ota_recovery_descriptor_t *out_descriptor,
                                ota_recovery_state_t *out_state) {
  if (io == NULL || io->read == NULL || out_descriptor == NULL || out_state == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_state = OTA_RECOVERY_IDLE;
  esp_err_t error = io->read(OTA_RECOVERY_DESCRIPTOR, out_descriptor, sizeof(*out_descriptor));
  if (error != ESP_OK)
    return error;
  if (out_descriptor->magic != OTA_RECOVERY_MAGIC ||
      out_descriptor->revision != OTA_RECOVERY_REVISION ||
      out_descriptor->crc != ota_recovery_crc(CRC_INITIAL, out_descriptor,
                                               offsetof(ota_recovery_descriptor_t, crc)))
    return ESP_OK; /* No primary metadata is touched before a complete descriptor exists. */
  bool valid = false, dirty = false;
  error = stamp_read(io, OTA_RECOVERY_COMMITTED, &valid, &dirty);
  if (error != ESP_OK)
    return error;
  if (valid) {
    *out_state = OTA_RECOVERY_ACCEPTED;
    return ESP_OK;
  }
  error = stamp_read(io, OTA_RECOVERY_ROLLED_BACK, &valid, &dirty);
  if (error != ESP_OK)
    return error;
  if (valid) {
    *out_state = OTA_RECOVERY_RESTORED;
    return ESP_OK;
  }
  error = stamp_read(io, OTA_RECOVERY_TRIAL, &valid, &dirty);
  if (error != ESP_OK)
    return error;
  if (dirty) {
    *out_state = OTA_RECOVERY_TESTING;
    return ESP_OK;
  }
  error = stamp_read(io, OTA_RECOVERY_ARMED, &valid, &dirty);
  if (error == ESP_OK)
    *out_state = valid ? OTA_RECOVERY_PENDING : OTA_RECOVERY_PREPARED;
  return error;
}

esp_err_t ota_recovery_seal(const ota_recovery_io_t *io,
                            const ota_recovery_descriptor_t *descriptor) {
  if (io == NULL || io->write == NULL || descriptor == NULL ||
      descriptor->magic != OTA_RECOVERY_MAGIC || descriptor->revision != OTA_RECOVERY_REVISION ||
      descriptor->crc != ota_recovery_crc(CRC_INITIAL, descriptor,
                                           offsetof(ota_recovery_descriptor_t, crc)))
    return ESP_ERR_INVALID_ARG;
  esp_err_t error = verify_snapshots(io, descriptor);
  const uint32_t flags[] = {OTA_RECOVERY_ARMED, OTA_RECOVERY_TRIAL,
                            OTA_RECOVERY_COMMITTED, OTA_RECOVERY_ROLLED_BACK,
                            OTA_RECOVERY_DATA_STAGED, OTA_RECOVERY_DATA_APPLIED,
                            OTA_RECOVERY_DATA_RESTORED};
  for (size_t index = 0; error == ESP_OK && index < sizeof(flags) / sizeof(flags[0]); index++) {
    bool valid = false, dirty = false;
    error = stamp_read(io, flags[index], &valid, &dirty);
    if (error == ESP_OK && dirty)
      error = ESP_ERR_INVALID_STATE;
  }
  if (error == ESP_OK)
    error = io->write(OTA_RECOVERY_DESCRIPTOR, descriptor, sizeof(*descriptor));
  ota_recovery_descriptor_t check;
  if (error == ESP_OK)
    error = io->read(OTA_RECOVERY_DESCRIPTOR, &check, sizeof(check));
  return error != ESP_OK ? error : memcmp(&check, descriptor, sizeof(check)) == 0
                                     ? ESP_OK : ESP_ERR_INVALID_CRC;
}

esp_err_t ota_recovery_arm(const ota_recovery_io_t *io) {
  ota_recovery_descriptor_t descriptor;
  ota_recovery_state_t state;
  esp_err_t error = ota_recovery_inspect(io, &descriptor, &state);
  if (error != ESP_OK)
    return error;
  if (state != OTA_RECOVERY_PREPARED)
    return ESP_ERR_INVALID_STATE;
  error = verify_snapshots(io, &descriptor);
  return error == ESP_OK ? stamp_write(io, OTA_RECOVERY_ARMED) : error;
}

static esp_err_t restore_region(const ota_recovery_io_t *io, uint32_t from,
                                uint32_t to, size_t size) {
  uint32_t buffer[OTA_RECOVERY_CHUNK / sizeof(uint32_t)];
  uint32_t check[OTA_RECOVERY_CHUNK / sizeof(uint32_t)];
  esp_err_t error = io->erase(to, size);
  for (size_t offset = 0; error == ESP_OK && offset < size; offset += sizeof(buffer)) {
    error = io->read(from + offset, buffer, sizeof(buffer));
    if (error == ESP_OK)
      error = io->write(to + offset, buffer, sizeof(buffer));
    if (error == ESP_OK)
      error = io->read(to + offset, check, sizeof(check));
    if (error == ESP_OK && memcmp(buffer, check, sizeof(buffer)) != 0)
      error = ESP_ERR_INVALID_CRC;
  }
  return error;
}

esp_err_t ota_recovery_boot(const ota_recovery_io_t *io) {
  ota_recovery_descriptor_t descriptor;
  ota_recovery_state_t state;
  esp_err_t error = ota_recovery_inspect(io, &descriptor, &state);
  if (error != ESP_OK || state == OTA_RECOVERY_IDLE || state == OTA_RECOVERY_ACCEPTED ||
      state == OTA_RECOVERY_RESTORED)
    return error;
  error = verify_snapshots(io, &descriptor);
  if (error != ESP_OK)
    return error;
  bool is_new = state == OTA_RECOVERY_PENDING;
  if (is_new && descriptor.relocation_crc != 0) {
    bool is_staged = false;
    error = ota_recovery_data_ready(io, OTA_RECOVERY_DATA_STAGED, &is_staged);
    if (error != ESP_OK || !is_staged)
      return error; /* Run the installed firmware's early, offline staging path first. */
  }
  error = restore_region(io, is_new ? OTA_RECOVERY_NEW_TABLE : OTA_RECOVERY_OLD_TABLE,
                         OTA_RECOVERY_TABLE, OTA_RECOVERY_SECTOR);
  if (error == ESP_OK)
    error = restore_region(io, is_new ? OTA_RECOVERY_NEW_OTA : OTA_RECOVERY_OLD_OTA,
                           is_new ? descriptor.new_otadata : descriptor.old_otadata, OTA_RECOVERY_SECTOR * 2);
  if (error == ESP_OK)
    error = stamp_write(io, is_new ? OTA_RECOVERY_TRIAL : OTA_RECOVERY_ROLLED_BACK);
  return error;
}

esp_err_t ota_recovery_confirm(const ota_recovery_io_t *io, uint32_t running_address) {
  ota_recovery_descriptor_t descriptor;
  ota_recovery_state_t state;
  esp_err_t error = ota_recovery_inspect(io, &descriptor, &state);
  if (error != ESP_OK || state != OTA_RECOVERY_TESTING)
    return error;
  if (descriptor.candidate_address != running_address)
    return ESP_ERR_INVALID_STATE;
  return stamp_write(io, OTA_RECOVERY_COMMITTED);
}

esp_err_t ota_recovery_abort(const ota_recovery_io_t *io) {
  return stamp_write(io, OTA_RECOVERY_TRIAL);
}

esp_err_t ota_recovery_data_ready(const ota_recovery_io_t *io, uint32_t address, bool *out_ready) {
  if (out_ready == NULL || (address != OTA_RECOVERY_DATA_STAGED &&
      address != OTA_RECOVERY_DATA_APPLIED && address != OTA_RECOVERY_DATA_RESTORED))
    return ESP_ERR_INVALID_ARG;
  bool dirty = false;
  return stamp_read(io, address, out_ready, &dirty);
}

esp_err_t ota_recovery_data_mark(const ota_recovery_io_t *io, uint32_t address) {
  bool ready = false;
  esp_err_t error = ota_recovery_data_ready(io, address, &ready);
  if (error != ESP_OK || ready)
    return error;
  return stamp_write(io, address);
}
