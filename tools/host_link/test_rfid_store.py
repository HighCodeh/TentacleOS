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

"""Validate the production RFID session table and concurrent ownership."""
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SERVICE = ROOT / 'firmware_p4/components/Service/rfid_store'
HARNESS = r"""
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include "rfid_store.h"
#include "host_link_rfid_store.h"
#include "spi_protocol.h"
static rfid_store_card_t sample(void) {
  rfid_store_card_t card={.id=999};
  strcpy(card.name,"Tag"); strcpy(card.proto,"EM4100");
  strcpy(card.uid,"00 00 01 02 03"); strcpy(card.bits,"64-bit | parity OK");
  return card;
}
static void *writer(void *unused) {
  (void)unused;
  rfid_store_card_t card=sample();
  for(unsigned i=0;i<1000;i++) {
    uint32_t id;
    int result=rfid_store_add(&card,&id);
    if(result==ESP_OK)assert(rfid_store_delete(id)==ESP_OK);
    else assert(result==ESP_ERR_NO_MEM);
  }
  return NULL;
}
int main(void) {
  rfid_store_card_t card=sample(), rows[RFID_STORE_CAPACITY]; uint32_t count=99,id=0;
  assert(rfid_store_snapshot(rows,RFID_STORE_CAPACITY,&count)==ESP_OK && count==0);
  assert(rfid_store_add(NULL,&id)==ESP_ERR_INVALID_ARG);
  assert(rfid_store_add(&card,NULL)==ESP_ERR_INVALID_ARG);
  memset(card.name,'x',sizeof(card.name));
  assert(rfid_store_add(&card,&id)==ESP_ERR_INVALID_ARG && id==0);
  card=sample();card.proto[0]=0;
  assert(rfid_store_add(&card,&id)==ESP_ERR_INVALID_ARG);
  card=sample();memset(card.name+4,'x',sizeof(card.name)-4);
  assert(rfid_store_add(&card,&id)==ESP_OK && id==1);
  count=99;memset(rows,0x7f,sizeof(rows));
  assert(rfid_store_snapshot(rows,0,&count)==ESP_ERR_INVALID_SIZE && count==99);
  assert(((unsigned char*)rows)[0]==0x7f);
  assert(rfid_store_snapshot(rows,RFID_STORE_CAPACITY,&count)==ESP_OK && count==1);
  for(unsigned i=4;i<sizeof(rows[0].name);i++)assert(rows[0].name[i]==0);
  for(unsigned i=1;i<RFID_STORE_CAPACITY;i++)assert(rfid_store_add(&card,&id)==ESP_OK);
  id=999;assert(rfid_store_add(&card,&id)==ESP_ERR_NO_MEM && id==999);
  assert(rfid_store_delete(1)==ESP_OK);
  assert(rfid_store_delete(1)==ESP_ERR_NOT_FOUND);
  assert(rfid_store_add(&card,&id)==ESP_OK && id==17);
  assert(rfid_store_snapshot(rows,RFID_STORE_CAPACITY,&count)==ESP_OK && count==16);
  assert(rows[0].id==2 && rows[15].id==17);
  for(unsigned i=0;i<count;i++)assert(rfid_store_delete(rows[i].id)==ESP_OK);
  uint8_t wire[1537], payload[92]={0};
  memcpy(payload,"Remote",7);memcpy(payload+24,"EM4100",7);
  memcpy(payload+40,"0000010203",11);memcpy(payload+64,"64-bit",7);
  host_rf_request_t request={.command=SPI_ID_RFID_STORE_ADD,.payload=payload,.length=92,.out=wire,.capacity=sizeof(wire)};
  assert(host_rfid_store_handle(&request)==SPI_STATUS_OK && request.out_length==4);
  uint8_t remove[4];memcpy(remove,wire,4);
  request.command=SPI_ID_RFID_STORE_LIST;request.length=0;
  assert(host_rfid_store_handle(&request)==SPI_STATUS_OK && request.out_length==97 && wire[0]==1);
  assert(memcmp(wire+1,remove,4)==0 && strcmp((char*)wire+5,"Remote")==0);
  request.capacity=96;assert(host_rfid_store_handle(&request)==SPI_STATUS_INVALID_ARG && request.out_length==0);
  request.capacity=sizeof(wire);request.command=SPI_ID_RFID_STORE_DELETE;request.payload=remove;request.length=4;
  assert(host_rfid_store_handle(&request)==SPI_STATUS_OK && request.out_length==0);
  assert(host_rfid_store_handle(&request)==SPI_STATUS_ERROR);
  request.command=SPI_ID_RFID_STORE_ADD;request.payload=payload;request.length=91;
  assert(host_rfid_store_handle(&request)==SPI_STATUS_INVALID_ARG);
  request.length=92;memset(payload,'x',24);
  assert(host_rfid_store_handle(&request)==SPI_STATUS_INVALID_ARG);
  pthread_t threads[4];
  for(unsigned i=0;i<4;i++)assert(pthread_create(&threads[i],NULL,writer,NULL)==0);
  for(unsigned iteration=0;iteration<1000;iteration++) {
    assert(rfid_store_snapshot(rows,RFID_STORE_CAPACITY,&count)==ESP_OK && count<=16);
    for(unsigned i=0;i<count;i++) {
      assert(rows[i].id>17 && strcmp(rows[i].name,"Tag")==0);
      for(unsigned j=0;j<i;j++)assert(rows[i].id!=rows[j].id);
    }
  }
  for(unsigned i=0;i<4;i++)pthread_join(threads[i],NULL);
  assert(rfid_store_snapshot(rows,RFID_STORE_CAPACITY,&count)==ESP_OK && count==0);
  puts("RFID session bounds, stable IDs and concurrent snapshots passed");
}
"""
with tempfile.TemporaryDirectory() as directory:
    path=Path(directory);(path/'freertos').mkdir()
    (path/'highboy_nfc_compat.h').write_text('#pragma once\ntypedef struct hb_nfc_card_data hb_nfc_card_data_t;\n')
    (path/'esp_err.h').write_text('#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_ERR_INVALID_ARG 1\n#define ESP_ERR_INVALID_SIZE 2\n#define ESP_ERR_NO_MEM 3\n#define ESP_ERR_NOT_FOUND 4\n')
    (path/'esp_attr.h').write_text('#define EXT_RAM_BSS_ATTR\n')
    (path/'esp_log.h').write_text('#define ESP_LOGI(tag, ...) ((void)(tag))\n#define ESP_LOGW(tag, ...) ((void)(tag))\n')
    (path/'led_control.h').write_text('static void led_signal_info(void) {}\nstatic void led_signal_warning(void) {}\n')
    (path/'spi_protocol.h').write_text('#define SPI_ID_RFID_STORE_LIST 0x1310\n#define SPI_ID_RFID_STORE_ADD 0x1311\n#define SPI_ID_RFID_STORE_DELETE 0x1312\n#define SPI_STATUS_OK 0\n#define SPI_STATUS_INVALID_ARG 4\n#define SPI_STATUS_ERROR 2\n#define SPI_STATUS_UNSUPPORTED 3\n')
    (path/'freertos/FreeRTOS.h').write_text('#include <pthread.h>\ntypedef pthread_mutex_t portMUX_TYPE;\n#define portMUX_INITIALIZER_UNLOCKED PTHREAD_MUTEX_INITIALIZER\n#define portENTER_CRITICAL(lock) pthread_mutex_lock(lock)\n#define portEXIT_CRITICAL(lock) pthread_mutex_unlock(lock)\n')
    (path/'test.c').write_text(HARNESS)
    notice = (ROOT / "firmware_p4/components/Service/host_link/host_link_rf.c").read_text().split("#include")[0]
    for fixture in path.rglob("*"):
        if fixture.suffix in (".c", ".h"):
            fixture.write_text(notice + fixture.read_text())
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-pthread','-I',str(path),'-I',str(SERVICE/'include'),'-I',str(ROOT/'firmware_p4/components/Service/host_link/include'),str(SERVICE/'rfid_store.c'),str(ROOT/'firmware_p4/components/Service/host_link/host_link_rfid_store.c'),str(path/'test.c'),'-o',str(path/'test')],check=True,timeout=60)
    subprocess.run([str(path/'test')],check=True,timeout=60)
