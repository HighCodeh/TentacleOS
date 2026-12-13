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

"""Validate the production read-only NFC library wire adapter with NVS fakes."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="highboy-nfc-library-") as directory:
    temp=Path(directory)
    (temp/'highboy_nfc_compat.h').write_text('#pragma once\ntypedef struct hb_nfc_card_data hb_nfc_card_data_t;\n')
    (temp/"led_control.h").write_text("static inline void led_signal_warning(void){}\n")
    (temp/"esp_log.h").write_text('#define ESP_LOGW(tag,...) ((void)(tag))\n')
    (temp/"esp_err.h").write_text('typedef int esp_err_t;\n#define ESP_OK 0\nstatic inline const char *esp_err_to_name(int e){(void)e;return "error";}\n')
    (temp/"esp_rom_crc.h").write_text('#include <stdint.h>\nstatic inline uint16_t esp_rom_crc16_le(uint16_t c,const void *p,unsigned n){(void)p;(void)n;return c;}\n')
    (temp/"nfc_store.h").write_text("""
#include <stddef.h>
#include <stdint.h>
#define NFC_STORE_MAX_ENTRIES 16
#define NFC_STORE_PAYLOAD_MAX 2048
struct nfc_store_info {char name[32]; int protocol; uint8_t uid[10],uid_len,atqa[2],sak;size_t payload_len;};
typedef struct nfc_store_info nfc_store_info_t;
int nfc_store_count_checked(int *count);
int nfc_store_get_info(int index,nfc_store_info_t *out);
""")
    (temp/"test.c").write_text("""
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "host_link_nfc_store.c"
static int count=1,count_error,read_error,reads;
static nfc_store_info_t card={.name="Card",.protocol=6,.uid={1,2,3,4},.uid_len=4,.atqa={4,0},.sak=8,.payload_len=1024};
int nfc_store_count_checked(int *out){*out=count;return count_error;}
int nfc_store_get_info(int index,nfc_store_info_t *out){(void)index;reads++;*out=card;return read_error;}
int main(void){
 uint8_t output[803];memset(output,0xa5,sizeof(output));
 host_rf_request_t r={.command=SPI_ID_NFC_STORE_LIST,.out=output,.capacity=802};
 assert(host_nfc_store_handle(&r)==SPI_STATUS_OK&&r.out_length==52&&reads==1);
 assert(output[0]==1&&output[1]==1&&output[2]==0&&strcmp((char*)output+3,"Card")==0);
 assert(output[35]==6&&output[36]==4&&output[37]==1&&output[40]==4&&output[49]==8&&output[50]==0&&output[51]==4);
 r.capacity=51;assert(host_nfc_store_handle(&r)==SPI_STATUS_INVALID_ARG&&r.out_length==0&&reads==1);r.capacity=802;
 count=16;assert(host_nfc_store_handle(&r)==SPI_STATUS_OK&&r.out_length==802&&output[802]==0xa5);
 count=0;assert(host_nfc_store_handle(&r)==SPI_STATUS_OK&&r.out_length==2);
 count=17;assert(host_nfc_store_handle(&r)==SPI_STATUS_ERROR&&r.out_length==0);
 count=1;count_error=1;assert(host_nfc_store_handle(&r)==SPI_STATUS_ERROR);count_error=0;
 read_error=1;assert(host_nfc_store_handle(&r)==SPI_STATUS_ERROR&&r.out_length==0);read_error=0;
 card.uid_len=11;assert(host_nfc_store_handle(&r)==SPI_STATUS_ERROR);card.uid_len=4;
 memset(card.name,'x',sizeof(card.name));assert(host_nfc_store_handle(&r)==SPI_STATUS_ERROR);
 r.length=1;assert(host_nfc_store_handle(&r)==SPI_STATUS_INVALID_ARG);
 puts("PASS: native NFC list wire bounds, NVS failures, malformed records and no partial-success response");
}
""")
    notice = (ROOT / "firmware_p4/components/Service/host_link/host_link_rf.c").read_text().split("#include")[0]
    for fixture in temp.rglob("*"):
        if fixture.suffix in (".c", ".h"):
            fixture.write_text(notice + fixture.read_text())
    root=ROOT/"firmware_p4/components/Service"
    subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-fsanitize=address,undefined","-fno-sanitize-recover=all",*sum((["-I",str(path)] for path in [temp,root/"host_link",root/"host_link/include",root/"spi_bridge/include"]),[]),str(temp/"test.c"),"-o",str(temp/"test")],check=True)
    subprocess.run([str(temp/"test")],check=True,timeout=20)
