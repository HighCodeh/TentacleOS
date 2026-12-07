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
#include "ota_migration.h"
#include <stdlib.h>

#include <assert.h>
#include <stdio.h>
#include <string.h>

#define FLASH_SIZE 0x80000U
static uint8_t flash[FLASH_SIZE], saved[FLASH_SIZE], staged[FLASH_SIZE];
static ota_relocation_workspace_t workspace;
static ota_relocation_plan_t plan;
static ota_relocation_partition_t old[8], next[8];
static int cut = -1, mutations, partial;
static esp_err_t read_flash(uint32_t at, void *out, size_t size) {
  assert(at + size <= FLASH_SIZE); memcpy(out, flash + at, size); return ESP_OK;
}
static esp_err_t write_flash(uint32_t at, const void *data, size_t size) {
  assert(at + size <= FLASH_SIZE);
  bool fail = mutations++ == cut;
  size_t count = fail ? (partial ? size / 2 : 0) : size;
  for (size_t i = 0; i < count; i++) {
    assert((flash[at+i] & ((const uint8_t *)data)[i]) == ((const uint8_t *)data)[i]);
    flash[at+i] &= ((const uint8_t *)data)[i];
  }
  return fail ? ESP_FAIL : ESP_OK;
}
static esp_err_t erase_flash(uint32_t at, size_t size) {
  assert(at + size <= FLASH_SIZE);
  bool fail = mutations++ == cut;
  memset(flash+at, 255, fail ? (partial ? size / 2 : 0) : size);
  return fail ? ESP_FAIL : ESP_OK;
}
static const ota_recovery_io_t IO = {read_flash, write_flash, erase_flash};
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define MIGRATION_CRC_INITIAL UINT32_MAX
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
typedef struct {uint32_t address;} esp_partition_t;
static esp_partition_t running = {0x20000};
static unsigned restarts;
static void yield_relocation(void) {}
static void *heap_caps_malloc(size_t size, int caps) {assert(caps==3);return malloc(size);}
static const esp_partition_t *esp_ota_get_running_partition(void) {return &running;}
static void esp_restart(void) {restarts++;}
/* EARLY_RECOVERY */
static void setup(void) {
  memset(flash, 255, sizeof(flash));
  memset(old, 0, sizeof(old));
  const uint32_t address[] = {0x9000,0xf000,0x11000,0x12000,0x20000,0x40000,0x60000,0x62000};
  const uint32_t size[] = {0x4000,0x2000,0x1000,0xe000,0x20000,0x20000,0x2000,0x8000};
  const uint8_t subtype[] = {2,0,1,0x40,0x10,0x11,3,0x83};
  for (size_t i=0; i<8; i++) {
    old[i]=(ota_relocation_partition_t){.magic=0x50aa,.type=(i==4||i==5)?0:1,
        .subtype=subtype[i],.address=address[i],.size=size[i]};
    old[i].label[0]='a'+i;
  }
  memcpy(next,old,sizeof(old));
  next[0].address=0x70000; next[1].address=0x78000; next[2].address=0x76000;
  next[6].address=0x74000; next[7].address=0x63000; next[7].size=0x9000;
  // Assets shift into their own source and grow; sparse sectors must stay erased.
  memset(flash+0x9000,0x23,0x1000);memset(flash+0x11000,0x45,0x1000);
  memset(flash+0x60000,0x67,0x1000);memset(flash+0x62000,0x89,0x1000);
  memset(flash+0x65000,0xab,0x1000);memset(flash+0x69000,0xcd,0x1000);
  memcpy(saved,flash,sizeof(flash));cut=-1;mutations=0;
}
static ota_relocation_layout_t layout(void) {
  return (ota_relocation_layout_t){old,next,8,8,FLASH_SIZE,0x20000,0x10000,0x40000,0x10000};
}
static void original(void) {
  for (unsigned i=0;i<plan.move_count;i++)
    assert(memcmp(flash+plan.moves[i].source,saved+plan.moves[i].source,plan.moves[i].source_size)==0);
}
static void migrated(void) {
  for (unsigned i=0;i<plan.move_count;i++) {
    const ota_relocation_move_t *move=&plan.moves[i];
    assert(memcmp(flash+move->destination,saved+move->source,move->source_size)==0);
    for (uint32_t k=move->source_size;k<move->destination_size;k++)
      assert(flash[move->destination+k]==255);
  }
}
static void prepare_journal(void) {
  const uint32_t source[] = {OTA_RECOVERY_TABLE, plan.old_otadata, 0, 0};
  const uint32_t target[] = {OTA_RECOVERY_OLD_TABLE, OTA_RECOVERY_OLD_OTA,
                            OTA_RECOVERY_NEW_TABLE, OTA_RECOVERY_NEW_OTA};
  ota_recovery_descriptor_t descriptor = {.magic=OTA_RECOVERY_MAGIC, .revision=OTA_RECOVERY_REVISION,
    .candidate_address=0x40000, .candidate_size=0x10000, .fallback_address=0x20000,
    .old_otadata=plan.old_otadata, .new_otadata=plan.new_otadata, .relocation_crc=plan.crc};
  for (unsigned i=0;i<4;i++) {
    uint32_t size=OTA_RECOVERY_SECTOR*(1+i%2);
    if (i<2) memcpy(flash+target[i],flash+source[i],size);
    else memset(flash+target[i],0x31+i,size);
    descriptor.snapshot_crc[i]=ota_recovery_crc(UINT32_MAX,flash+target[i],size);
  }
  descriptor.crc=ota_recovery_crc(UINT32_MAX,&descriptor,offsetof(ota_recovery_descriptor_t,crc));
  memcpy(flash+OTA_RECOVERY_DATA_PLAN,&plan,sizeof(plan));
  assert(ota_recovery_seal(&IO,&descriptor)==ESP_OK);
  assert(ota_recovery_arm(&IO)==ESP_OK);
}

