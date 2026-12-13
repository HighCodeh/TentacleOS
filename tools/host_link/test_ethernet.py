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

"""Run the production HostLink Ethernet handler with lifecycle failures."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "firmware_p4/components/Service/host_link/host_link_ethernet.c").read_text()
source = "\n".join(line for line in source.splitlines() if not line.startswith("#include"))
fixture = r"""
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdatomic.h>
#include <string.h>
#include <assert.h>
typedef int esp_err_t;
#define ESP_OK 0
#define SPI_STATUS_OK 0
#define SPI_STATUS_INVALID_ARG 1
#define SPI_STATUS_BUSY 2
#define SPI_STATUS_NOT_FOUND 3
#define SPI_ID_HOST_ETHERNET_START 0x80
#define SPI_ID_HOST_ETHERNET_STATUS 0x81
#define SPI_ID_HOST_ETHERNET_STOP 0x82
#define COMPANION_TRANSPORT_WEB 1
#define COMPANION_SESSION_CONNECTED 3
#define ETHERNET_SHARE_POWER_DETAIL_SIZE 128
#define ESP_LOGW(...) ((void)TAG)
#define ESP_LOGI(...) ((void)TAG)
typedef struct {bool is_exclusive;int transport,state;} companion_session_snapshot_t;
typedef struct {int state,stage,error;uint32_t ip,received,transmitted;
 char ssid[33],power_detail[128];} ethernet_share_snapshot_t;
static companion_session_snapshot_t session={true,1,3};
static ethernet_share_snapshot_t snapshot;
static bool running, idle=true;
static int starts,stops,start_error;
static void companion_session_get(companion_session_snapshot_t *out){*out=session;}
static bool host_link_peripherals_are_idle(void){return idle;}
static bool ethernet_share_is_running(void){return running;}
static void ethernet_share_stop(void){stops++;}
static int ethernet_share_start_companion(void){starts++;if(!start_error)running=true;return start_error;}
static void ethernet_share_get(ethernet_share_snapshot_t *out){*out=snapshot;}
static void led_signal_warning(void){}
static void led_signal_info(void){}
"""
test=r"""
int main(void){
 uint8_t out[256];uint16_t length=99;uint32_t ticket=0;
 assert(host_ethernet_handle(0x80,NULL,0,out,3,&length)==1&&starts==0&&length==0);
 session.transport=0;
 assert(host_ethernet_handle(0x80,NULL,0,out,sizeof(out),&length)==2&&starts==0);
 session.transport=1;session.is_exclusive=false;
 assert(host_ethernet_handle(0x80,NULL,0,out,sizeof(out),&length)==2&&starts==0);
 session.is_exclusive=true;session.state=2;
 assert(host_ethernet_handle(0x80,NULL,0,out,sizeof(out),&length)==2&&starts==0);
 session.state=3;idle=false;
 assert(host_ethernet_handle(0x80,NULL,0,out,sizeof(out),&length)==2&&starts==0);
 idle=true;start_error=9;
 assert(host_ethernet_handle(0x80,NULL,0,out,sizeof(out),&length)==2&&!host_ethernet_is_active());
 host_ethernet_stop();assert(stops==0);
 start_error=0;
 assert(host_ethernet_handle(0x80,NULL,0,out,sizeof(out),&length)==0&&length==4);
 memcpy(&ticket,out,4);assert(ticket&&host_ethernet_is_active());
 int before=starts;
 assert(host_ethernet_handle(0x80,NULL,0,out,sizeof(out),&length)==2&&starts==before);
 snapshot.error=9;strcpy(snapshot.ssid,"Existing AP");
 assert(host_ethernet_handle(0x81,(uint8_t*)&ticket,4,out,184,&length)==1);
 assert(host_ethernet_handle(0x81,(uint8_t*)&ticket,4,out,sizeof(out),&length)==0&&length==185);
 host_ethernet_status_t status;memcpy(&status,out,sizeof(status));
 assert(status.ticket==ticket&&status.error==9&&status.running==1);
 assert(strcmp(status.ssid,"Existing AP")==0);
 uint32_t wrong=ticket+1;
 assert(host_ethernet_handle(0x82,(uint8_t*)&wrong,4,out,sizeof(out),&length)==3&&stops==0);
 host_ethernet_stop();assert(stops==1&&host_ethernet_is_active());
 host_ethernet_tick();assert(host_ethernet_is_active());
 running=false;host_ethernet_tick();assert(!host_ethernet_is_active());
 host_ethernet_stop();assert(stops==1);
 assert(host_ethernet_handle(0x80,NULL,0,out,sizeof(out),&length)==0);
 assert(host_ethernet_handle(0x81,(uint8_t*)&ticket,4,out,sizeof(out),&length)==3);
 return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
    root=Path(directory)
    (root/"test.c").write_text(fixture+source+test)
    subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror",
                    "-fsanitize=address,undefined",str(root/"test.c"),"-o",str(root/"test")],check=True)
    subprocess.run([str(root/"test")],check=True)
print("Host Ethernet admission, tickets, snapshot and retained teardown passed")
