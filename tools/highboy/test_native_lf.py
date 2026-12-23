#!/usr/bin/env python3
# Copyright (c) 2025 HIGH CODE LLC
#
# TentacleOS is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# TentacleOS is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

"""Native production EM4100 reader with explicit sampling and allocator fakes."""
import os
from pathlib import Path
import re
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
SERVICE=ROOT/"firmware_p4/components/Service/rfid"
fixture=r"""
#include <assert.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "lf_rfid.h"
#include "rfid_reader.h"
#include "rfid_em4100.h"
static unsigned allocations, releases, samples_called;
static int sample_error;
static bool fail_alloc, bad_count;
static uint8_t input[1024];
void *heap_caps_malloc(size_t size, unsigned caps) {
  assert(size==4096 && caps==3);
  if(fail_alloc)return NULL;
  allocations++;return malloc(size);
}
void test_free(void *p) {if(p) releases++;free(p);}
esp_err_t lf_rfid_sample_read(uint32_t ms,uint8_t *samples,size_t capacity,size_t *count) {
  assert(ms>=40 && ms<=1000 && capacity==4096);
  samples_called++;
  if(sample_error)return sample_error;
  memcpy(samples,input,sizeof(input));*count=bad_count ? 4097 : sizeof(input);return ESP_OK;
}
static void vector(bool inverted) {
  uint8_t bytes[5]={0x58,0,0x85,0x64,2};uint8_t bits[64]={0};
  memset(input,0,sizeof(input));
  for(unsigned i=0;i<9;i++)bits[i]=1;
  for(unsigned row=0;row<10;row++) {
    unsigned value=(bytes[row/2]>>((row%2)?0:4))&15;
    for(unsigned col=0;col<4;col++) {
      bits[9+row*5+col]=(value>>(3-col))&1;
      bits[9+row*5+4]^=bits[9+row*5+col];
      bits[59+col]^=bits[9+row*5+col];
    }
  }
  for(unsigned i=0;i<64;i++)for(unsigned j=0;j<8;j++)
    input[17+i*8+j]=(j<4 ? !bits[i] : bits[i]) ^ inverted;
}
int main(void) {
  rfid_em4100_record_t record;
  assert(!rfid_em4100_decode_samples(NULL,0,&record));
  assert(!rfid_em4100_decode_samples(input,512,NULL));
  assert(!rfid_em4100_decode_samples(input,511,&record));
  assert(!rfid_em4100_decode_samples(input,SIZE_MAX,&record));
  assert(!rfid_em4100_decode_samples(input,sizeof(input),&record));
  for(unsigned polarity=0;polarity<2;polarity++) {
    vector(polarity);
    assert(rfid_em4100_decode_samples(input,sizeof(input),&record));
    assert(record.id==UINT64_C(0x5800856402) && record.samples_used==512);
    assert(record.inverted==(bool)polarity);
  }
  for(unsigned bit=0;bit<64;bit++) {
    vector(false);
    for(unsigned i=0;i<8;i++)input[17+bit*8+i]^=1;
    assert(!rfid_em4100_decode_samples(input,sizeof(input),&record));
  }
  vector(false);
  for(unsigned offset=0;offset<64;offset++) {
    uint8_t shifted[4096]={0};
    memcpy(shifted+offset,input+17,512);
    assert(rfid_em4100_decode_samples(shifted,sizeof(shifted),&record));
    assert(record.id==UINT64_C(0x5800856402));
  }
  // Exact frame: each half-bit must have a strict majority.
  vector(false);
  assert(rfid_em4100_decode_samples(input+17,512,&record));
  input[17+11*8]^=1;input[17+11*8+1]^=1;
  assert(!rfid_em4100_decode_samples(input+17,512,&record));
  rfid_em4100_record_t result;
  assert(rfid_reader_read_em4100(39,&result)==ESP_ERR_INVALID_ARG);
  assert(rfid_reader_read_em4100(1001,&result)==ESP_ERR_INVALID_ARG);
  assert(rfid_reader_read_em4100(500,NULL)==ESP_ERR_INVALID_ARG);
  assert(!samples_called && !allocations);
  fail_alloc=true;
  assert(rfid_reader_read_em4100(500,&result)==ESP_ERR_NO_MEM && !samples_called);
  fail_alloc=false;sample_error=ESP_ERR_INVALID_STATE;
  assert(rfid_reader_read_em4100(500,&result)==ESP_ERR_INVALID_STATE);
  sample_error=0;vector(false);
  assert(rfid_reader_read_em4100(500,&result)==ESP_OK && result.id==UINT64_C(0x5800856402));
  memset(input,0,sizeof(input));
  assert(rfid_reader_read_em4100(500,&result)==ESP_ERR_NOT_FOUND);
  assert(result.id==0 && result.samples_used==0);
  bad_count=true;
  assert(rfid_reader_read_em4100(500,&result)==ESP_ERR_INVALID_SIZE);
  bad_count=false;vector(false);
  for(unsigned i=0;i<32;i++) {
    assert(rfid_reader_read_em4100(i%2 ? 40 : 1000,&result)==ESP_OK);
  }
  assert(allocations==releases);
}
"""

