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

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ota_migration.h"
#include "ota_relocation.h"
#define PART_TYPE_APP 0
#define PART_TYPE_DATA 1
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define ESP_OTA_IMG_VALID 2
#define ESP_IMAGE_VERIFY 1
#define ESP_LOGE(...) ((void)0)
#define MIGRATION_APP_ALIGN 0x10000U
#define MIGRATION_APP_COUNT 2U
#define MIGRATION_SUBTYPE_MIN 0x10U
#define MIGRATION_RECOVERY_SUBTYPE 0x40U
#define ESP_PARTITION_MAGIC 0x50aa

typedef struct {uint32_t offset,size;} esp_partition_pos_t;
typedef struct {uint16_t magic; uint8_t type,subtype; esp_partition_pos_t pos; uint8_t label[16]; uint32_t flags;} esp_partition_info_t;
typedef struct {uint32_t address,size;uint8_t subtype;} esp_partition_t;
typedef struct {uint32_t image_len;} esp_image_metadata_t;
typedef int esp_ota_img_states_t;
static esp_partition_info_t installed[96], proposed[96];
static esp_partition_t running={0x20000,0x600000,0x10};
static esp_partition_t selected={0x20000,0x600000,0x10};
static int live_allocations, state_error;
static bool allocation_failure;
static uint32_t running_size=0x470000;
bool ota_migration_available(void) {return true;}
static const esp_partition_t *esp_ota_get_running_partition(void) {return &running;}
static const esp_partition_t *esp_ota_get_boot_partition(void) {return &selected;}
static esp_err_t esp_ota_get_state_partition(const esp_partition_t *p,esp_ota_img_states_t *s) {(void)p;*s=ESP_OTA_IMG_VALID;return state_error;}
static void *heap_caps_malloc(size_t n,int caps) {assert(caps==3);if(allocation_failure)return NULL;live_allocations++;return malloc(n);}
static void tracked_free(void *p) {if(p)live_allocations--;free(p);}
#define free tracked_free
static esp_err_t read_flash(uint32_t at,void *out,size_t n) {assert(at==0x8000 && n==3072);memcpy(out,installed,n);return ESP_OK;}
static esp_err_t esp_flash_get_size(void *chip,uint32_t *out) {(void)chip;*out=0x1000000;return ESP_OK;}
static esp_err_t esp_partition_table_verify(const esp_partition_info_t *table,bool log,int *count) {(void)log;*count=0;while(*count<96 && table[*count].magic==0x50aa)(*count)++;return ESP_OK;}
static esp_err_t esp_image_verify(int mode,const esp_partition_pos_t *p,esp_image_metadata_t *out) {(void)mode;assert(p->offset==running.address);out->image_len=running_size;return ESP_OK;}
/* VALIDATOR */
static void setup(void) {
  memset(installed,0xff,sizeof(installed));
  const uint32_t addresses[]={0x9000,0xf000,0x11000,0x12000,0x20000,0x620000,0xc20000,0xc30000};
  const uint32_t sizes[]={0x6000,0x2000,0x1000,0xe000,0x600000,0x600000,0x10000,0x3d0000};
  const uint8_t subtypes[]={2,0,1,0x40,0x10,0x11,3,0x83};
  for(unsigned i=0;i<8;i++) {
    installed[i]=(esp_partition_info_t){.magic=0x50aa,.type=(i==4||i==5)?0:1,
       .subtype=subtypes[i],.pos={addresses[i],sizes[i]}};
    installed[i].label[0]='a'+i;
  }
  memcpy(proposed,installed,sizeof(installed));
}
int main(void) {
  setup(); uint32_t address=0;
  ota_migration_plan_t plan={.table=proposed,.image_size=0x470000};
  assert(ota_migration_validate(&plan,&address)==ESP_OK && address==0x620000);
  proposed[4].pos.size=0x500000;proposed[5].pos.offset=0x520000;proposed[5].pos.size=0x700000;
  assert(ota_migration_validate(&plan,&address)==ESP_OK && address==0x520000);
  state_error=ESP_ERR_NOT_FOUND;assert(ota_migration_validate(&plan,&address)==ESP_OK);state_error=0;
  proposed[4].pos.size=0x400000;assert(ota_migration_validate(&plan,&address)==ESP_OK);
  setup();proposed[5].pos.offset=0x420000;assert(ota_migration_validate(&plan,&address)!=ESP_OK);
  setup();proposed[7].pos.size-=4096;assert(ota_migration_validate(&plan,&address)!=ESP_OK);
  setup();proposed[0].pos.offset=0xa000;assert(ota_migration_validate(&plan,&address)!=ESP_OK);
  setup();proposed[3].subtype=0x41;assert(ota_migration_validate(&plan,&address)!=ESP_OK);
  setup();proposed[5].subtype=0x10;assert(ota_migration_validate(&plan,&address)!=ESP_OK);
  setup();proposed[5].pos.size=UINT32_MAX;assert(ota_migration_validate(&plan,&address)!=ESP_OK);
  setup();selected.address=0x620000;assert(ota_migration_validate(&plan,&address)==ESP_ERR_INVALID_STATE);selected=running;
  allocation_failure=true;assert(ota_migration_validate(&plan,&address)==ESP_ERR_NO_MEM);
  assert(live_allocations==0);
  puts("PASS: production layout validator preserves running image, data, journal, boot selection and allocation policy");
}
