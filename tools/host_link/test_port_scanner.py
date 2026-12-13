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

"""Exercise native scanner adapter ownership, framing and bounded output."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=root/'firmware_p4/components/Service/host_link/host_link_port_scan.c'
notice=source.read_text().split('#include')[0]
fixture=r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "port_scanner.h"
#include "host_link_port_scan.h"
#include "spi_protocol.h"
static port_scanner_snapshot_t snapshot;
static int starts,stops,error;
static res_handle_t web_lease;
static int borrowed_starts;
res_handle_t host_link_web_get_wifi_lease(void){return web_lease;}
esp_err_t port_scanner_start_with_lease(const port_scanner_config_t *config,res_handle_t lease){assert(lease==web_lease&&lease!=RES_HANDLE_NONE);borrowed_starts++;return port_scanner_start(config);}
static esp_err_t port_error;
esp_err_t port_scanner_start(const port_scanner_config_t *config){starts++;assert(config->target_mode==PORT_SCANNER_HOST&&config->protocol_mode==PORT_SCANNER_BOTH&&config->port_mode==PORT_SCANNER_CUSTOM_PORTS);assert(!strcmp(config->target,"1.2.3.4")&&!strcmp(config->ports,"22,53"));if(!port_error)snapshot.is_busy=true;return port_error;}
void port_scanner_stop(void){stops++;}
void port_scanner_get_snapshot(port_scanner_snapshot_t *out){*out=snapshot;}
bool port_scanner_get_result(uint16_t index,port_scan_result_t *out){assert(index<128);memset(out,0xee,sizeof(*out));strcpy(out->ip_str,"1.2.3.4");strcpy(out->banner,"test");out->port=53;out->protocol=1;out->status=1;return true;}
int main(void){
 uint8_t request[]={1,1,2,1,7,5,'1','.','2','.','3','.','4','2','2',',','5','3'},out[400];uint16_t length;
 host_port_scan_stop();assert(stops==0);
 snapshot.is_busy=true;host_port_scan_stop();assert(stops==0&&!host_port_scan_is_active());snapshot.is_busy=false;
 for(unsigned i=0;i<sizeof(request);i++)assert(host_port_scan_handle(SPI_ID_HOST_PORT_SCAN_START,request,i,out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
 uint8_t bad[sizeof(request)];memcpy(bad,request,sizeof(bad));bad[6]=0;assert(host_port_scan_handle(SPI_ID_HOST_PORT_SCAN_START,bad,sizeof(bad),out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG&&starts==0);
 port_error=ESP_ERR_INVALID_STATE;assert(host_port_scan_handle(SPI_ID_HOST_PORT_SCAN_START,request,sizeof(request),out,sizeof(out),&length)==SPI_STATUS_BUSY&&!host_port_scan_is_active());
 port_error=ESP_ERR_NO_MEM;assert(host_port_scan_handle(SPI_ID_HOST_PORT_SCAN_START,request,sizeof(request),out,sizeof(out),&length)==SPI_STATUS_ERROR);
 port_error=0;assert(host_port_scan_handle(SPI_ID_HOST_PORT_SCAN_START,request,sizeof(request),out,sizeof(out),&length)==SPI_STATUS_OK&&host_port_scan_is_active());
 int count=starts;assert(host_port_scan_handle(SPI_ID_HOST_PORT_SCAN_START,request,sizeof(request),out,sizeof(out),&length)==SPI_STATUS_BUSY&&starts==count);
 host_port_scan_stop();assert(stops==1&&host_port_scan_is_active());snapshot.is_busy=false;assert(!host_port_scan_is_active());host_port_scan_stop();assert(stops==1);
 web_lease=7;assert(host_port_scan_handle(SPI_ID_HOST_PORT_SCAN_START,request,sizeof(request),out,sizeof(out),&length)==SPI_STATUS_OK&&borrowed_starts==1);host_port_scan_stop();snapshot.is_busy=false;assert(!host_port_scan_is_active());
 snapshot.state=PORT_SCANNER_CANCELLED;snapshot.stored=128;snapshot.found=7;snapshot.saved=1000;strcpy(snapshot.archive_path,"/sdcard/wifi/port_scans/test.csv");
 assert(host_port_scan_handle(SPI_ID_HOST_PORT_SCAN_STATUS,NULL,0,out,170,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_port_scan_handle(SPI_ID_HOST_PORT_SCAN_STATUS,NULL,0,out,171,&length)==SPI_STATUS_OK&&length==171&&out[1]==PORT_SCANNER_CANCELLED&&out[5]==128);
 uint8_t offset[2]={0};assert(host_port_scan_handle(SPI_ID_HOST_PORT_SCAN_RESULTS,offset,2,out,sizeof(out),&length)==SPI_STATUS_OK&&length==341&&out[4]==4);
 for(unsigned i=5;i<length;i++)assert(out[i]!=0xee);
 offset[0]=127;assert(host_port_scan_handle(SPI_ID_HOST_PORT_SCAN_RESULTS,offset,2,out,sizeof(out),&length)==SPI_STATUS_OK&&out[4]==1&&length==89);
 offset[0]=129;assert(host_port_scan_handle(SPI_ID_HOST_PORT_SCAN_RESULTS,offset,2,out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
 offset[0]=0;assert(host_port_scan_handle(SPI_ID_HOST_PORT_SCAN_RESULTS,offset,2,out,88,&length)==SPI_STATUS_OK&&out[4]==0&&length==5);
 puts("Scanner framing, ownership, pending-stop retention and bounded sanitized records passed");return error;
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory)
 (path/'resource_mgr.h').write_text(notice+'#pragma once\ntypedef unsigned res_handle_t;\n#define RES_HANDLE_NONE 0\n')
 (path/'host_link_web.h').write_text(notice+'#include "resource_mgr.h"\nres_handle_t host_link_web_get_wifi_lease(void);\n')
 (path/'esp_err.h').write_text(notice+'typedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_ERR_INVALID_STATE 1\n#define ESP_ERR_INVALID_ARG 2\n#define ESP_ERR_NO_MEM 3\n')
 (path/'esp_log.h').write_text(notice+'#define ESP_LOGI(tag,...) ((void)(tag))\n#define ESP_LOGW(tag,...) ((void)(tag))\n')
 (path/'spi_protocol.h').write_text(notice+'\n'.join('#define '+name+' '+str(value) for name,value in [('SPI_ID_HOST_PORT_SCAN_START',0x70),('SPI_ID_HOST_PORT_SCAN_STOP',0x71),('SPI_ID_HOST_PORT_SCAN_STATUS',0x72),('SPI_ID_HOST_PORT_SCAN_RESULTS',0x73),('SPI_STATUS_OK',0),('SPI_STATUS_INVALID_ARG',1),('SPI_STATUS_BUSY',2),('SPI_STATUS_ERROR',3),('SPI_STATUS_UNSUPPORTED',4)]))
 (path/'test.c').write_text(notice+fixture)
 includes=[path,root/'firmware_p4/components/Service/host_link/include',root/'firmware_p4/components/Service/port_scanner/include',root/'firmware_p4/components/Applications/wifi/include']
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',*[f'-I{p}' for p in includes],str(source),str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
