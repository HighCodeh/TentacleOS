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

"""Run production parser/layout code with cancellation during delays and text."""
import re
import subprocess
import tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
BASE=ROOT/'firmware_p4/components/Applications/bad_usb'
parser=(BASE/'ducky_parser.c').read_text()
layouts=(BASE/'hid_layouts.c').read_text()
constants=sorted(set(re.findall(r'\b(?:HID_KEY|KEYBOARD_MODIFIER|MOUSE_BUTTON)_[A-Z_0-9]+\b',parser+layouts)))
header=r'''
#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <assert.h>
#include <stdio.h>
typedef int esp_err_t;
typedef unsigned TickType_t;
typedef bool (*ducky_abort_cb_t)(void);
typedef bool (*hid_layouts_abort_cb_t)(void);
typedef void (*ducky_progress_cb_t)(int,int);
typedef enum {DUCKY_LAYOUT_US,DUCKY_LAYOUT_ABNT2} ducky_layout_t;
typedef enum {DUCKY_OUTPUT_USB,DUCKY_OUTPUT_BLUETOOTH} ducky_output_mode_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_NO_MEM 2
#define ESP_ERR_NOT_FOUND 3
#define ESP_LOGE(...) ((void)TAG)
#define ESP_LOGW(...) ((void)TAG)
#define ESP_LOGI(...) ((void)TAG)
#define pdMS_TO_TICKS(ms) (ms)
void vTaskDelay(unsigned ticks);
void hid_hal_press_key(uint8_t key,uint8_t modifier);
void hid_hal_mouse_click(uint8_t button);
void hid_hal_mouse_move(int8_t x,int8_t y);
void hid_hal_mouse_scroll(int8_t wheel);
void hid_layouts_type_string_us(const char *text);
void hid_layouts_type_string_abnt2(const char *text);
void hid_layouts_set_abort_callback(hid_layouts_abort_cb_t callback);
void ducky_set_abort_callback(ducky_abort_cb_t callback);
void ducky_set_layout(ducky_layout_t layout);
void ducky_parse_and_run(const char *script);
void led_signal_info(void);
void led_signal_warning(void);
void led_signal_error(void);
void *storage_assets_load_file(const char *name,size_t *length);
esp_err_t storage_read_string(const char *path,char *out,size_t capacity);
'''
main=r'''
static unsigned elapsed,presses,abort_time,abort_keys;
static bool cancelled;
static bool abort_requested(void){return cancelled || (abort_time&&elapsed>=abort_time) || (abort_keys&&presses>=abort_keys);}
void vTaskDelay(unsigned ticks){elapsed+=ticks;}
void hid_hal_press_key(uint8_t key,uint8_t modifier){(void)key;(void)modifier;presses++;}
void hid_hal_mouse_click(uint8_t button){(void)button;presses++;}
void hid_hal_mouse_move(int8_t x,int8_t y){(void)x;(void)y;presses++;}
void hid_hal_mouse_scroll(int8_t wheel){(void)wheel;presses++;}
void led_signal_info(void){}
void led_signal_warning(void){}
void led_signal_error(void){}
void *storage_assets_load_file(const char *name,size_t *length){(void)name;(void)length;return NULL;}
esp_err_t storage_read_string(const char *path,char *out,size_t cap){(void)path;(void)out;(void)cap;return ESP_ERR_NOT_FOUND;}
int main(void){
 ducky_set_abort_callback(abort_requested);
 cancelled=true;ducky_parse_and_run("STRING abc\n");assert(presses==0);
 cancelled=false;abort_time=50;ducky_parse_and_run("DELAY 10000\nSTRING abc\n");assert(presses==0&&elapsed<=100);
 abort_time=0;elapsed=0;abort_keys=2;ducky_parse_and_run("STRING abcdefghijklmnopqrstuvwxyz\n");assert(presses==2);
 presses=0;ducky_set_layout(DUCKY_LAYOUT_ABNT2);ducky_parse_and_run("STRING abcdefghijklmnopqrstuvwxyz\n");assert(presses==2);
 abort_keys=0;presses=0;ducky_set_abort_callback(NULL);ducky_parse_and_run("STRING abc\n");assert(presses==3);
 puts("Parser and US/ABNT2 cancellation: pre-start, long delay, long string, clean subsequent run passed");
}
'''
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory)
 (p/'fixture.h').write_text(header+'\n'+''.join(f'#define {name} {index+1}\n' for index,name in enumerate(constants)))
 for name,source in [('parser',parser),('layouts',layouts)]:
  source=re.sub(r'^#include.*$', '',source,flags=re.M)
  (p/(name+'.c')).write_text('#include "fixture.h"\n'+source)
 (p/'main.c').write_text('#include "fixture.h"\n'+main)
 subprocess.run(['cc','-std=c11','-D_DARWIN_C_SOURCE','-Wall','-Wextra','-Werror','-Wno-unused-variable','-fsanitize=address,undefined',str(p/'parser.c'),str(p/'layouts.c'),str(p/'main.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
