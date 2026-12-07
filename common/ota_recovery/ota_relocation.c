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

#include "ota_relocation.h"

#include <string.h>

#define RELOCATION_CRC_INITIAL UINT32_MAX
#define RELOCATION_BITMAP_BITS 8U
#define RELOCATION_METADATA_SIZE (OTA_RECOVERY_SECTOR * 2U)
#define RELOCATION_FIRST_DATA (OTA_RECOVERY_TABLE + OTA_RECOVERY_SECTOR)
#define RELOCATION_FIRST_SCRATCH (OTA_RECOVERY_BASE + OTA_RECOVERY_SIZE)

static void yield_worker(ota_relocation_workspace_t *workspace) {
  if (workspace->yield != NULL)
    workspace->yield();
}

static bool overlaps(uint32_t address, uint32_t size, uint32_t other, uint32_t other_size) {
  return (uint64_t)address < (uint64_t)other + other_size &&
         (uint64_t)other < (uint64_t)address + size;
}

static bool same_identity(const ota_relocation_partition_t *a,
                          const ota_relocation_partition_t *b) {
  return a->type == b->type && a->subtype == b->subtype &&
         a->flags == b->flags && memcmp(a->label, b->label, sizeof(a->label)) == 0;
}

static bool is_journal(const ota_relocation_partition_t *entry) {
  return entry->type == OTA_RELOCATION_DATA && entry->subtype == OTA_RELOCATION_JOURNAL;
}

static bool is_otadata(const ota_relocation_partition_t *entry) {
  return entry->type == OTA_RELOCATION_DATA && entry->subtype == OTA_RELOCATION_OTA;
}

static bool valid_table(const ota_relocation_partition_t *table, uint32_t count,
                         uint32_t flash_size) {
  uint32_t apps = 0, otadata = 0, journals = 0;
  for (uint32_t i = 0; i < count; i++) {
    const ota_relocation_partition_t *entry = &table[i];
    if (entry->magic != OTA_RELOCATION_PART_MAGIC || entry->flags != 0 ||
        entry->size == 0 || entry->address < RELOCATION_FIRST_DATA ||
        entry->address % OTA_RECOVERY_SECTOR || entry->size % OTA_RECOVERY_SECTOR ||
        (uint64_t)entry->address + entry->size > flash_size)
      return false;
    for (uint32_t j = 0; j < i; j++)
      if (overlaps(entry->address, entry->size, table[j].address, table[j].size) ||
          memcmp(entry->label, table[j].label, sizeof(entry->label)) == 0)
        return false;
    if (entry->type == OTA_RELOCATION_APP) {
      if (entry->subtype < OTA_RELOCATION_OTA_MIN ||
          entry->subtype >= OTA_RELOCATION_OTA_MIN + OTA_RELOCATION_APP_COUNT ||
          entry->address % OTA_RELOCATION_APP_ALIGN)
        return false;
      uint32_t bit = 1U << (entry->subtype - OTA_RELOCATION_OTA_MIN);
      if (apps & bit)
        return false;
      apps |= bit;
    } else if (entry->type != OTA_RELOCATION_DATA) {
      return false;
    } else if (is_journal(entry)) {
      if (entry->address != OTA_RECOVERY_BASE || entry->size != OTA_RECOVERY_SIZE)
        return false;
      journals++;
    } else if (is_otadata(entry)) {
      if (entry->size != RELOCATION_METADATA_SIZE)
        return false;
      otadata++;
    }
  }
  return apps == ((1U << OTA_RELOCATION_APP_COUNT) - 1U) && otadata == 1 && journals == 1;
}

