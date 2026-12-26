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

"""Exercise production file pagination, sandbox and checked-close failures."""
import subprocess
import tempfile
from pathlib import Path
ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "firmware_p4/components/Service/host_link/host_link_files.c").read_text()
source = source.replace('#include "host_link_files.h"', '#include <stdbool.h>\n#include <stdint.h>')
source = source.replace('#include "esp_log.h"', '#define ESP_LOGW(...) ((void)TAG)')
source = source.replace('#include "spi_protocol.h"', "")
# Only unrelated roots here. The RFID file and volume suites use the real path codec.
source = source.replace('#include "rfid_file.h"', """
#define rfid_file_relative_path(path, archive) NULL
#define rfid_file_path_to_vfs(path, cap) ESP_OK
#define rfid_file_from_vfs(entry, out, cap) ESP_OK
#define ESP_OK 0
""")
source = source.replace('#include "led_control.h"', '#define led_signal_warning() ((void)0)')
fixture = r"""
#include <assert.h>
#include <stdlib.h>
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define SPI_STATUS_INVALID_ARG 2
#define SPI_STATUS_UNSUPPORTED 3
#define SPI_ID_FILE_LIST 0x40
#define SPI_ID_FILE_STAT 0x41
#define SPI_ID_FILE_READ 0x42
#define SPI_ID_FILE_WRITE 0x43
#define SPI_ID_FILE_DELETE 0x44
#define SPI_ID_FILE_MKDIR 0x45
static bool fail_close;
static int stat_error;
static int checked_stat(const char *path, struct stat *value) {
  if (stat_error) {
    errno = stat_error;
    return -1;
  }
  return stat(path, value);
}
#define stat(path, value) checked_stat(path, value)
static int checked_close(FILE *file) {
  int result=fclose(file);
  return fail_close ? EOF : result;
}
#define fclose checked_close
"""
test = r"""
int main(int argc, char **argv) {
  assert(argc==2);
  char path[256];uint8_t out[4096];uint16_t length;
  assert(!path_ok((uint8_t*)"/sdcardevil/a",13,path,sizeof(path)));
  assert(!path_ok((uint8_t*)"/sdcard/a\0b",11,path,sizeof(path)));
  assert(path_ok((uint8_t*)"/sdcard/a",9,path,sizeof(path)));
  assert(do_list(argv[1],0,false,out,8,&length)==SPI_STATUS_OK);
  assert(rd_u16(out)==0);
  assert(do_list(argv[1],0,false,out,sizeof(out),&length)==SPI_STATUS_OK);
  assert(rd_u16(out)==3);
  assert(do_list(argv[1],2,false,out,sizeof(out),&length)==SPI_STATUS_OK);
  assert(rd_u16(out)==1);
  assert(do_list(argv[1],3,false,out,sizeof(out),&length)==SPI_STATUS_OK);
  assert(rd_u16(out)==0);
  assert(do_list(argv[1],0,true,out,8,&length)==SPI_STATUS_INVALID_ARG);
  assert(do_list(argv[1],0,true,out,sizeof(out),&length)==SPI_STATUS_OK);
  assert(out[0]==0 && rd_u16(out+1)==3);
  uint16_t one_entry_cap=3+6+out[8];
  assert(do_list(argv[1],0,true,out,one_entry_cap,&length)==SPI_STATUS_OK);
  assert(out[0]==1 && rd_u16(out+1)==1 && length==one_entry_cap);
  assert(do_list(argv[1],2,true,out,sizeof(out),&length)==SPI_STATUS_OK);
  assert(out[0]==0 && rd_u16(out+1)==1);
  assert(do_list(argv[1],3,true,out,sizeof(out),&length)==SPI_STATUS_OK);
  assert(out[0]==0 && rd_u16(out+1)==0 && length==3);
  uint8_t page_request[512]={1,2,0,0,0};
  size_t directory_length=strlen(argv[1]);
  memcpy(page_request+5,argv[1],directory_length);
  assert(host_files_handle(SPI_ID_FILE_LIST,page_request,5+directory_length,out,sizeof(out),&length)==SPI_STATUS_OK);
  assert(out[0]==0 && rd_u16(out+1)==1);
  page_request[0]=0;
  assert(host_files_handle(SPI_ID_FILE_LIST,page_request,5+directory_length,out,sizeof(out),&length)==SPI_STATUS_OK);
  assert(rd_u16(out)==1);
  page_request[0]=1;
  assert(host_files_handle(SPI_ID_FILE_LIST,page_request,5,out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
  assert(host_files_handle(SPI_ID_FILE_STAT,(uint8_t*)"/sdcard/a",9,out,1,&length)==SPI_STATUS_INVALID_ARG);
  assert(do_stat(argv[1],out,&length)==SPI_STATUS_OK);
  assert(length==6 && out[0]==1 && out[1]==1);
  snprintf(path,sizeof(path),"%s/alpha",argv[1]);
  assert(host_files_handle(SPI_ID_FILE_STAT,(uint8_t*)path,strlen(path),out,sizeof(out),&length)==SPI_STATUS_OK);
  assert(length==6 && out[0]==1 && out[1]==0 && rd_u32(out+2)==4);
  snprintf(path,sizeof(path),"%s/missing",argv[1]);
  assert(do_stat(path,out,&length)==SPI_STATUS_OK);
  assert(length==6 && out[0]==0 && out[1]==0 && rd_u32(out+2)==0);
  const int failures[]={EIO,EACCES,ENOMEM,ENOTDIR};
  for(size_t i=0;i<sizeof(failures)/sizeof(failures[0]);i++) {
    stat_error=failures[i];length=123;
    assert(host_files_handle(SPI_ID_FILE_STAT,(uint8_t*)path,strlen(path),out,sizeof(out),&length)==SPI_STATUS_ERROR);
    assert(length==0);
  }
  stat_error=0;
  assert(do_stat(argv[1],out,&length)==SPI_STATUS_OK && out[0]==1);
  uint8_t request[512]={0};
  snprintf(path,sizeof(path),"%s/output",argv[1]);
  size_t path_length=strlen(path);request[4]=1;request[5]=(uint8_t)path_length;
  request[6]=(uint8_t)(path_length>>8);memcpy(request+7,path,path_length);
  memcpy(request+7+path_length,"data",4);
  fail_close=true;
  assert(do_write(request,7+path_length+4,out,&length)==SPI_STATUS_ERROR);
  fail_close=false;
  assert(do_write(request,7+path_length+4,out,&length)==SPI_STATUS_OK);
  assert(rd_u32(out)==4);
  puts("File pagination, sandbox, stat errors and close-failure checks passed");
}
"""
# Keep the actual POSIX calls but replace only the allowed root for temporary tests.
with tempfile.TemporaryDirectory() as directory:
    root=Path(directory)
    for name in ('alpha','beta','gamma'):(root/name).write_bytes(b'data')
    includes, body = source.split('static const char *TAG',1)
    body=body.replace('{"/assets", "/littlefs", "/sdcard"}', '{"/assets", "/littlefs", "/sdcard", "'+str(root)+'"}')
    code=includes+fixture+'static const char *TAG'+body+test
    (root/'test.c').write_text(code)
    # Source and executable are outside the enumerated directory.
    entries=root/'entries';entries.mkdir()
    for name in ('alpha','beta','gamma'):(entries/name).write_bytes(b'data')
    subprocess.run(['cc','-std=c11','-D_DARWIN_C_SOURCE','-D_DEFAULT_SOURCE','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined',str(root/'test.c'),'-o',str(root/'test')],check=True)
    subprocess.run([str(root/'test'),str(entries)],check=True)
