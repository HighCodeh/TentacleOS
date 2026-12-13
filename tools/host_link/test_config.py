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

"""Exercise production configuration admission and ownership on the host."""
from pathlib import Path
import subprocess
import tempfile
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/nfc_api"))
from test_emu_tx import extract
source = (ROOT / "firmware_p4/components/Service/host_link/host_link_config.c").read_text()
functions = "\n".join(extract(source, signature) for signature in (
    "static void config_apply_cb(void *arg) {",
    "static uint16_t section_size(uint8_t section) {",
    "static uint8_t do_set(uint8_t section, const uint8_t *body, uint16_t blen) {",
    "uint8_t host_config_handle(uint16_t cmd,",
))
functions += '\n' + extract(source, 'static uint8_t do_get(').replace('do_get(', 'real_get(', 1)
fixture = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#define CFG_CLOCK_MIN UINT64_C(1735689600)
#define CFG_CLOCK_MAX UINT64_C(4102444799)
#include <stdatomic.h>
#include "spi_protocol.h"
#define ESP_OK 0
#define CFG_RGB_MAX 0xFFFFFF
#define CFG_STATUS_SIZE 5
#define TOS_PATH_CONFIG_SCREEN "screen"
#define TOS_PATH_CONFIG_SYSTEM "system"
#define TOS_PATH_CONFIG_WIFI "wifi"
#define TOS_PATH_CONFIG_BLE "ble"
#define TOS_PATH_CONFIG_LED "led"
#define ESP_LOGI(...) ((void)0)
typedef int esp_err_t;
static atomic_bool s_is_pending;
static atomic_int_least32_t s_last_error;
static uint32_t s_ticket;
static struct {int brightness,rotation,auto_lock_seconds;bool auto_dim;} g_config_screen;
static struct {int volume,vibration_intensity;bool vibration,power_saving,ui_sound_fx;} g_config_system;
static struct {bool enabled;} g_config_wifi,g_config_ble;
static struct {int brightness,info_color,warning_color,error_color;} g_config_led;
static int save_error,infos,errors,saves;
#define SYS_TIME_SOURCE_HOST 2
static time_t current_epoch=1735689600;
static time_t sys_time_now(void){return current_epoch;}
static esp_err_t sys_time_set(time_t value,int source){assert(source==2);current_epoch=value;return save_error;}
#define BATTERY_SERVICE_LIMIT_COUNT 5U
static const uint16_t limits[]={300,500,600,700,900};
static uint16_t selected_limit=900;
static uint16_t battery_service_charge_limit(void){return selected_limit;}
static uint16_t battery_service_charge_limit_option(uint32_t i){return i<5?limits[i]:0;}
static esp_err_t battery_service_set_charge_limit(uint16_t value){if(!save_error)selected_limit=value;return save_error;}