esp_err_t ota_relocation_build(const ota_relocation_layout_t *layout,
                               ota_relocation_plan_t *out_plan) {
  if (layout == NULL || out_plan == NULL || layout->old_table == NULL ||
      layout->new_table == NULL || layout->old_count != layout->new_count ||
      layout->flash_size > OTA_RELOCATION_FLASH_MAX || layout->flash_size == 0 ||
      layout->candidate_size == 0 || layout->fallback_size == 0 ||
      !valid_table(layout->old_table, layout->old_count, layout->flash_size) ||
      !valid_table(layout->new_table, layout->new_count, layout->flash_size))
    return ESP_ERR_NOT_SUPPORTED;
  memset(out_plan, 0, sizeof(*out_plan));
  out_plan->magic = OTA_RELOCATION_MAGIC;
  out_plan->flash_size = layout->flash_size;
  if (overlaps(layout->candidate_address, layout->candidate_size,
               layout->fallback_address, layout->fallback_size))
    return ESP_ERR_NOT_SUPPORTED;
  for (uint32_t i = 0; i < layout->old_count; i++) {
    const ota_relocation_partition_t *old = &layout->old_table[i];
    const ota_relocation_partition_t *next = NULL;
    for (uint32_t j = 0; j < layout->new_count; j++)
      if (same_identity(old, &layout->new_table[j]))
        next = &layout->new_table[j];
    if (next == NULL)
      return ESP_ERR_NOT_SUPPORTED;
    if (old->type == OTA_RELOCATION_APP)
      continue;
    if (overlaps(layout->candidate_address, layout->candidate_size, old->address, old->size) ||
        overlaps(next->address, next->size, layout->fallback_address, layout->fallback_size))
      return ESP_ERR_NOT_SUPPORTED;
    if (is_otadata(old)) {
      out_plan->old_otadata = old->address;
      out_plan->new_otadata = next->address;
      continue;
    }
    if (is_journal(old) || (old->address == next->address && old->size == next->size))
      continue;
    if (next->size < old->size || out_plan->move_count == OTA_RELOCATION_MOVES)
      return ESP_ERR_NOT_SUPPORTED;
    ota_relocation_move_t *move = &out_plan->moves[out_plan->move_count++];
    *move = (ota_relocation_move_t){old->address, next->address, old->size, next->size};
  }
  for (uint32_t address = RELOCATION_FIRST_SCRATCH; address < layout->flash_size;
       address += OTA_RECOVERY_SECTOR) {
    bool is_free = !overlaps(address, OTA_RECOVERY_SECTOR, layout->fallback_address, layout->fallback_size) &&
                   !overlaps(address, OTA_RECOVERY_SECTOR, layout->candidate_address, layout->candidate_size);
    for (uint32_t i = 0; is_free && i < layout->old_count; i++) {
      const ota_relocation_partition_t *old = &layout->old_table[i];
      const ota_relocation_partition_t *next = &layout->new_table[i];
      if ((old->type != OTA_RELOCATION_APP && overlaps(address, OTA_RECOVERY_SECTOR, old->address, old->size)) ||
          (next->type != OTA_RELOCATION_APP && overlaps(address, OTA_RECOVERY_SECTOR, next->address, next->size)))
        is_free = false;
    }
    if (!is_free)
      continue;
    ota_relocation_extent_t *last = out_plan->extent_count ?
        &out_plan->extents[out_plan->extent_count - 1] : NULL;
    if (last != NULL && last->address + last->size == address) {
      last->size += OTA_RECOVERY_SECTOR;
    } else {
      if (out_plan->extent_count == OTA_RELOCATION_EXTENTS)
        return ESP_ERR_NOT_SUPPORTED;
      out_plan->extents[out_plan->extent_count++] =
          (ota_relocation_extent_t){address, OTA_RECOVERY_SECTOR};
    }
  }
  out_plan->crc = ota_recovery_crc(RELOCATION_CRC_INITIAL, out_plan,
                                  offsetof(ota_relocation_plan_t, crc));
  return out_plan->crc != 0 ? ESP_OK : ESP_ERR_INVALID_CRC;
}

static bool erased(const uint8_t *data) {
  for (size_t i = 0; i < OTA_RECOVERY_SECTOR; i++)
    if (data[i] != UINT8_MAX)
      return false;
  return true;
}