static void startup_sequence(void) {
  setup();ota_relocation_layout_t config=layout();
  assert(ota_relocation_build(&config,&plan)==ESP_OK);prepare_journal();
  assert(ota_recovery_boot(&IO)==ESP_OK);
  ota_recovery_descriptor_t descriptor;ota_recovery_state_t state;
  assert(ota_recovery_inspect(&IO,&descriptor,&state)==ESP_OK && state==OTA_RECOVERY_PENDING);
  running.address=0x20000;restarts=0;
  assert(ota_migration_startup()==ESP_FAIL && restarts==1);original();
  assert(ota_recovery_boot(&IO)==ESP_OK);
  assert(ota_recovery_inspect(&IO,&descriptor,&state)==ESP_OK && state==OTA_RECOVERY_TESTING);
  assert(memcmp(flash+plan.new_otadata,flash+OTA_RECOVERY_NEW_OTA,8192)==0);
  running.address=0x40000;assert(ota_migration_startup()==ESP_OK);migrated();
  memset(flash+next[0].address,0x11,next[0].size);
  assert(ota_recovery_boot(&IO)==ESP_OK);
  assert(ota_recovery_inspect(&IO,&descriptor,&state)==ESP_OK && state==OTA_RECOVERY_RESTORED);
  running.address=0x20000;assert(ota_migration_startup()==ESP_OK);original();
  memset(flash+old[0].address,0x22,old[0].size);
  assert(ota_recovery_boot(&IO)==ESP_OK && ota_migration_startup()==ESP_OK);
  assert(flash[old[0].address]==0x22); // Restored marker must preserve later user writes.
  setup();assert(ota_relocation_build(&config,&plan)==ESP_OK);prepare_journal();
  flash[OTA_RECOVERY_DATA_PLAN]^=1;
  assert(ota_migration_startup()==ESP_ERR_INVALID_CRC);
  assert(ota_recovery_boot(&IO)==ESP_OK && ota_migration_startup()==ESP_OK);original();
}