static esp_err_t tos_config_save(const char *path,const char *name){saves++;return save_error;}
static esp_err_t tos_config_set_power_saving(bool enabled){saves++;if(!save_error)g_config_system.power_saving=enabled;return save_error;}
static void lcd_apply_brightness(uint8_t value){}
static bool lvgl_glue_is_landscape(void){return false;}
static void lvgl_glue_toggle_rotation(void){}
static int applied_haptic;
static void haptic_set_feedback_intensity(uint8_t value){applied_haptic=value;}
static void audio_i2s_set_volume(uint8_t value){}
static void led_set_signal_config(int a,int b,int c,int d){}
static void led_signal_info(void){infos++;}
static void led_signal_error(void){errors++;}
#define CFG_BODY_MAX 16
#define CFG_PERCENT_MAX 100
#define CFG_HAPTIC_MIN 20
#define ROTATION_PORTRAIT 1
#define ROTATION_LANDSCAPE 2
#define LV_RESULT_OK 0
#define ESP_LOGE(...) ((void)0)
typedef int lv_result_t;
typedef struct { uint8_t section; uint8_t body[CFG_BODY_MAX]; } cfg_job_t;
static bool fail_alloc,fail_lock,fail_schedule;
static unsigned allocations,queued,unlocks,reads;
static cfg_job_t *pending;
static void *allocate(size_t size){if(fail_alloc)return NULL;void *p=malloc(size);assert(p);allocations++;return p;}
static void release(void *p){assert(p && allocations);allocations--;free(p);}
#define malloc allocate
#define free release
static bool ui_acquire(void){return !fail_lock;}
static void ui_release(void){unlocks++;}
static void config_apply_cb(void *arg);
static lv_result_t lv_async_call(void (*cb)(void *),void *arg){
 assert(cb==config_apply_cb && arg);
 if(fail_schedule)return 1;
 assert(!pending);pending=arg;queued++;return LV_RESULT_OK;
}
static uint8_t do_get(uint8_t section,uint8_t *out,uint16_t cap,uint16_t *len){
 assert(out && len);reads++;return SPI_STATUS_OK;
}
/* PRODUCTION */
int main(void){
 uint8_t output[16];
 uint8_t display[]={0,100,1,120,0,1},sound[]={1,100,1},led[]={3,100},radio[]={2,1,0},power[]={4,1};
 uint8_t *requests[]={display,sound,radio,led,power};
 const unsigned sizes[]={sizeof(display),sizeof(sound),sizeof(radio),sizeof(led),sizeof(power)};
 for(unsigned i=0;i<5;i++){
   uint16_t length=99;
   assert(host_config_handle(SPI_ID_SYSTEM_CONFIG_SET,requests[i],sizes[i],output,sizeof(output),&length)==SPI_STATUS_OK);
   assert(length==4 && pending && pending->section==i && allocations==1);
   assert(!memcmp(pending->body,requests[i]+1,sizes[i]-1));
   uint32_t ticket;memcpy(&ticket,output,4);
   assert(ticket);
   assert(do_set(i,requests[i]+1,sizes[i]-1)==SPI_STATUS_BUSY);
   assert(host_config_handle(SPI_ID_SYSTEM_CONFIG_STATUS,(uint8_t*)&ticket,4,output,sizeof(output),&length)==SPI_STATUS_OK);
   assert(length==5 && output[0]==1);
   save_error=i==1?0x101:0;
   config_apply_cb(pending);pending=NULL;assert(!allocations && !s_is_pending);
   assert(host_config_handle(SPI_ID_SYSTEM_CONFIG_STATUS,(uint8_t*)&ticket,4,output,sizeof(output),&length)==SPI_STATUS_OK);
   int32_t result;memcpy(&result,output+1,4);assert(!output[0] && result==save_error);

   uint8_t expanded[20]={0};memcpy(expanded,requests[i],sizes[i]);
   assert(do_set(i,expanded+1,sizes[i])==SPI_STATUS_INVALID_ARG);
   assert(do_set(i,expanded+1,sizes[i]-2)==SPI_STATUS_INVALID_ARG);
 }
 assert(queued==5 && unlocks==5 && infos==4 && errors==1 && saves==6);
 for(unsigned value=101;value<=255;value++){
   display[1]=sound[1]=led[1]=value;
   assert(do_set(0,display+1,5)==SPI_STATUS_INVALID_ARG);
   assert(do_set(1,sound+1,2)==SPI_STATUS_INVALID_ARG);
   assert(do_set(3,led+1,1)==SPI_STATUS_INVALID_ARG);
 }
 display[1]=sound[1]=led[1]=0;
 for(unsigned value=0;value<=255;value++){
   if(value==1 || value==2)continue;
   display[2]=value;assert(do_set(0,display+1,5)==SPI_STATUS_INVALID_ARG);
 }
 display[2]=1;
 for(unsigned value=2;value<=255;value++){
   power[1]=value;assert(do_set(4,power+1,1)==SPI_STATUS_INVALID_ARG);
   display[5]=sound[2]=radio[1]=value;
   assert(do_set(0,display+1,5)==SPI_STATUS_INVALID_ARG);
   assert(do_set(1,sound+1,2)==SPI_STATUS_INVALID_ARG);
   assert(do_set(2,radio+1,2)==SPI_STATUS_INVALID_ARG);
   radio[1]=0;radio[2]=value;assert(do_set(2,radio+1,2)==SPI_STATUS_INVALID_ARG);
 }
 display[5]=1;
 fail_alloc=true;assert(do_set(0,display+1,5)==SPI_STATUS_ERROR);fail_alloc=false;
 fail_lock=true;assert(do_set(0,display+1,5)==SPI_STATUS_BUSY);fail_lock=false;
 assert(!allocations && unlocks==5);
 fail_schedule=true;assert(do_set(0,display+1,5)==SPI_STATUS_ERROR);fail_schedule=false;
 assert(!allocations && unlocks==6 && queued==5);
 assert(do_set(0,NULL,5)==SPI_STATUS_INVALID_ARG);
 assert(do_set(255,display+1,5)==SPI_STATUS_INVALID_ARG);
 uint16_t length;
 assert(host_config_handle(SPI_ID_SYSTEM_CONFIG_GET,display,1,output,sizeof(output),&length)==SPI_STATUS_OK);
 assert(host_config_handle(SPI_ID_SYSTEM_CONFIG_GET,display,2,output,sizeof(output),&length)==SPI_STATUS_INVALID_ARG);
 assert(host_config_handle(SPI_ID_SYSTEM_CONFIG_GET,display,1,NULL,0,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_config_handle(SPI_ID_SYSTEM_CONFIG_GET,display,1,output,sizeof(output),NULL)==SPI_STATUS_INVALID_ARG);
 assert(reads==1 && !allocations && unlocks==7);
 fail_lock=true;length=99;
 assert(host_config_handle(SPI_ID_SYSTEM_CONFIG_GET,display,1,output,sizeof(output),&length)==SPI_STATUS_BUSY);
 assert(reads==1 && length==0 && unlocks==7);fail_lock=false;
 assert(g_config_system.power_saving);
 power[1]=0;save_error=0x101;
 assert(do_set(4,power+1,1)==SPI_STATUS_OK);config_apply_cb(pending);pending=NULL;
 assert(g_config_system.power_saving && s_last_error==0x101 && !s_is_pending && !allocations);
 spi_cfg_led_colors_t colors={.info=0x123456,.warning=0,.error=0xffffff};
 save_error=0;
 assert(do_set(SPI_CFG_SECTION_LED_COLORS,(uint8_t*)&colors,sizeof(colors))==SPI_STATUS_OK);
 config_apply_cb(pending);pending=NULL;
 assert(g_config_led.info_color==0x123456 && g_config_led.warning_color==0 && g_config_led.error_color==0xffffff && !allocations);
 uint8_t bytes[sizeof(colors)];
 for(unsigned i=0;i<3;i++){
  memcpy(bytes,&colors,sizeof(colors));bytes[i*4+3]=1;
  assert(do_set(SPI_CFG_SECTION_LED_COLORS,bytes,sizeof(bytes))==SPI_STATUS_INVALID_ARG);
 }
 assert(do_set(SPI_CFG_SECTION_LED_COLORS,(uint8_t*)&colors,sizeof(colors)-1)==SPI_STATUS_INVALID_ARG);
 uint16_t get_length=0;
 assert(real_get(6,output,11,&get_length)==SPI_STATUS_ERROR);
 assert(real_get(6,output,sizeof(output),&get_length)==SPI_STATUS_OK&&get_length==12);
 uint16_t read_limit;memcpy(&read_limit,output,2);assert(read_limit==900);
 for(unsigned i=0;i<5;i++){memcpy(&read_limit,output+2+i*2,2);assert(read_limit==limits[i]);}
 uint16_t bad_limit=1000;assert(do_set(6,(uint8_t*)&bad_limit,2)==SPI_STATUS_INVALID_ARG);
 for(unsigned i=0;i<5;i++){
  save_error=0;assert(do_set(6,(uint8_t*)&limits[i],2)==SPI_STATUS_OK);config_apply_cb(pending);pending=NULL;assert(selected_limit==limits[i]);
 }
 save_error=0x101;assert(do_set(6,(uint8_t*)&limits[0],2)==SPI_STATUS_OK);config_apply_cb(pending);pending=NULL;assert(selected_limit==900&&s_last_error==0x101);save_error=0;

 uint8_t ui_sound=2;
 assert(do_set(SPI_CFG_SECTION_UI_SOUND,&ui_sound,1)==SPI_STATUS_INVALID_ARG);
 ui_sound=1;assert(do_set(SPI_CFG_SECTION_UI_SOUND,&ui_sound,0)==SPI_STATUS_INVALID_ARG);
 assert(do_set(SPI_CFG_SECTION_UI_SOUND,&ui_sound,1)==SPI_STATUS_OK);
 config_apply_cb(pending);pending=NULL;assert(g_config_system.ui_sound_fx && s_last_error==0);
 assert(real_get(SPI_CFG_SECTION_UI_SOUND,output,0,&get_length)==SPI_STATUS_ERROR);
 assert(real_get(SPI_CFG_SECTION_UI_SOUND,output,sizeof(output),&get_length)==SPI_STATUS_OK && get_length==1 && output[0]==1);
 save_error=0x101;ui_sound=0;assert(do_set(SPI_CFG_SECTION_UI_SOUND,&ui_sound,1)==SPI_STATUS_OK);
 config_apply_cb(pending);pending=NULL;assert(!g_config_system.ui_sound_fx && s_last_error==0x101 && !allocations);

 save_error=0;
 uint8_t intensity=19;
 assert(do_set(SPI_CFG_SECTION_HAPTIC_INTENSITY,&intensity,1)==SPI_STATUS_INVALID_ARG);
 intensity=101;assert(do_set(SPI_CFG_SECTION_HAPTIC_INTENSITY,&intensity,1)==SPI_STATUS_INVALID_ARG);
 intensity=60;save_error=0;
 assert(do_set(SPI_CFG_SECTION_HAPTIC_INTENSITY,&intensity,1)==SPI_STATUS_OK);
 config_apply_cb(pending);pending=NULL;
 assert(applied_haptic==60 && g_config_system.vibration_intensity==60 && s_last_error==0);
 assert(real_get(SPI_CFG_SECTION_HAPTIC_INTENSITY,output,0,&get_length)==SPI_STATUS_ERROR);
 assert(real_get(SPI_CFG_SECTION_HAPTIC_INTENSITY,output,sizeof(output),&get_length)==SPI_STATUS_OK && get_length==1 && output[0]==60);
 save_error=0x101;intensity=80;
 assert(do_set(SPI_CFG_SECTION_HAPTIC_INTENSITY,&intensity,1)==SPI_STATUS_OK);
 config_apply_cb(pending);pending=NULL;assert(s_last_error==0x101 && !allocations);
 save_error=0;
 uint64_t epoch=CFG_CLOCK_MIN-1;
 assert(do_set(SPI_CFG_SECTION_CLOCK,(uint8_t*)&epoch,8)==SPI_STATUS_INVALID_ARG);
 epoch=CFG_CLOCK_MAX+1;assert(do_set(SPI_CFG_SECTION_CLOCK,(uint8_t*)&epoch,8)==SPI_STATUS_INVALID_ARG);
 epoch=2000000000;
 assert(do_set(SPI_CFG_SECTION_CLOCK,(uint8_t*)&epoch,7)==SPI_STATUS_INVALID_ARG);
 assert(do_set(SPI_CFG_SECTION_CLOCK,(uint8_t*)&epoch,8)==SPI_STATUS_OK);
 config_apply_cb(pending);pending=NULL;assert(current_epoch==(time_t)epoch&&s_last_error==0);
 assert(real_get(SPI_CFG_SECTION_CLOCK,output,7,&get_length)==SPI_STATUS_ERROR);
 assert(real_get(SPI_CFG_SECTION_CLOCK,output,sizeof(output),&get_length)==SPI_STATUS_OK&&get_length==8);
 uint64_t actual;memcpy(&actual,output,8);assert(actual==epoch);
 save_error=0x101;assert(do_set(SPI_CFG_SECTION_CLOCK,(uint8_t*)&epoch,8)==SPI_STATUS_OK);
 config_apply_cb(pending);pending=NULL;assert(s_last_error==0x101&&!allocations);
 puts("Configuration ranges, exact wire sizes, queue ownership and failure cleanup passed");
}
'''
with tempfile.TemporaryDirectory(prefix="highboy-config-") as temporary:
    path=Path(temporary)
    (path/"esp_rom_crc.h").write_text("#include <stdint.h>\nstatic inline uint16_t esp_rom_crc16_le(uint16_t c,const void *p,unsigned n){return c;}\n")
    (path/"test.c").write_text(fixture.replace("/* PRODUCTION */",functions))
    subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-Wno-unused-parameter","-fsanitize=address,undefined","-fno-sanitize-recover=all","-I"+str(path),"-I"+str(ROOT/"firmware_p4/components/Service/spi_bridge/include"),str(path/"test.c"),"-o",str(path/"test")],check=True)
    subprocess.run([str(path/"test")],check=True,timeout=20)