static uint32_t scratch_address(const ota_relocation_plan_t *plan, uint32_t index) {
  for (uint32_t i = 0; i < plan->extent_count; i++) {
    uint32_t count = plan->extents[i].size / OTA_RECOVERY_SECTOR;
    if (index < count)
      return plan->extents[i].address + index * OTA_RECOVERY_SECTOR;
    index -= count;
  }
  return 0;
}

static bool has_sector(const ota_relocation_snapshot_t *snapshot, uint32_t address) {
  uint32_t index = address / OTA_RECOVERY_SECTOR;
  return (snapshot->bitmap[index / RELOCATION_BITMAP_BITS] &
          (1U << (index % RELOCATION_BITMAP_BITS))) != 0;
}

esp_err_t ota_relocation_measure(const ota_recovery_io_t *io,
                                 const ota_relocation_plan_t *plan,
                                 ota_relocation_workspace_t *workspace) {
  uint32_t used = 0;
  for (uint32_t i = 0; i < plan->move_count; i++) {
    const ota_relocation_move_t *move = &plan->moves[i];
    for (uint32_t offset = 0; offset < move->source_size; offset += OTA_RECOVERY_SECTOR) {
      esp_err_t error = io->read(move->source + offset, workspace->buffer, OTA_RECOVERY_SECTOR);
      if (error != ESP_OK)
        return error;
      yield_worker(workspace);
      if (!erased(workspace->buffer) && scratch_address(plan, used++) == 0)
        return ESP_ERR_NO_MEM;
    }
  }
  return ESP_OK;
}

static esp_err_t verify_snapshot(const ota_recovery_io_t *io,
                                 const ota_relocation_plan_t *plan,
                                 ota_relocation_workspace_t *workspace) {
  ota_relocation_snapshot_t *snapshot = &workspace->snapshot;
  esp_err_t error = io->read(OTA_RECOVERY_DATA_SNAPSHOT, snapshot, sizeof(*snapshot));
  if (error != ESP_OK)
    return error;
  if (snapshot->magic != OTA_RELOCATION_MAGIC || snapshot->plan_crc != plan->crc ||
      snapshot->crc != ota_recovery_crc(RELOCATION_CRC_INITIAL, snapshot,
                                        offsetof(ota_relocation_snapshot_t, crc)))
    return ESP_ERR_INVALID_CRC;
  uint32_t used = 0, crc = RELOCATION_CRC_INITIAL;
  for (uint32_t i = 0; i < plan->move_count; i++) {
    const ota_relocation_move_t *move = &plan->moves[i];
    for (uint32_t offset = 0; offset < move->source_size; offset += OTA_RECOVERY_SECTOR) {
      memset(workspace->buffer, UINT8_MAX, OTA_RECOVERY_SECTOR);
      if (has_sector(snapshot, move->source + offset)) {
        uint32_t address = scratch_address(plan, used++);
        if (address == 0)
          return ESP_ERR_INVALID_SIZE;
        error = io->read(address, workspace->buffer, OTA_RECOVERY_SECTOR);
        if (error != ESP_OK)
          return error;
      }
      crc = ota_recovery_crc(crc, workspace->buffer, OTA_RECOVERY_SECTOR);
      yield_worker(workspace);
    }
  }
  return crc == snapshot->data_crc ? ESP_OK : ESP_ERR_INVALID_CRC;
}

