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


"""Verify the production USB ABI permission and forced-stop gate."""
from pathlib import Path
import subprocess,tempfile
ROOT=Path(__file__).resolve().parents[2]
NOTICE="\n".join("//"+line[1:] if line.startswith("#") else line for line in Path(__file__).read_text().split('"""',1)[0].splitlines() if not line.startswith("#!"))+"\n"
fixture=r"""
#ifndef GATE_FIXTURE_H
#define GATE_FIXTURE_H
#include "tos_api.h"
#include <assert.h>
#include <stdio.h>
static int allowed, stopping, locked, calls;
static void *tos_app_ctx_current(void){return (void*)1;}
static int tos_app_cap_check(uint32_t cap){assert(cap==TOS_CAP_USB_HOST);return allowed;}
static int host_local_rf_lock(unsigned ms){(void)ms;assert(!locked);locked=1;return 1;}
static void host_local_rf_unlock(void){assert(locked);locked=0;}
static void *xTaskGetCurrentTaskHandle(void){return (void*)1;}
static int should_stop(void){return stopping;}
static tos_api_t test_api={.should_stop=should_stop};
const tos_api_t *tos_api_get(void){return &test_api;}
static esp_err_t usb_app_session_start(void*owner,const tos_usb_config_t*c,uint32_t*out){assert(owner && locked);(void)c;++calls;*out=1;return ESP_OK;}
static esp_err_t usb_app_session_snapshot(void*o,uint32_t s,tos_usb_snapshot_t*r){assert(o && locked);(void)s;(void)r;++calls;return ESP_OK;}
static esp_err_t usb_app_session_submit(void*o,uint32_t s,const tos_usb_request_t*r,const void*d,uint32_t n,uint32_t*t){assert(o && locked);(void)s;(void)r;(void)d;(void)n;++calls;*t=1;return ESP_OK;}
static esp_err_t usb_app_session_collect(void*o,uint32_t s,uint32_t t,tos_usb_result_t*r,void*d,uint32_t n){assert(o && locked);(void)s;(void)t;(void)r;(void)d;(void)n;++calls;return ESP_OK;}
static esp_err_t usb_app_session_cancel(void*o,uint32_t s,uint32_t t){assert(o && locked);(void)s;(void)t;++calls;return ESP_OK;}
static esp_err_t usb_app_session_diagnostics(void*o,uint32_t s,char*d,uint32_t n){assert(o && locked);(void)s;(void)d;(void)n;++calls;return ESP_OK;}
static esp_err_t usb_app_session_stop(void*o,uint32_t s){assert(o && locked);(void)s;++calls;return ESP_OK;}
#endif
"""
harness=r"""
#include "tos_api_usb_host.c"
int main(void){
 const tos_usb_host_api_t *usb=&tos_usb_host_api_impl;
 tos_usb_config_t config={0};tos_usb_snapshot_t snapshot;tos_usb_request_t request={0};tos_usb_result_t result;uint32_t session=99,ticket=99;
 assert(usb->start(&config,&session)==ESP_ERR_NOT_SUPPORTED && session==0);
 assert(usb->snapshot(1,&snapshot)==ESP_ERR_NOT_SUPPORTED);
 assert(usb->submit(1,&request,NULL,0,&ticket)==ESP_ERR_NOT_SUPPORTED && ticket==0);
 assert(usb->collect(1,1,&result,NULL,0)==ESP_ERR_NOT_SUPPORTED);
 assert(usb->cancel(1,1)==ESP_ERR_NOT_SUPPORTED);
 char stage[64];assert(usb->diagnostics(1,stage,sizeof(stage))==ESP_ERR_NOT_SUPPORTED && calls==0);
 assert(usb->stop(1)==ESP_ERR_NOT_SUPPORTED && calls==0);
 allowed=1;assert(usb->start(&config,&session)==ESP_OK && session==1 && !locked);
 stopping=1;
 assert(usb->start(&config,&session)==ESP_ERR_INVALID_STATE && !locked);
 assert(usb->submit(1,&request,NULL,0,&ticket)==ESP_ERR_INVALID_STATE && !locked);
 assert(usb->snapshot(1,&snapshot)==ESP_OK && !locked);
 assert(usb->collect(1,1,&result,NULL,0)==ESP_OK && !locked);
 assert(usb->cancel(1,1)==ESP_OK && !locked);
 assert(usb->stop(1)==ESP_OK && !locked);
 assert(usb->diagnostics(1,stage,sizeof(stage))==ESP_OK && !locked);
 puts("PASS: all USB ABI calls enforce permission and serialize with app forced-stop");
}
"""
with tempfile.TemporaryDirectory() as directory:
    work=Path(directory);(work/'fixture.h').write_text(NOTICE+fixture)
    for name in ['freertos/FreeRTOS.h','freertos/task.h','host_link_local_rf.h','tos_app_ctx.h','usb_app_session.h']:
        p=work/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_text(NOTICE+'#include "fixture.h"\n')
    (work/'test.c').write_text(NOTICE+harness)
    runtime=ROOT/'firmware_p4/components/Service/app_runtime'
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+str(work),'-I'+str(runtime/'include'),'-I'+str(runtime),str(work/'test.c'),'-o',str(work/'test')],check=True)
    subprocess.run([str(work/'test')],check=True)
