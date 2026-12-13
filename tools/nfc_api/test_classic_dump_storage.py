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


"""Check the native dump reader refuses I/O errors and holds SD ownership."""
from pathlib import Path
import subprocess
import tempfile
from test_protocol_ownership import extract
ROOT = Path(__file__).resolve().parents[2]
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
typedef int hb_nfc_err_t;
#define HB_NFC_OK 0
#define HB_NFC_ERR_NOT_FOUND 1
#define HB_NFC_ERR_INTERNAL 2
#define HB_NFC_ERR_PARAM 3
#define ESP_ERR_INVALID_STATE 4
#define NFC_MFC1K_BLOCKS 64
#define NFC_MFC_BLOCK_SIZE 16
static bool allowed=true,leased,open_fail,read_error,close_error;
static unsigned opens,releases;
static size_t count=64;
static int extra=EOF;
static bool vfs_sdcard_try_acquire(void){if(!allowed)return false;assert(!leased);leased=true;return true;}
static void vfs_sdcard_release(void){assert(leased);leased=false;releases++;}
static FILE *mock_open(const char *path,const char *mode){(void)path;(void)mode;assert(leased);opens++;return open_fail?NULL:(FILE *)(uintptr_t)1;}
static size_t mock_read(void *data,size_t size,size_t n,FILE *f){(void)data;(void)f;assert(leased&&size==16&&n==64);return count;}
static int mock_get(FILE *f){(void)f;assert(leased);return extra;}
static int mock_error(FILE *f){(void)f;assert(leased);return read_error;}
static int mock_close(FILE *f){(void)f;assert(leased);return close_error?-1:0;}
#define fopen mock_open
#define fread mock_read
#define fgetc mock_get
#define ferror mock_error
#define fclose mock_close
/* PRODUCTION */
int main(void){
 uint8_t blocks[64][16];
 allowed=false;assert(load_dump("dump.bin",blocks)==ESP_ERR_INVALID_STATE&&opens==0&&releases==0);
 allowed=true;open_fail=true;assert(load_dump("dump.bin",blocks)==HB_NFC_ERR_NOT_FOUND&&!leased&&releases==1);
 open_fail=false;assert(load_dump("dump.bin",blocks)==0&&!leased);
 count=63;assert(load_dump("dump.bin",blocks)==HB_NFC_ERR_PARAM&&!leased);count=64;
 extra=0;assert(load_dump("dump.bin",blocks)==HB_NFC_ERR_PARAM&&!leased);extra=EOF;
 read_error=true;assert(load_dump("dump.bin",blocks)==HB_NFC_ERR_INTERNAL&&!leased);read_error=false;
 close_error=true;assert(load_dump("dump.bin",blocks)==HB_NFC_ERR_INTERNAL&&!leased);
 return 0;
}
"""
def main():
    source=(ROOT/'firmware_p4/components/Applications/nfc/nfc_mfc_write.c').read_text()
    code=fixture.replace('/* PRODUCTION */',extract(source,'static hb_nfc_err_t load_dump('))
    with tempfile.TemporaryDirectory(prefix='classic-storage-') as directory:
        root=Path(directory);(root/'test.c').write_text(code)
        subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(root/'test.c'),'-o',str(root/'test')],check=True)
        subprocess.run([str(root/'test')],check=True,timeout=10)
    print('Classic dump SD lease, size and I/O failure checks passed')
if __name__=='__main__':main()
