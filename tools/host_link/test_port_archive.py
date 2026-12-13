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

"""Verify production archive pagination, PSRAM bounds and cancellation ownership."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=root/'firmware_p4/components/Service/host_link/host_link_port_archive.c'
notice=source.read_text().split('#include')[0]
fixture=r"""
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "port_scanner.h"
#include "host_link_port_archive.h"
#include "spi_protocol.h"
static port_scanner_page_t current;
static bool fail_alloc;
static int requests,cancels,request_error;
void *test_alloc(size_t n,size_t size,unsigned caps){assert(caps==3);return fail_alloc?NULL:calloc(n,size);}
esp_err_t port_scanner_browse(const port_scanner_browse_request_t *request){requests++;assert(request->kind<PORT_SCANNER_BROWSE_COUNT);if(request_error)return request_error;current.is_busy=true;return 0;}
void port_scanner_get_page(port_scanner_page_t *out){*out=current;}
bool port_scanner_is_browsing(void){return current.is_busy;}
void port_scanner_close_page(void){cancels++;}
int main(void){
 uint8_t payload[128]={0},out[1024];uint16_t length;
 current.is_busy=true;host_port_archive_stop();assert(cancels==0&&!host_port_archive_is_active());current.is_busy=false;
 for(unsigned i=0;i<34;i++)assert(host_port_archive_handle(SPI_ID_HOST_PORT_ARCHIVE_BROWSE,payload,i,out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
 assert(requests==0);assert(host_port_archive_handle(SPI_ID_HOST_PORT_ARCHIVE_PAGE,NULL,0,out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
 assert(host_port_archive_handle(SPI_ID_HOST_PORT_ARCHIVE_BROWSE,payload,34,out,sizeof(out),&length)==0&&host_port_archive_is_active());
 assert(host_port_archive_handle(SPI_ID_HOST_PORT_ARCHIVE_BROWSE,payload,34,out,sizeof(out),&length)==SPI_STATUS_BUSY&&requests==1);
 assert(host_port_archive_handle(SPI_ID_HOST_PORT_ARCHIVE_PAGE,NULL,0,out,sizeof(out),&length)==0&&length==26&&out[2]==1&&out[5]==0);
 current.is_busy=false;current.count=1;memset(current.files[0],0xee,48);strcpy(current.files[0],"scan_01020304_01020304.csv");memset(current.labels[0],0xee,48);strcpy(current.labels[0],"1.2.3.4/32");
 assert(host_port_archive_handle(SPI_ID_HOST_PORT_ARCHIVE_PAGE,NULL,0,out,121,&length)==SPI_STATUS_ERROR);
 assert(host_port_archive_handle(SPI_ID_HOST_PORT_ARCHIVE_PAGE,NULL,0,out,122,&length)==0&&length==122&&out[5]==1);for(unsigned i=26;i<length;i++)assert(out[i]!=0xee);
 fail_alloc=true;assert(host_port_archive_handle(SPI_ID_HOST_PORT_ARCHIVE_PAGE,NULL,0,out,sizeof(out),&length)==SPI_STATUS_ERROR);fail_alloc=false;
 payload[0]=1;strcpy((char*)payload+34,"/sdcard/wifi/port_scans/scan_01020304_01020304.csv");unsigned req_len=34+strlen((char*)payload+34);
 assert(host_port_archive_handle(SPI_ID_HOST_PORT_ARCHIVE_BROWSE,payload,req_len,out,sizeof(out),&length)==0);
 current.is_busy=false;strcpy(current.hosts[0].ip,"1.2.3.4");current.hosts[0].first_record=10;current.hosts[0].count=3;
 assert(host_port_archive_handle(SPI_ID_HOST_PORT_ARCHIVE_PAGE,NULL,0,out,sizeof(out),&length)==0&&length==50&&out[42]==10&&out[46]==3);
 payload[0]=2;assert(host_port_archive_handle(SPI_ID_HOST_PORT_ARCHIVE_BROWSE,payload,req_len,out,sizeof(out),&length)==0);
 current.is_busy=false;strcpy(current.results[0].ip_str,"1.2.3.4");current.results[0].port=53;current.results[0].protocol=1;current.results[0].status=1;strcpy(current.results[0].banner,"DNS");
 assert(host_port_archive_handle(SPI_ID_HOST_PORT_ARCHIVE_PAGE,NULL,0,out,sizeof(out),&length)==0&&length==110&&out[42]==53&&out[44]==1&&out[45]==1);
 payload[0]=4;assert(host_port_archive_handle(SPI_ID_HOST_PORT_ARCHIVE_BROWSE,payload,req_len,out,sizeof(out),&length)==0);
 current.is_busy=false;current.error=123;assert(host_port_archive_handle(SPI_ID_HOST_PORT_ARCHIVE_PAGE,NULL,0,out,sizeof(out),&length)==0&&length==26&&out[6]==123);
 current.is_busy=true;assert(host_port_archive_handle(SPI_ID_HOST_PORT_ARCHIVE_CLOSE,NULL,0,out,0,&length)==SPI_STATUS_INVALID_ARG&&cancels==0);
 assert(host_port_archive_handle(SPI_ID_HOST_PORT_ARCHIVE_CLOSE,NULL,0,out,1,&length)==0&&out[0]==1&&cancels==1&&host_port_archive_is_active());
 current.is_busy=false;assert(host_port_archive_handle(SPI_ID_HOST_PORT_ARCHIVE_CLOSE,NULL,0,out,1,&length)==0&&out[0]==0&&!host_port_archive_is_active());
 assert(host_port_archive_handle(SPI_ID_HOST_PORT_ARCHIVE_PAGE,NULL,0,out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
 puts("Archive bounds, zero-padded rows, PSRAM failures and owned cleanup passed");
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory)
 (path/'resource_mgr.h').write_text(notice+'#pragma once\ntypedef unsigned res_handle_t;\n')
 (path/'esp_err.h').write_text(notice+'typedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_ERR_INVALID_STATE 1\n#define ESP_ERR_INVALID_ARG 2\n#define ESP_ERR_NO_MEM 3\n')
 (path/'esp_log.h').write_text(notice+'#define ESP_LOGI(tag,...) ((void)(tag))\n#define ESP_LOGW(tag,...) ((void)(tag))\n#define ESP_LOGE(tag,...) ((void)(tag))\n')
 (path/'spi_protocol.h').write_text(notice+'\n'.join('#define '+name+' '+str(value) for name,value in [('SPI_ID_HOST_PORT_ARCHIVE_BROWSE',0x74),('SPI_ID_HOST_PORT_ARCHIVE_PAGE',0x75),('SPI_ID_HOST_PORT_ARCHIVE_CLOSE',0x76),('SPI_STATUS_OK',0),('SPI_STATUS_INVALID_ARG',1),('SPI_STATUS_BUSY',2),('SPI_STATUS_ERROR',3),('SPI_STATUS_UNSUPPORTED',4)]))
 (path/'esp_heap_caps.h').write_text(notice+'#include <stddef.h>\n#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_8BIT 2\nvoid *test_alloc(size_t,size_t,unsigned);\n#define heap_caps_calloc test_alloc\n')
 (path/'test.c').write_text(notice+fixture)
 includes=[path,root/'firmware_p4/components/Service/host_link/include',root/'firmware_p4/components/Service/port_scanner/include',root/'firmware_p4/components/Applications/wifi/include']
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',*[f'-I{p}' for p in includes],str(source),str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
