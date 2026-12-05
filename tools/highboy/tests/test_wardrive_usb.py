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

"""Run the actual wardrive parser and USB service under UBSan (set HB_SANITIZERS=address,undefined for ASan)."""
from pathlib import Path
import subprocess
import tempfile
import sys
import os

ROOT = Path(__file__).resolve().parents[3]
SERVICE = ROOT / "firmware_p4/components/Service/wardrive"
DRIVER = ROOT / "firmware_p4/components/Drivers/usb_gps"
NOTICE = (SERVICE / "wardrive_gps.c").read_text().split("#include", 1)[0]
PARSER = r"""
#include "wardrive_gps.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
static void sentence(wardrive_gps_t *g, const char *s, uint32_t now) {
 unsigned checksum=0; for(const char *p=s;*p;p++) checksum^=(unsigned char)*p;
 char out[256]; snprintf(out,sizeof(out),"$%s*%02X\r\n",s,checksum);
 for(const char *p=out;*p;p++) wardrive_gps_feed(g,*p,now);
}
int main(int argc,char **argv) {
 wardrive_gps_t g;wardrive_fix_t fix;wardrive_gps_init(&g);
 sentence(&g,"GPGGA,,,,,,0,00,99.99,,,,,,",100);
 sentence(&g,"GPRMC,,V,,,,,,,,,,N",100);
 sentence(&g,"GPGSV,1,1,07,01,20,130,30",100);
 assert(g.online && g.visible==7 && !wardrive_gps_fix(&g,100,&fix));
 sentence(&g,"GPRMC,123519,A,4807.038,N,01131.000,E,1.0,0,011226,,,A",200);
 sentence(&g,"GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,",200);
 assert(wardrive_gps_fix(&g,200,&fix));assert(fabs(fix.latitude-48.1173)<1e-6);
 assert(fabs(fix.speed_kmh-1.852)<1e-6 && fix.satellites==8);
 assert(!wardrive_gps_fix(&g,3201,&fix));
 unsigned bytes=g.bytes;wardrive_gps_disconnect(&g);
 assert(!g.online && g.bytes==bytes && g.visible==0 && !wardrive_gps_fix(&g,200,&fix));
 sentence(&g,"GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,",300);
 assert(!wardrive_gps_fix(&g,300,&fix)); // Old RMC cannot survive replug.
 sentence(&g,"GPRMC,123520,A,4807.038,N,01131.000,E,1.0,0,011226,,,A",300);
 assert(!wardrive_gps_fix(&g,300,&fix)); // Same epoch required.
 sentence(&g,"GPGGA,123520,4807.038,N,01131.000,E,1,03,0.9,545.4,M,46.9,M,,",300);
 assert(!wardrive_gps_fix(&g,300,&fix));
 sentence(&g,"GPGGA,123520,4807.038,N,01131.000,E,1,08,99.9,545.4,M,46.9,M,,",300);
 assert(!wardrive_gps_fix(&g,300,&fix));
 sentence(&g,"GPGGA,123520,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,",300);
 assert(wardrive_gps_fix(&g,300,&fix));
 sentence(&g,"GPRMC,123520,V,,,,,,,,,,N",301);
 assert(!wardrive_gps_fix(&g,301,&fix));
 const char *bad="$GPRMC,123519,A*00\r\n";
 for(const char *p=bad;*p;p++)wardrive_gps_feed(&g,*p,400);
 assert(g.checksum_errors==1);
 wardrive_gps_disconnect(&g);
 const char *partial="$GPRMC,123519,A";
 for(const char *p=partial;*p;p++)wardrive_gps_feed(&g,*p,500);
 wardrive_gps_disconnect(&g);assert(g.used==0);
 if(argc==2){
  FILE *f=fopen(argv[1],"r");assert(f);wardrive_gps_init(&g);
  char line[512];unsigned now=1000;
  while(fgets(line,sizeof(line),f))if(line[0]=='$'){
   for(const char *p=line;*p;p++)wardrive_gps_feed(&g,*p,now++);
  }
  fclose(f);assert(g.valid_frames>10 && g.checksum_errors==0);
  printf("Captured receiver replay: %u frames, %u bytes, %u satellites visible\n",g.valid_frames,g.bytes,g.visible);
 }
 puts("PASS: no fix, real fix, expiry, HDOP/sat/epoch rejection, checksum and replug invalidation");
}
"""
USB_TEST = r"""
#include <assert.h>
#include <stdio.h>
#include "wardrive_usb.c"
static int64_t clock_us;
static bool vbus, attached, available, driver_open, role, powered, native_route;
static int claim_count, release_count, starts, stops, fail_start, fail_stop, fail_boost, fail_route, cc_error;
static uint16_t millivolts;
static usb_gps_status_t gps;
int64_t esp_timer_get_time(void){return clock_us;}
void led_signal_error(void){} void led_signal_info(void){}
const char *esp_err_to_name(int err){return err ? "FAIL":"OK";}
bool busb_host_claim(void){if(!available)return false;claim_count++;return true;}
void busb_host_release(void){release_count++;}
int usb_mux_set_host(bool enable){return enable && fail_route ? ESP_FAIL : ESP_OK;}
bool usb_mux_is_native(void){return native_route;}
bool battery_service_get(battery_snapshot_t *s){*s=(battery_snapshot_t){.valid=true,.vbus_present=vbus};return true;}
bool battery_service_get_charge(battery_charge_snapshot_t *s){*s=(battery_charge_snapshot_t){.valid=true,.voltage_valid=true,.sampled_at_us=clock_us,.battery_voltage_mv=millivolts,.charger={.adc_valid=true,.vbat_mv=millivolts}};return true;}
int bq25896_read_telemetry(bq25896_telem_t *s){*s=(bq25896_telem_t){.adc_valid=true,.vbat_mv=millivolts};return ESP_OK;}
int bq25896_host_power_low_load(bool enable){assert(role && attached);if(fail_boost)return ESP_FAIL;powered=enable;return ESP_OK;}
int bq25896_host_power(bool enable){assert(!enable);powered=false;return ESP_OK;}
int husb320_set_host_mode(bool enable){role=enable;return ESP_OK;}
bool husb320_host_mode(void){return role;}
int husb320_host_attached(bool *out){*out=cc_error ? false:attached;return cc_error;}
int usb_gps_start(void){driver_open=true;starts++;return fail_start ? ESP_ERR_NO_MEM:ESP_OK;}
int usb_gps_stop(void){stops++;if(fail_stop)return ESP_FAIL;driver_open=false;return ESP_OK;}
int usb_gps_poll(void){assert(driver_open);return ESP_OK;}
void usb_gps_get_status(usb_gps_status_t *out){*out=gps;}
size_t usb_gps_read(uint8_t *out,uint32_t *generation){(void)out;(void)generation;return 0;}
static wardrive_usb_status_t advance(int64_t us){clock_us+=us;wardrive_usb_status_t s;wardrive_usb_poll(&s);return s;}
static wardrive_usb_status_t step(void){return advance(1100000);}
static void reset(void){
 assert(wardrive_usb_stop()==ESP_OK);assert(!driver_open && !powered && !role);
 vbus=true;attached=false;available=true;native_route=true;millivolts=3420;gps=(usb_gps_status_t){.generation=1};
 fail_start=fail_stop=fail_boost=fail_route=cc_error=0;claim_count=release_count=starts=stops=0;
}
static void arm(void){assert(wardrive_usb_start()==ESP_OK);assert(step().state==WARD_USB_UNPLUG);assert(starts==0);vbus=false;assert(step().state==WARD_USB_SOURCE);}
int main(void){
 reset();arm();assert(step().state==WARD_USB_ROUTE);assert(step().state==WARD_USB_WAIT);
 attached=true;assert(step().state==WARD_USB_WAIT && powered);
 gps.connected=true;assert(step().state==WARD_USB_NMEA);
 gps.connected=false;gps.generation++;attached=false;assert(step().state==WARD_USB_WAIT && !powered);
 attached=true;gps.connected=true;assert(step().state==WARD_USB_NMEA && powered);
 millivolts=3340;assert(step().state==WARD_USB_ERROR && !powered && !driver_open && !role);
 assert(claim_count==release_count);
 reset();arm();fail_start=1;assert(step().state==WARD_USB_ERROR && !driver_open);assert(claim_count==release_count);
 reset();arm();assert(step().state==WARD_USB_ROUTE);fail_route=1;assert(step().state==WARD_USB_ERROR);assert(claim_count==release_count);
 reset();arm();step();step();attached=true;fail_boost=1;fail_stop=1;
 assert(step().state==WARD_USB_ERROR && !powered);assert(claim_count!=release_count);
 fail_stop=0;assert(step().state==WARD_USB_ERROR && !driver_open);assert(claim_count==release_count);
 // A timeout cannot authorize power, but a fresh complete CC read can recover.
 reset();arm();step();step();attached=true;cc_error=ESP_ERR_TIMEOUT;
 assert(advance(100000).state==WARD_USB_WAIT && !powered && driver_open);
 cc_error=ESP_OK;assert(advance(100000).state==WARD_USB_WAIT && powered);
 gps.connected=true;assert(advance(100000).state==WARD_USB_NMEA);
 // A single missed poll must not reset a working receiver or lose its fix stream.
 cc_error=ESP_ERR_TIMEOUT;assert(advance(100000).state==WARD_USB_NMEA && powered);
 cc_error=ESP_OK;assert(advance(100000).state==WARD_USB_NMEA && powered);
 // Continuous failures remain bounded, shut down and release ownership.
 cc_error=ESP_ERR_TIMEOUT;assert(advance(100000).state==WARD_USB_NMEA && powered);
 for(int i=0;i<4;i++)assert(advance(100000).state==WARD_USB_NMEA && powered);
 assert(advance(100000).state==WARD_USB_ERROR && !powered && !driver_open && !role);
 assert(claim_count==release_count);
 // Battery guard stays active during retries, without waiting for the CC deadline.
 reset();arm();step();step();attached=true;gps.connected=true;step();
 cc_error=ESP_ERR_TIMEOUT;millivolts=3340;
 assert(step().state==WARD_USB_ERROR && !powered && !driver_open);
 // Unexpected controller states are never treated as transient timeouts.
 reset();arm();step();step();attached=true;gps.connected=true;step();
 cc_error=ESP_ERR_INVALID_STATE;
 assert(advance(100000).state==WARD_USB_ERROR && !powered && !driver_open);
 // Power alone is not USB enumeration: bound the wait and retain the failing stage.
 reset();arm();step();step();attached=true;
 assert(step().state==WARD_USB_WAIT && powered);
 assert(advance(14000000).state==WARD_USB_WAIT && powered);
 wardrive_usb_status_t missing=advance(1000000);
 assert(missing.state==WARD_USB_ERROR && !powered && !driver_open);
 assert(missing.attached && missing.powered && missing.native_route);
 assert(strstr(missing.detail,"nao enumerou")!=NULL);
 reset();arm();step();step();attached=true;gps.connected=true;step();native_route=false;
 assert(advance(100000).state==WARD_USB_ERROR && !powered && !driver_open);
 reset();available=false;assert(wardrive_usb_start()==ESP_ERR_INVALID_STATE);step();assert(claim_count==0 && release_count==0);
 puts("PASS: unplug gating, USB replug, transient/persistent CC timeouts, battery guard during retry, partial-start failure and cleanup");
}
"""
STUBS = {
"esp_err.h": "#pragma once\ntypedef int esp_err_t;\nenum { ESP_OK,ESP_FAIL,ESP_ERR_INVALID_STATE,ESP_ERR_NO_MEM,ESP_ERR_TIMEOUT };\nconst char *esp_err_to_name(int);\n",
"esp_log.h": "#define ESP_LOGI(tag,...) ((void)(tag))\n#define ESP_LOGE ESP_LOGI\n#define ESP_LOGW ESP_LOGI\n",
"esp_timer.h": "#include <stdint.h>\nint64_t esp_timer_get_time(void);\n",
"bq25896.h": """#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#define BQ25896_LOW_POWER_STOP_MV 3350U
typedef struct {bool adc_valid,boost_fault,thermal_regulation;uint16_t vbat_mv;unsigned fault_live;} bq25896_telem_t;
int bq25896_host_power_low_load(bool);int bq25896_host_power(bool);int bq25896_read_telemetry(bq25896_telem_t*);
""",
"battery_service.h": """#include "bq25896.h"
typedef struct { bool valid,vbus_present; } battery_snapshot_t;
typedef struct { bool valid,voltage_valid; int64_t sampled_at_us; uint16_t battery_voltage_mv; bq25896_telem_t charger; } battery_charge_snapshot_t;
bool battery_service_get(battery_snapshot_t*);bool battery_service_get_charge(battery_charge_snapshot_t*);
""",
"husb320.h": "#include <stdbool.h>\nint husb320_set_host_mode(bool);bool husb320_host_mode(void);int husb320_host_attached(bool*);\n",
"tusb_desc.h": "#include <stdbool.h>\nbool busb_host_claim(void);void busb_host_release(void);int usb_mux_set_host(bool);bool usb_mux_is_native(void);\n",
"led_control.h": "void led_signal_error(void);void led_signal_info(void);\n",
}
with tempfile.TemporaryDirectory(prefix="wardrive-usb-") as temporary:
    directory = Path(temporary)
    for name, body in STUBS.items():
        (directory / name).write_text(NOTICE + body)
    for name, body, sources in [("parser", PARSER, [SERVICE / "wardrive_gps.c"]), ("usb", USB_TEST, [])]:
        test = directory / (name + ".c")
        test.write_text(NOTICE + body)
        executable = directory / name
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=" + os.environ.get("HB_SANITIZERS", "undefined"),
                        "-I"+str(directory), "-I"+str(SERVICE), "-I"+str(SERVICE / "include"),
                        "-I"+str(DRIVER / "include"), *map(str,sources), str(test), "-lm", "-o", str(executable)], check=True)
        args = sys.argv[1:2] if name == "parser" else []
        subprocess.run([str(executable), *args], check=True, timeout=30)