sampling_fixture=r"""
#include <assert.h>
#include <string.h>
#include "lf_rfid.h"
#define RF_FRONTEND_LF_125KHZ 1
#define GPIO_RFID_LF_DATA_PIN 16
#define LF_US_PER_MS 1000U
#define LF_SETTLE_MS 5U
#define pdMS_TO_TICKS(ms) (ms)
static bool s_initialized, s_field_on, can_access;
static unsigned reads, delays;
static int64_t now;
static bool rf_frontend_can_access(int mode) { assert(mode==1);return can_access; }
static void vTaskDelay(unsigned ms) {assert(ms==5);delays++;now+=ms*1000;}
static int64_t esp_timer_get_time(void) {return now;}
static void esp_rom_delay_us(uint32_t us) {assert(us==64);now+=us;}
static int gpio_get_level(int pin) {assert(pin==16);return (++reads)&1;}
/* SAMPLE_FUNCTION */
int main(void) {
  uint8_t data[4098];size_t count=123;
  memset(data,0xA5,sizeof(data));
  assert(lf_rfid_sample_read(500,NULL,4096,&count)==ESP_ERR_INVALID_ARG);
  assert(lf_rfid_sample_read(500,data,4096,NULL)==ESP_ERR_INVALID_ARG);
  assert(lf_rfid_sample_read(39,data,4096,&count)==ESP_ERR_INVALID_ARG);
  assert(lf_rfid_sample_read(1001,data,4096,&count)==ESP_ERR_INVALID_ARG);
  can_access=true;
  assert(lf_rfid_sample_read(500,data,4096,&count)==ESP_ERR_INVALID_STATE && count==0);
  s_initialized=true;
  assert(lf_rfid_sample_read(500,data,4096,&count)==ESP_ERR_INVALID_STATE);
  s_field_on=true;can_access=false;
  assert(lf_rfid_sample_read(500,data,4096,&count)==ESP_ERR_INVALID_STATE);
  can_access=true;
  assert(lf_rfid_sample_read(40,data,624,&count)==ESP_ERR_INVALID_SIZE);
  assert(lf_rfid_sample_read(1000,data,4095,&count)==ESP_ERR_INVALID_SIZE);
  assert(!reads && !delays && data[0]==0xA5);
  assert(lf_rfid_sample_read(40,data+1,625,&count)==ESP_OK && count==625);
  assert(reads==625 && delays==1 && now==45000);
  assert(data[0]==0xA5 && data[626]==0xA5);
  for(size_t i=0;i<count;i++)assert(data[i+1]==((i+1)&1));
  assert(lf_rfid_sample_read(1000,data+1,4096,&count)==ESP_OK && count==4096);
  assert(reads==625+4096 && delays==2);
  assert(data[0]==0xA5 && data[4097]==0xA5);
}
"""

with tempfile.TemporaryDirectory(prefix="native-lf-") as directory:
    tmp=Path(directory)
    (tmp/"esp_err.h").write_text("typedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_ERR_INVALID_ARG 1\n#define ESP_ERR_NO_MEM 2\n#define ESP_ERR_INVALID_STATE 3\n#define ESP_ERR_NOT_FOUND 4\n#define ESP_ERR_INVALID_SIZE 5\n")
    (tmp/"esp_log.h").write_text("#define ESP_LOGE(tag,...) ((void)(tag))\n#define ESP_LOGD(tag,...) ((void)(tag))\n")
    (tmp/"esp_heap_caps.h").write_text("#include <stddef.h>\n#define MALLOC_CAP_SPIRAM 1U\n#define MALLOC_CAP_8BIT 2U\nvoid *heap_caps_malloc(size_t,unsigned);\nvoid test_free(void *);\n")
    (tmp/"test.c").write_text(fixture)
    license_c=(SERVICE/"rfid_reader.c").read_text().split("#include",1)[0]
    for generated in tmp.iterdir():
        generated.write_text(license_c+generated.read_text())
    compiler=os.environ.get("CC","cc")
    flags=["-std=c11","-Wall","-Wextra","-Werror","-fsanitize=address,undefined","-fno-sanitize-recover=all","-I",str(tmp),"-I",str(SERVICE/"include"),"-I",str(ROOT/"firmware_p4/components/Drivers/lf_rfid/include")]
    subprocess.run([compiler,*flags,"-Dfree=test_free","-c",str(SERVICE/"rfid_reader.c"),"-o",str(tmp/"reader.o")],check=True,timeout=60)
    subprocess.run([compiler,*flags,str(tmp/"test.c"),str(SERVICE/"rfid_em4100.c"),str(tmp/"reader.o"),"-o",str(tmp/"test")],check=True,timeout=60)
    subprocess.run([str(tmp/"test")],check=True,timeout=60)
    driver=(ROOT/"firmware_p4/components/Drivers/lf_rfid/lf_rfid.c").read_text()
    start=re.search(r"\besp_err_t\s+lf_rfid_sample_read\(",driver).start()
    end=driver.index("esp_err_t lf_rfid_self_test(",start)
    (tmp/"sampling.c").write_text(license_c+sampling_fixture.replace("/* SAMPLE_FUNCTION */",driver[start:end]))
    subprocess.run([compiler,*flags,str(tmp/"sampling.c"),"-o",str(tmp/"sampling")],check=True,timeout=60)
    subprocess.run([str(tmp/"sampling")],check=True,timeout=60)
print("PASS: native EM4100 frame, polarity, every single-bit corruption, bounds, PSRAM failure, sampling error and release; actual sampler ownership, bounds and canaries")
