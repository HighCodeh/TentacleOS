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


"""Exercise native EMV view reentry while asynchronous RF cleanup is pending."""
from pathlib import Path
import subprocess
import tempfile
from test_protocol_ownership import extract
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/'firmware_p4/components/Applications/ui/screens/nfc/nfc_bankcard_ui.c').read_text()
production=extract(source,'static void refresh_cb(')
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
typedef int lv_timer_t;
typedef int nfc_emv_service_stage_t;
enum {ESP_OK, NFC_EMV_STAGE_SEARCH, NFC_EMV_STAGE_ACTIVATE, NFC_EMV_STAGE_PPSE, NFC_EMV_STAGE_SELECT, NFC_EMV_STAGE_DONE};
#define HB_NFC_OK 0
typedef struct {int err,failed_stage;size_t app_count;} nfc_emv_service_result_t;
typedef struct {bool running,cancelled;int stage;nfc_emv_service_result_t result;} nfc_emv_service_status_t;
static const int OWNER;
static int screen,status,footer;
static int *s_screen=&screen,*s_status=&status,*s_footer=&footer;
static bool s_waiting;
static nfc_emv_service_result_t s_result;
static nfc_emv_service_status_t next;
static const char *label,*hint;
static int shown,errors,status_error;
static int nfc_emv_service_status(const void *owner,nfc_emv_service_status_t *out){assert(owner==&OWNER);*out=next;return status_error;}
static void lv_label_set_text(void *obj,const char *text){assert(obj==s_status);label=text;}
static void ui_chrome_footer_set_text(void *obj,const char *text){assert(obj==s_footer);hint=text;}
static void show_result(void){shown++;}
static void show_error(void){errors++;}
"""
checks=r"""
int main(void){
 s_waiting=true;next.running=true;next.cancelled=true;next.stage=NFC_EMV_STAGE_SELECT;
 refresh_cb(NULL);assert(s_waiting&&!shown&&!errors);assert(strcmp(label,"Stopping NFC field...")==0);assert(strcmp(hint,"BACK Exit")==0);
 next.running=false;next.result.app_count=3;next.result.failed_stage=NFC_EMV_STAGE_DONE;
 refresh_cb(NULL);assert(!s_waiting&&!s_result.app_count&&!shown&&!errors);assert(strcmp(label,"Inspection stopped")==0);assert(strcmp(hint,"OK Retry   BACK Exit")==0);
 refresh_cb(NULL);assert(!shown&&!errors);
 s_waiting=true;next.cancelled=false;next.result.err=0;
 refresh_cb(NULL);assert(shown==1&&!errors);
 s_waiting=true;next.result.err=7;next.result.app_count=0;
 refresh_cb(NULL);assert(shown==1&&errors==1);
 s_waiting=true;status_error=7;refresh_cb(NULL);assert(s_waiting&&errors==1);
 return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory)
 (path/'test.c').write_text(fixture+production+checks)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('EMV view cancellation, retry and completed-result tests passed')
