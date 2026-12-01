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


"""Exercise the real generic USB backend with deterministic USB fault injection."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
NOTICE="\n".join("//"+line[1:] if line.startswith("#") else line for line in Path(__file__).read_text().split('"""',1)[0].splitlines() if not line.startswith("#!"))+"\n"
fixture=r"""
#ifndef USB_FIXTURE_H
#define USB_FIXTURE_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_NO_MEM 0x101
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define ESP_INTR_FLAG_LEVEL1 1
#define ESP_LOGE(tag,...) ((void)(tag))
#define USB_HOST_CLIENT_EVENT_DEV_GONE 1
#define USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS 1
#define USB_TRANSFER_STATUS_COMPLETED 0
#define USB_TRANSFER_STATUS_CANCELED 3
#define USB_TRANSFER_STATUS_NO_DEVICE 7
typedef void *usb_device_handle_t;
typedef void *usb_host_client_handle_t;
typedef struct {uint8_t bytes[7],bMaxPacketSize0;uint16_t idVendor,idProduct;uint8_t rest[6];} usb_device_desc_t;
typedef struct {uint8_t bLength,bDescriptorType;uint16_t wTotalLength;uint8_t rest[5];} usb_config_desc_t;
typedef struct {int event;struct {void *dev_hdl;}dev_gone;} usb_host_client_event_msg_t;
typedef struct {int intr_flags;bool (*enum_filter_cb)(const usb_device_desc_t*,uint8_t*);} usb_host_config_t;
typedef struct {int max_num_event_msg;struct {void(*client_event_callback)(const usb_host_client_event_msg_t*,void*);void *callback_arg;}async;} usb_host_client_config_t;
typedef struct {int num_bytes,actual_num_bytes,status;} iso_t;
typedef struct usb_transfer_s {uint8_t *data_buffer;size_t data_buffer_size;int num_bytes,actual_num_bytes;uint32_t flags;void *device_handle;uint8_t bEndpointAddress;int status;void (*callback)(struct usb_transfer_s*);void *context;int num_isoc_packets;iso_t isoc_packet_desc[];} usb_transfer_t;
static int64_t clock_us;
static int mock_actual=-1;
static bool pump_completion,root_power=true,transfer_fail;
static int alloc_fail,alloc_calls,alloc_live,transfer_live;
static usb_transfer_t *pending[8];
static usb_host_client_config_t client_config;
static usb_device_desc_t descriptor={.bMaxPacketSize0=64,.idVendor=0x0bda,.idProduct=0x2838};
static uint8_t configuration[]={9,2,69,0,3,1,0,0x80,50,
 9,4,0,0,2,0xff,0,0,0,7,5,0x81,2,64,0,0,7,5,0x02,2,64,0,0,
 9,4,1,0,1,0xff,0,0,0,7,5,0x83,3,8,0,1,
 9,4,2,0,1,0xff,0,0,0,7,5,0x84,1,8,0,1};
static void *tracked_calloc(size_t n,size_t size,int caps){assert(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));if(++alloc_calls==alloc_fail)return NULL;void*p=calloc(n,size);if(p)++alloc_live;return p;}
static void tracked_free(void*p){if(p){--alloc_live;free(p);}}
#define heap_caps_calloc tracked_calloc
static int64_t esp_timer_get_time(void){return clock_us;}
static esp_err_t usb_host_install(const usb_host_config_t*c){uint8_t config=1;assert(c->enum_filter_cb(&descriptor,&config));return ESP_OK;}
static esp_err_t usb_host_uninstall(void){assert(transfer_live==0);return ESP_OK;}
static esp_err_t usb_host_client_register(const usb_host_client_config_t*c,void**out){client_config=*c;*out=&client_config;return ESP_OK;}
static esp_err_t usb_host_client_deregister(void*c){assert(c);return ESP_OK;}
static esp_err_t usb_host_device_free_all(void){return ESP_OK;}
static esp_err_t usb_host_lib_handle_events(int wait,uint32_t*flags){(void)wait;*flags=0;return ESP_OK;}
static esp_err_t usb_host_client_handle_events(void*c,int wait){(void)c;(void)wait;
 for(unsigned i=0;i<8;++i){usb_transfer_t*t=pending[i];if(!t || (!pump_completion && t->status==0))continue;pending[i]=NULL;
  if(t->status==0){t->actual_num_bytes=mock_actual>=0 ? mock_actual : t->num_bytes;memset(t->data_buffer+(t->bEndpointAddress?0:8),0xa5,(size_t)t->num_bytes-(t->bEndpointAddress?0:8));
   for(int k=0;k<t->num_isoc_packets;++k){t->isoc_packet_desc[k].actual_num_bytes=4;t->isoc_packet_desc[k].status=0;}}
  t->callback(t);
 }return ESP_OK;}
static esp_err_t usb_host_lib_set_root_port_power(bool power){root_power=power;if(!power)for(unsigned i=0;i<8;++i)if(pending[i])pending[i]->status=USB_TRANSFER_STATUS_NO_DEVICE;return ESP_OK;}
static esp_err_t usb_host_device_addr_list_fill(int max,uint8_t*out,int*count){assert(max>=1);out[0]=1;*count=1;return ESP_OK;}
static esp_err_t usb_host_device_open(void*c,uint8_t address,void**out){assert(c && address==1);*out=&descriptor;return ESP_OK;}
static esp_err_t usb_host_device_close(void*c,void*d){assert(c && d);return ESP_OK;}
static esp_err_t usb_host_get_device_descriptor(void*d,const usb_device_desc_t**out){assert(d);*out=&descriptor;return ESP_OK;}
static esp_err_t usb_host_get_active_config_descriptor(void*d,const usb_config_desc_t**out){assert(d);*out=(const usb_config_desc_t*)configuration;return ESP_OK;}
static esp_err_t usb_host_interface_claim(void*c,void*d,uint8_t number,uint8_t alt){assert(c && d && number<3 && !alt);return ESP_OK;}
static esp_err_t usb_host_interface_release(void*c,void*d,uint8_t number){assert(c && d && number<3);return ESP_OK;}
static esp_err_t usb_host_endpoint_clear(void*d,uint8_t ep){assert(d && ep);return ESP_OK;}
static esp_err_t usb_host_endpoint_halt(void*d,uint8_t ep){assert(d && ep);return ESP_OK;}
static esp_err_t usb_host_endpoint_flush(void*d,uint8_t ep){assert(d && ep);for(unsigned i=0;i<8;++i)if(pending[i] && pending[i]->bEndpointAddress==ep)pending[i]->status=USB_TRANSFER_STATUS_CANCELED;return ESP_OK;}
static esp_err_t usb_host_transfer_alloc(size_t size,int iso,usb_transfer_t**out){if(transfer_fail)return ESP_ERR_NO_MEM;usb_transfer_t*t=calloc(1,sizeof(*t)+(size_t)iso*sizeof(iso_t));assert(t);t->data_buffer=calloc(1,size?size:1);assert(t->data_buffer);t->data_buffer_size=size;t->num_isoc_packets=iso;*out=t;++transfer_live;return ESP_OK;}
static esp_err_t usb_host_transfer_free(usb_transfer_t*t){if(t){for(unsigned i=0;i<8;++i)assert(pending[i]!=t);free(t->data_buffer);free(t);--transfer_live;}return ESP_OK;}
static esp_err_t usb_host_transfer_submit(usb_transfer_t*t){for(unsigned i=0;i<8;++i)if(!pending[i]){pending[i]=t;return ESP_OK;}return ESP_FAIL;}
static esp_err_t usb_host_transfer_submit_control(void*c,usb_transfer_t*t){assert(c);return usb_host_transfer_submit(t);}
#endif
"""
harness=r"""
#include "fixture.h"
#define free tracked_free
#include "usb_app_host.c"
#undef free
static uint32_t submit(usb_app_host_t*h,tos_usb_request_t*r,const void*p,unsigned n){uint32_t id=0;assert(usb_app_host_submit(h,r,p,n,&id)==ESP_OK && id);return id;}
static tos_usb_result_t collect(usb_app_host_t*h,uint32_t id,void*p,unsigned n){tos_usb_result_t result={0};assert(usb_app_host_collect(h,id,&result,p,n)==ESP_OK);return result;}
int main(void){
 configuration[2]=sizeof(configuration);
 usb_app_host_t*h=NULL;tos_usb_config_t config={0};
 alloc_fail=1;assert(usb_app_host_create(&config,&h)==ESP_ERR_NO_MEM && !h);alloc_fail=0;
 assert(usb_app_host_create(&config,&h)==ESP_OK);
 tos_usb_request_t r={.operation=TOS_USB_OPEN,.address=1};uint32_t id=submit(h,&r,NULL,0);tos_usb_result_t result;
 assert(usb_app_host_collect(h,id,&result,NULL,0)==ESP_ERR_TIMEOUT);
 usb_app_host_step(h);result=collect(h,id,NULL,0);assert(result.error==ESP_OK && result.device);uint32_t dev=result.device;
 assert(usb_app_host_collect(h,id,&result,NULL,0)==ESP_ERR_NOT_FOUND);
 uint8_t bytes[256]={0};
 r=(tos_usb_request_t){.operation=TOS_USB_CONFIG_DESCRIPTOR,.device=dev};id=submit(h,&r,NULL,0);usb_app_host_step(h);
 assert(usb_app_host_collect(h,id,&result,bytes,1)==ESP_ERR_INVALID_SIZE);result=collect(h,id,bytes,sizeof(bytes));assert(result.actual_length==sizeof(configuration));
 r=(tos_usb_request_t){.operation=TOS_USB_CLAIM,.device=dev};id=submit(h,&r,NULL,0);usb_app_host_step(h);assert(collect(h,id,NULL,0).error==ESP_OK);
 r=(tos_usb_request_t){.operation=TOS_USB_TRANSFER,.device=dev,.endpoint=0x81,.transfer_type=TOS_USB_BULK,.length=7};
 id=submit(h,&r,NULL,0);usb_app_host_step(h);assert(transfer_live==1);assert(pending[0]->num_bytes==64);mock_actual=7;pump_completion=true;usb_app_host_step(h);pump_completion=false;
 result=collect(h,id,bytes,sizeof(bytes));assert(result.error==ESP_OK && result.actual_length==7 && bytes[6]==0xa5 && !transfer_live);
 mock_actual=-1;id=submit(h,&r,NULL,0);usb_app_host_step(h);pump_completion=true;usb_app_host_step(h);pump_completion=false;result=collect(h,id,bytes,sizeof(bytes));assert(result.error==ESP_ERR_INVALID_SIZE && result.status==TOS_USB_OVERFLOW);
 r.endpoint=0x02;r.length=3;uint8_t out[]={1,2,3};id=submit(h,&r,out,sizeof(out));out[0]=99;usb_app_host_step(h);assert(pending[0]->data_buffer[0]==1);
 assert(usb_app_host_cancel(h,id)==ESP_OK);usb_app_host_step(h);assert(transfer_live==1);usb_app_host_step(h);result=collect(h,id,NULL,0);assert(result.status==TOS_USB_CANCELED && !transfer_live);
 r.endpoint=0x81;r.length=7;r.timeout_ms=1;id=submit(h,&r,NULL,0);usb_app_host_step(h);clock_us+=2000;usb_app_host_step(h);usb_app_host_step(h);result=collect(h,id,bytes,sizeof(bytes));assert(result.error==ESP_ERR_TIMEOUT && result.status==TOS_USB_TIMED_OUT);

 r=(tos_usb_request_t){.operation=TOS_USB_CONFIG_DESCRIPTOR,.device=dev};alloc_fail=alloc_calls+1;assert(usb_app_host_submit(h,&r,NULL,0,&id)==ESP_ERR_NO_MEM);alloc_fail=0;
 r=(tos_usb_request_t){.operation=TOS_USB_TRANSFER,.device=dev,.endpoint=0x81,.transfer_type=TOS_USB_BULK,.length=64};transfer_fail=true;id=submit(h,&r,NULL,0);usb_app_host_step(h);assert(collect(h,id,bytes,sizeof(bytes)).error==ESP_ERR_NO_MEM && !transfer_live);transfer_fail=false;
 r=(tos_usb_request_t){.operation=TOS_USB_CLAIM,.device=dev,.interface_number=1};id=submit(h,&r,NULL,0);usb_app_host_step(h);assert(collect(h,id,NULL,0).error==ESP_OK);
 r=(tos_usb_request_t){.operation=TOS_USB_TRANSFER,.device=dev,.endpoint=0x83,.transfer_type=TOS_USB_INTERRUPT,.length=8};id=submit(h,&r,NULL,0);usb_app_host_step(h);pump_completion=true;usb_app_host_step(h);pump_completion=false;result=collect(h,id,bytes,sizeof(bytes));assert(result.error==ESP_OK && result.actual_length==8);
 r=(tos_usb_request_t){.operation=TOS_USB_CLAIM,.device=dev,.interface_number=2};id=submit(h,&r,NULL,0);usb_app_host_step(h);assert(collect(h,id,NULL,0).error==ESP_OK);
 r=(tos_usb_request_t){.operation=TOS_USB_TRANSFER,.device=dev,.endpoint=0x84,.transfer_type=TOS_USB_ISOCHRONOUS,.length=16,.iso_packets=2,.iso_lengths={8,8}};
 id=submit(h,&r,NULL,0);usb_app_host_step(h);pump_completion=true;usb_app_host_step(h);pump_completion=false;result=collect(h,id,bytes,sizeof(bytes));assert(result.iso_actual[0]==4 && result.iso_actual[1]==4 && result.iso_packets==2);
 r=(tos_usb_request_t){.operation=TOS_USB_TRANSFER,.device=dev,.transfer_type=TOS_USB_CONTROL,.length=18,.setup={0x80,6,0,1,0,0,18,0}};
 id=submit(h,&r,NULL,0);usb_app_host_step(h);assert(pending[0]->num_bytes==72);mock_actual=26;pump_completion=true;usb_app_host_step(h);pump_completion=false;result=collect(h,id,bytes,sizeof(bytes));assert(result.actual_length==18 && result.error==ESP_OK);mock_actual=-1;
 r=(tos_usb_request_t){.operation=TOS_USB_TRANSFER,.device=dev,.transfer_type=TOS_USB_CONTROL,.setup={0x40,1}};
 id=submit(h,&r,NULL,0);usb_app_host_step(h);assert(usb_app_host_cancel(h,id)==ESP_OK);usb_app_host_step(h);assert(!root_power && transfer_live==1);usb_app_host_step(h);assert(collect(h,id,NULL,0).error!=ESP_OK);
 assert(usb_app_host_destroy(h)==ESP_OK);assert(!alloc_live && !transfer_live);
 assert(usb_app_host_create(&config,&h)==ESP_OK);
 r=(tos_usb_request_t){.operation=TOS_USB_OPEN,.address=1};uint32_t tickets[8];for(unsigned i=0;i<8;++i)tickets[i]=submit(h,&r,NULL,0);
 assert(usb_app_host_submit(h,&r,NULL,0,&id)==ESP_ERR_NO_MEM);
 for(unsigned i=0;i<8;++i)assert(usb_app_host_cancel(h,tickets[i])==ESP_OK);
 usb_app_host_step(h);for(unsigned i=0;i<8;++i)assert(collect(h,tickets[i],NULL,0).status==TOS_USB_CANCELED);
 r.length=TOS_USB_MAX_BYTES+1;assert(usb_app_host_submit(h,&r,NULL,0,&id)==ESP_ERR_INVALID_ARG);
 assert(usb_app_host_destroy(h)==ESP_OK && !alloc_live && !transfer_live);

 assert(usb_app_host_create(&config,&h)==ESP_OK);
 r=(tos_usb_request_t){.operation=TOS_USB_OPEN,.address=1};id=submit(h,&r,NULL,0);usb_app_host_step(h);dev=collect(h,id,NULL,0).device;
 usb_host_client_event_msg_t gone={.event=USB_HOST_CLIENT_EVENT_DEV_GONE,.dev_gone={.dev_hdl=&descriptor}};client_config.async.client_event_callback(&gone,client_config.async.callback_arg);
 r=(tos_usb_request_t){.operation=TOS_USB_DEVICE_DESCRIPTOR,.device=dev};id=submit(h,&r,NULL,0);usb_app_host_step(h);assert(collect(h,id,NULL,0).error==ESP_ERR_NOT_FOUND);
 r.operation=TOS_USB_CLOSE;id=submit(h,&r,NULL,0);usb_app_host_step(h);assert(collect(h,id,NULL,0).error==ESP_OK);
 assert(usb_app_host_destroy(h)==ESP_OK && !alloc_live && !transfer_live);
 puts("PASS: all transfer types, descriptors, overflow, allocation failures, deadlines, cancel, EP0 abort, disconnect and cleanup");
}
"""
with tempfile.TemporaryDirectory() as directory:
    work=Path(directory)
    (work/'fixture.h').write_text(NOTICE+fixture)
    for header in ['esp_err.h','esp_heap_caps.h','esp_intr_alloc.h','esp_log.h','esp_timer.h','usb/usb_host.h']:
        p=work/header;p.parent.mkdir(parents=True,exist_ok=True);p.write_text(NOTICE+'#include "fixture.h"\n')
    (work/'test.c').write_text(NOTICE+harness)
    driver=ROOT/'firmware_p4/components/Drivers/usb_app_host'
    abi=ROOT/'firmware_p4/components/Service/app_runtime/include'
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-Wno-unused-function','-fsanitize=address,undefined','-I'+str(work),'-I'+str(driver),'-I'+str(driver/'include'),'-I'+str(abi),str(work/'test.c'),'-o',str(work/'test')],check=True)
    subprocess.run([str(work/'test')],check=True)
