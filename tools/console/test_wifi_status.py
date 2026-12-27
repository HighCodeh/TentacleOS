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

"""Exercise production UART Wi-Fi status handlers with bounded SPI replies."""
from pathlib import Path
import os
import shlex
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/nfc_api"))
from test_emu_tx import extract

COMMANDS = ROOT / "firmware_p4/components/Service/console/commands"
wifi = (COMMANDS / "cmd_wifi.c").read_text()
system = (COMMANDS / "cmd_system.c").read_text()
notice = wifi.split("#include", 1)[0]
production = "\n".join((
    extract(wifi, "static int subcmd_status("),
    extract(system, "static void print_interface_info("),
    extract(system, "static int cmd_ip("),
))

HARNESS = r'''
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spi_protocol.h"
typedef int esp_err_t;
#define ESP_OK 0
#define WIFI_MAC_BYTES 6
static char output[8192];
static size_t used;
static int errors[2], lengths[2], requests[2];
static bool wrong_interface;
static uint8_t macs[2][6] = {{0x44,0xbd,0x8d,0xbf,0xce,0x48},
                            {0x44,0xbd,0x8d,0xbf,0xce,0x49}};
static int capture(const char *format, ...) {
  va_list args; va_start(args,format);
  int n=vsnprintf(output+used,sizeof(output)-used,format,args);
  va_end(args); assert(n>=0 && (size_t)n<sizeof(output)-used); used+=(size_t)n;
  return n;
}
static bool wifi_service_is_active(void){return true;}
static const char *wifi_service_get_connected_ssid(void){return NULL;}
static bool beacon_spam_is_running(void){return false;}
static bool wifi_deauther_is_running(void){return false;}
static unsigned long wifi_sniffer_get_packet_count(void){return 0;}
static unsigned long deauther_detector_get_count(void){return 0;}
// The bridge strips the status byte; these are the actual protocol payloads.
static int spi_bridge_send_command(spi_id_t id,const uint8_t *payload,uint8_t len,
                                   spi_header_t *header,uint8_t *out,size_t capacity,
                                   uint32_t timeout) {
  assert(payload && len==1 && payload[0]<=1 && header && capacity>=19 && timeout);
  unsigned iface=payload[0]; ++requests[iface];
  memset(out,0xa5,capacity); header->length=(uint8_t)lengths[iface];
  if(id==SPI_ID_WIFI_GET_MAC)memcpy(out,macs[iface],sizeof(macs[iface]));
  else {
    assert(id==SPI_ID_WIFI_GET_IP_INFO);
    spi_wifi_ip_info_t info={.interface=wrong_interface ? (iface^1) : iface,
      .ip=0x010000ac,.netmask=0x00ffffff,.gw=0x010000ac};
    memcpy(info.mac,macs[iface],sizeof(info.mac)); memcpy(out,&info,sizeof(info));
  }
  return errors[iface];
}
#define printf capture
/* PRODUCTION */
#undef printf
static void reset(int length) {
  used=0;output[0]=0;wrong_interface=false;
  for(int i=0;i<2;i++){errors[i]=0;lengths[i]=length;requests[i]=0;}
}
int main(void) {
  reset(6);assert(subcmd_status(0,NULL)==0);
  assert(strstr(output,"MAC STA:        44:bd:8d:bf:ce:48"));
  assert(strstr(output,"MAC AP:         44:bd:8d:bf:ce:49"));
  assert(requests[0]==1 && requests[1]==1);
  macs[0][0]=0;reset(6);subcmd_status(0,NULL);
  assert(strstr(output,"MAC STA:        00:bd:8d:bf:ce:48"));macs[0][0]=0x44;
  for(int iface=0;iface<2;iface++)for(int length=0;length<=7;length++){
    if(length==6)continue;
    reset(6);lengths[iface]=length;subcmd_status(0,NULL);
    assert(strstr(output,iface?"MAC AP:         unavailable":"MAC STA:        unavailable"));
    assert(strstr(output,iface?"44:bd:8d:bf:ce:48":"44:bd:8d:bf:ce:49"));
  }
  for(int iface=0;iface<2;iface++){
    reset(6);errors[iface]=0x107;subcmd_status(0,NULL);
    assert(strstr(output,iface?"MAC AP:         unavailable":"MAC STA:        unavailable"));
  }
  reset(sizeof(spi_wifi_ip_info_t));assert(cmd_ip(0,NULL)==0);
  assert(strstr(output,"STA Interface:\n  IP: 172.0.0.1\n  Mask: 255.255.255.0\n  GW: 172.0.0.1\n  MAC: 44:bd:8d:bf:ce:48"));
  assert(strstr(output,"AP Interface:\n  IP: 172.0.0.1\n  Mask: 255.255.255.0\n  GW: 172.0.0.1\n  MAC: 44:bd:8d:bf:ce:49"));
  assert(requests[0]==1 && requests[1]==1);
  for(int iface=0;iface<2;iface++)for(size_t length=0;length<=sizeof(spi_wifi_ip_info_t)+1;length++){
    if(length==sizeof(spi_wifi_ip_info_t))continue;
    reset(sizeof(spi_wifi_ip_info_t));lengths[iface]=(int)length;cmd_ip(0,NULL);
    assert(strstr(output,iface?"AP Interface: unavailable":"STA Interface: unavailable"));
    assert(strstr(output,iface?"44:bd:8d:bf:ce:48":"44:bd:8d:bf:ce:49"));
  }
  for(int iface=0;iface<2;iface++){
    reset(sizeof(spi_wifi_ip_info_t));errors[iface]=0x107;cmd_ip(0,NULL);
    assert(strstr(output,iface?"AP Interface: unavailable":"STA Interface: unavailable"));
  }
  reset(sizeof(spi_wifi_ip_info_t));wrong_interface=true;cmd_ip(0,NULL);
  assert(strstr(output,"STA Interface: unavailable") && strstr(output,"AP Interface: unavailable"));
  assert(!strstr(output,"  MAC:") && !strstr(output,"  IP:"));
  puts("PASS: production wifi status/ip payload offsets, both interfaces, zero MAC prefix, truncated/oversized/error replies and mismatched interface; ASan/UBSan");
}
'''

with tempfile.TemporaryDirectory(prefix="highboy-wifi-console-") as temporary:
    work = Path(temporary)
    (work / "esp_rom_crc.h").write_text(notice + "#include <stdint.h>\n"
        "uint16_t esp_rom_crc16_le(uint16_t,const uint8_t *,uint32_t);\n")
    source = work / "test.c"
    source.write_text(notice + HARNESS.replace("/* PRODUCTION */", production))
    binary = work / "test"
    subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall",
        "-Wextra", "-Werror", "-Wno-unused-parameter", "-fsanitize=address,undefined",
        "-fno-sanitize-recover=all", "-I", str(work), "-I",
        str(ROOT / "firmware_p4/components/Service/spi_bridge/include"),
        str(source), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
