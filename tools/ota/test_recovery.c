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

#include <assert.h>
#include <stdio.h>
#include <string.h>

#define FLASH_SIZE 0x20000U
static unsigned char flash[FLASH_SIZE], saved[FLASH_SIZE];
static int cut = -1, mutations, partial;
static esp_err_t read_flash(uint32_t at, void *data, size_t n) {
  assert(at + n <= sizeof(flash)); memcpy(data, flash + at, n); return ESP_OK;
}
static esp_err_t write_flash(uint32_t at, const void *data, size_t n) {
  assert(at + n <= sizeof(flash));
  int fail = mutations++ == cut;
  size_t limit = fail ? (partial ? n / 2 : 0) : n;
  for (size_t i = 0; i < limit; i++) {
    assert((flash[at+i] & ((const unsigned char *)data)[i]) == ((const unsigned char *)data)[i]);
    flash[at+i] &= ((const unsigned char *)data)[i];
  }
  return fail ? ESP_FAIL : ESP_OK;
}
static esp_err_t erase_flash(uint32_t at, size_t n) {
  assert(at + n <= sizeof(flash));
  int fail = mutations++ == cut;
  memset(flash + at, 255, fail ? (partial ? n / 2 : 0) : n);
  return fail ? ESP_FAIL : ESP_OK;
}
static const ota_recovery_io_t IO = {read_flash, write_flash, erase_flash};
static void prepare(void) {
  memset(flash, 255, sizeof(flash)); cut = -1; mutations = 0;
  memset(flash + OTA_RECOVERY_TABLE, 17, OTA_RECOVERY_SECTOR);
  memset(flash + OTA_RECOVERY_OTADATA, 34, OTA_RECOVERY_SECTOR * 2);
  memcpy(flash + OTA_RECOVERY_OLD_TABLE, flash + OTA_RECOVERY_TABLE, OTA_RECOVERY_SECTOR);
  memcpy(flash + OTA_RECOVERY_OLD_OTA, flash + OTA_RECOVERY_OTADATA, OTA_RECOVERY_SECTOR * 2);
  memset(flash + OTA_RECOVERY_NEW_TABLE, 51, OTA_RECOVERY_SECTOR);
  memset(flash + OTA_RECOVERY_NEW_OTA, 68, OTA_RECOVERY_SECTOR * 2);
  ota_recovery_descriptor_t desc = {.magic=OTA_RECOVERY_MAGIC, .revision=OTA_RECOVERY_REVISION,
                                   .old_otadata=OTA_RECOVERY_OTADATA, .new_otadata=OTA_RECOVERY_OTADATA,
                                   .candidate_address=0x620000, .candidate_size=0x400000};
  const uint32_t addresses[] = {OTA_RECOVERY_OLD_TABLE, OTA_RECOVERY_OLD_OTA,
                               OTA_RECOVERY_NEW_TABLE, OTA_RECOVERY_NEW_OTA};
  for (unsigned i=0; i<4; i++)
    desc.snapshot_crc[i] = ota_recovery_crc(UINT32_MAX, flash+addresses[i], OTA_RECOVERY_SECTOR*(1+i%2));
  desc.crc=ota_recovery_crc(UINT32_MAX, &desc, offsetof(ota_recovery_descriptor_t, crc));
  assert(ota_recovery_seal(&IO, &desc)==ESP_OK);
}
static void consistent(int is_new) {
  assert(memcmp(flash+OTA_RECOVERY_TABLE, flash+(is_new ? OTA_RECOVERY_NEW_TABLE : OTA_RECOVERY_OLD_TABLE), OTA_RECOVERY_SECTOR)==0);
  assert(memcmp(flash+OTA_RECOVERY_OTADATA, flash+(is_new ? OTA_RECOVERY_NEW_OTA : OTA_RECOVERY_OLD_OTA), OTA_RECOVERY_SECTOR*2)==0);
}
int main(void) {
  prepare(); assert(ota_recovery_boot(&IO)==ESP_OK); consistent(0);
  prepare(); assert(ota_recovery_arm(&IO)==ESP_OK);
  memcpy(saved, flash, sizeof(flash)); mutations=0;
  assert(ota_recovery_boot(&IO)==ESP_OK); consistent(1);
  int operations=mutations;
  assert(ota_recovery_confirm(&IO, 0x20000)==ESP_ERR_INVALID_STATE);
  assert(ota_recovery_confirm(&IO, 0x620000)==ESP_OK);
  assert(ota_recovery_boot(&IO)==ESP_OK); consistent(1);
  for (partial=0; partial<2; partial++) {
    for (cut=0; cut<operations; cut++) {
      int failure=cut;
      memcpy(flash, saved, sizeof(flash)); mutations=0;
      assert(ota_recovery_boot(&IO)!=ESP_OK);
      cut=-1; assert(ota_recovery_boot(&IO)==ESP_OK);
      ota_recovery_descriptor_t desc; ota_recovery_state_t state;
      assert(ota_recovery_inspect(&IO,&desc,&state)==ESP_OK);
      consistent(state==OTA_RECOVERY_TESTING);
      assert(ota_recovery_boot(&IO)==ESP_OK); consistent(0);
      cut=failure;
    }
  }
  prepare(); assert(ota_recovery_arm(&IO)==ESP_OK);
  assert(ota_recovery_boot(&IO)==ESP_OK); memcpy(saved,flash,sizeof(flash));
  cut=-1; mutations=0; assert(ota_recovery_boot(&IO)==ESP_OK); operations=mutations;
  for (partial=0; partial<2; partial++) {
    for (cut=0; cut<operations; cut++) {
      int failure=cut; memcpy(flash,saved,sizeof(flash)); mutations=0;
      assert(ota_recovery_boot(&IO)!=ESP_OK); cut=-1;
      assert(ota_recovery_boot(&IO)==ESP_OK); consistent(0); cut=failure;
    }
  }
  prepare(); assert(ota_recovery_arm(&IO)==ESP_OK); flash[OTA_RECOVERY_NEW_TABLE]^=1;
  mutations=0; assert(ota_recovery_boot(&IO)==ESP_ERR_INVALID_CRC); assert(mutations==0);
  puts("PASS: recovery activation and rollback interrupted at every erase/write, partial operations, identity and CRC gates");
  return 0;
}