esp_err_t ota_relocation_stage(const ota_recovery_io_t *io,
                               const ota_relocation_plan_t *plan,
                               ota_relocation_workspace_t *workspace) {
  esp_err_t error = ota_relocation_measure(io, plan, workspace);
  if (error != ESP_OK)
    return error;
  ota_relocation_snapshot_t *snapshot = &workspace->snapshot;
  memset(snapshot, 0, sizeof(*snapshot));
  snapshot->magic = OTA_RELOCATION_MAGIC;
  snapshot->plan_crc = plan->crc;
  snapshot->data_crc = RELOCATION_CRC_INITIAL;
  uint32_t used = 0;
  for (uint32_t i = 0; i < plan->move_count; i++) {
    const ota_relocation_move_t *move = &plan->moves[i];
    for (uint32_t offset = 0; offset < move->source_size; offset += OTA_RECOVERY_SECTOR) {
      error = io->read(move->source + offset, workspace->buffer, OTA_RECOVERY_SECTOR);
      if (error != ESP_OK)
        return error;
      snapshot->data_crc = ota_recovery_crc(snapshot->data_crc, workspace->buffer, OTA_RECOVERY_SECTOR);
      yield_worker(workspace);
      if (erased(workspace->buffer))
        continue;
      uint32_t address = scratch_address(plan, used++);
      if (address == 0)
        return ESP_ERR_NO_MEM;
      error = io->erase(address, OTA_RECOVERY_SECTOR);
      if (error == ESP_OK) error = io->write(address, workspace->buffer, OTA_RECOVERY_SECTOR);
      if (error == ESP_OK) error = io->read(address, workspace->verify, OTA_RECOVERY_SECTOR);
      if (error != ESP_OK)
        return error;
      if (memcmp(workspace->buffer, workspace->verify, OTA_RECOVERY_SECTOR) != 0)
        return ESP_ERR_INVALID_CRC;
      uint32_t index = (move->source + offset) / OTA_RECOVERY_SECTOR;
      snapshot->bitmap[index / RELOCATION_BITMAP_BITS] |= 1U << (index % RELOCATION_BITMAP_BITS);
    }
  }
  snapshot->crc = ota_recovery_crc(RELOCATION_CRC_INITIAL, snapshot,
                                  offsetof(ota_relocation_snapshot_t, crc));
  error = io->erase(OTA_RECOVERY_DATA_SNAPSHOT, OTA_RECOVERY_SECTOR);
  if (error == ESP_OK) error = io->write(OTA_RECOVERY_DATA_SNAPSHOT, snapshot, sizeof(*snapshot));
  if (error == ESP_OK) error = verify_snapshot(io, plan, workspace);
  if (error == ESP_OK) error = ota_recovery_data_mark(io, OTA_RECOVERY_DATA_STAGED);
  return error;
}

esp_err_t ota_relocation_apply(const ota_recovery_io_t *io,
                               const ota_relocation_plan_t *plan,
                               ota_relocation_workspace_t *workspace, bool is_rollback) {
  esp_err_t error = verify_snapshot(io, plan, workspace);
  if (error != ESP_OK)
    return error;
  uint32_t used = 0;
  for (uint32_t i = 0; i < plan->move_count; i++) {
    const ota_relocation_move_t *move = &plan->moves[i];
    uint32_t destination = is_rollback ? move->source : move->destination;
    uint32_t size = is_rollback ? move->source_size : move->destination_size;
    for (uint32_t offset = 0; offset < size; offset += OTA_RECOVERY_SECTOR) {
      memset(workspace->buffer, UINT8_MAX, OTA_RECOVERY_SECTOR);
      if (offset < move->source_size && has_sector(&workspace->snapshot, move->source + offset)) {
        uint32_t address = scratch_address(plan, used++);
        if (address == 0)
          return ESP_ERR_INVALID_SIZE;
        error = io->read(address, workspace->buffer, OTA_RECOVERY_SECTOR);
        if (error != ESP_OK)
          return error;
      }
      error = io->erase(destination + offset, OTA_RECOVERY_SECTOR);
      if (error == ESP_OK && !erased(workspace->buffer))
        error = io->write(destination + offset, workspace->buffer, OTA_RECOVERY_SECTOR);
      if (error == ESP_OK) error = io->read(destination + offset, workspace->verify, OTA_RECOVERY_SECTOR);
      if (error != ESP_OK)
        return error;
      if (memcmp(workspace->buffer, workspace->verify, OTA_RECOVERY_SECTOR) != 0)
        return ESP_ERR_INVALID_CRC;
      yield_worker(workspace);
    }
  }
  return ota_recovery_data_mark(io, is_rollback ? OTA_RECOVERY_DATA_RESTORED : OTA_RECOVERY_DATA_APPLIED);
}