int main(void) {
  setup();ota_relocation_layout_t config=layout();
  assert(ota_relocation_build(&config,&plan)==ESP_OK);
  assert(plan.old_otadata==0xf000 && plan.new_otadata==0x78000 && plan.move_count==4);
  assert(ota_relocation_measure(&IO,&plan,&workspace)==ESP_OK);
  mutations=0;assert(ota_relocation_stage(&IO,&plan,&workspace)==ESP_OK);int stage_ops=mutations;
  original();memcpy(staged,flash,sizeof(flash));
  mutations=0;assert(ota_relocation_apply(&IO,&plan,&workspace,false)==ESP_OK);int apply_ops=mutations;
  migrated();mutations=0;assert(ota_relocation_apply(&IO,&plan,&workspace,true)==ESP_OK);int restore_ops=mutations;
  original();
  for (partial=0;partial<2;partial++) {
    for (int fail=0;fail<stage_ops;fail++) {
      memcpy(flash,saved,sizeof(flash));cut=fail;mutations=0;
      assert(ota_relocation_stage(&IO,&plan,&workspace)!=ESP_OK);original();
      cut=-1;assert(ota_relocation_stage(&IO,&plan,&workspace)==ESP_OK);original();
    }
    for (int fail=0;fail<apply_ops;fail++) {
      memcpy(flash,staged,sizeof(flash));cut=fail;mutations=0;
      assert(ota_relocation_apply(&IO,&plan,&workspace,false)!=ESP_OK);
      cut=-1;assert(ota_relocation_apply(&IO,&plan,&workspace,true)==ESP_OK);original();
    }
    for (int fail=0;fail<restore_ops;fail++) {
      memcpy(flash,staged,sizeof(flash));cut=-1;
      assert(ota_relocation_apply(&IO,&plan,&workspace,false)==ESP_OK);
      // Simulate candidate writes to migrated NVS before it fails its health check.
      memset(flash+next[0].address,0x11,next[0].size);
      cut=fail;mutations=0;assert(ota_relocation_apply(&IO,&plan,&workspace,true)!=ESP_OK);
      cut=-1;assert(ota_relocation_apply(&IO,&plan,&workspace,true)==ESP_OK);original();
    }
  }
  memcpy(flash,staged,sizeof(flash));flash[plan.extents[0].address]^=1;cut=-1;mutations=0;
  assert(ota_relocation_apply(&IO,&plan,&workspace,false)==ESP_ERR_INVALID_CRC && mutations==0);
  memcpy(flash,saved,sizeof(flash));ota_relocation_plan_t full=plan;full.extent_count=0;mutations=0;
  assert(ota_relocation_stage(&IO,&full,&workspace)==ESP_ERR_NO_MEM && mutations==0);original();
  next[7].size=old[7].size-4096;assert(ota_relocation_build(&config,&plan)!=ESP_OK);
  setup();next[0].address=0x20000;assert(ota_relocation_build(&config,&plan)!=ESP_OK);
  setup();next[3].address+=4096;assert(ota_relocation_build(&config,&plan)!=ESP_OK);
  // Cross-partition cycle: NVS and PHY exchange equal-size ranges.
  setup();old[0].size=4096;memcpy(next,old,sizeof(old));
  next[0].address=old[2].address;next[2].address=old[0].address;
  assert(ota_relocation_build(&config,&plan)==ESP_OK);
  assert(ota_relocation_stage(&IO,&plan,&workspace)==ESP_OK);
  assert(ota_relocation_apply(&IO,&plan,&workspace,false)==ESP_OK);migrated();
  assert(ota_relocation_apply(&IO,&plan,&workspace,true)==ESP_OK);original();
  startup_sequence();
  puts("PASS: sparse data relocation, NVS/PHY swap, overlapping/growing assets, all partial write/erase cuts, rollback and capacity/corruption gates");
}
