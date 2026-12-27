// Copyright (c) 2025 HIGH CODE LLC
//
// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// TentacleOS is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.



#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#define memcpy test_copy
#define memset test_zero
#include "app.c"
#undef memcpy
#undef memset
#define TEST_JOBS 8U
static struct {bool live;tos_usb_request_t req;uint8_t out[8];} jobs[TEST_JOBS];
static uint8_t regs[256],reg_pointer;
static unsigned snapshot_calls;
static int screen_width=240,screen_height=320;
static unsigned mode,allocations,controls,draws,stops,submits,bulk_count;
static bool error_shown,session_stopped;
static int should_stop_test(void){return 0;}
static void delay_test(uint32_t ms){(void)ms;assert(submits<300);}
static void log_test(tos_log_level_t l,const char *tag,const char *fmt,...){(void)tag;(void)fmt;if(l==TOS_LOG_ERROR)error_shown=true;}
static void *allocate(size_t n){void *p=malloc(n);assert(p);++allocations;return p;}
static void release(void *p){assert(session_stopped);assert(allocations);--allocations;free(p);}
static esp_err_t screen_open(void){return ESP_OK;}
static void screen_close(void){assert(session_stopped);}
static void dimensions(int32_t *w,int32_t *h){*w=screen_width;*h=screen_height;}
static tos_ui_obj_t rect_test(tos_ui_obj_t p,int32_t x,int32_t y,int32_t w,int32_t h){(void)p;(void)x;(void)y;(void)w;(void)h;return 1;}
static tos_ui_obj_t label_test(tos_ui_obj_t p,int32_t x,int32_t y,const char *t){(void)p;(void)x;(void)y;(void)t;return 1;}
static esp_err_t size_test(tos_ui_obj_t o,int32_t w,int32_t h){(void)o;(void)w;(void)h;return ESP_OK;}
static esp_err_t pos_test(tos_ui_obj_t o,int32_t x,int32_t y){(void)o;assert(x>=0 && y>=0 && x<screen_width && y<screen_height);return ESP_OK;}
static esp_err_t hidden_test(tos_ui_obj_t o,bool hidden){(void)o;(void)hidden;return ESP_OK;}
static esp_err_t text_test(tos_ui_obj_t o,const char *t){(void)o;assert(t);return ESP_OK;}
static esp_err_t color_test(tos_ui_obj_t o,tos_rgb_t c){(void)o;(void)c;return ESP_OK;}
static esp_err_t palette_test(tos_ui_palette_t *p){*p=(tos_ui_palette_t){.accent=0xffffff};return ESP_OK;}
static esp_err_t batch_test(tos_ui_batch_cb cb,void *a){cb(a);return ESP_OK;}
static tos_ui_obj_t image_test(tos_ui_obj_t p,int32_t x,int32_t y,const void *data,uint32_t size){(void)p;(void)x;(void)y;assert(data && size>8);return 3;}
static esp_err_t update_test(tos_ui_obj_t o,const uint16_t *p,uint32_t n){assert(o==3 && p && n==(uint32_t)(s_width*s_height));++draws;return ESP_OK;}
static int event_test(tos_ui_event_t *event){
 if(draws || error_shown || (mode==1 && controls>=5) || (mode==6 && snapshot_calls>=4)){
  *event=(tos_ui_event_t){.key=TOS_KEY_BACK,.action=TOS_KEY_PRESS};return 1;
 }return 0;
}
static esp_err_t start_test(const tos_usb_config_t *c,uint32_t *s){assert(c->current_ma==1400);*s=1;return ESP_OK;}
static esp_err_t snapshot_test(uint32_t s,tos_usb_snapshot_t *p){assert(s==1);++snapshot_calls;assert(stops==0);if((mode==5 && snapshot_calls<=4) || mode==6)return ESP_ERR_TIMEOUT;*p=(tos_usb_snapshot_t){.state=TOS_USB_READY,.device_count=mode==4?2:1,.addresses={1,2},.max_jobs=8,.max_transfer_bytes=16384};return ESP_OK;}
static esp_err_t submit_test(uint32_t s,const tos_usb_request_t *r,const void *data,uint32_t size,uint32_t *t){
 assert(s==1);++submits;
 for(unsigned i=0;i<TEST_JOBS;++i)if(!jobs[i].live){
  jobs[i].live=true;jobs[i].req=*r;assert(size<=sizeof(jobs[i].out));
  if(size)test_copy(jobs[i].out,data,size);
  *t=i+1;return ESP_OK;
 }assert(0);return ESP_FAIL;
}
static esp_err_t collect_test(uint32_t s,uint32_t t,tos_usb_result_t *result,void *buffer,uint32_t capacity){
 assert(s==1 && t>0 && t<=TEST_JOBS && jobs[t-1].live);
 unsigned i=t-1;tos_usb_request_t *r=&jobs[i].req;
 *result=(tos_usb_result_t){.status=TOS_USB_COMPLETED};
 if(r->operation==TOS_USB_OPEN)result->device=r->address+1;
 else if(r->operation==TOS_USB_DEVICE_DESCRIPTOR){
  assert(capacity>=18);test_zero(buffer,0,18);uint8_t *p=buffer;p[8]=0xda;p[9]=0x0b;p[10]=0x32;p[11]=0x28;if(mode==4 && r->device==2)p[8]=0x12;result->actual_length=18;
 }else if(r->operation==TOS_USB_CONFIG_DESCRIPTOR){
  uint8_t descriptor[]={9,2,25,0,1,1,0,0x80,50,9,4,0,0,1,0xff,0,0,0,7,5,0x81,2,0,2,0};
  if(mode==2)descriptor[18]=0;
  assert(capacity>=sizeof(descriptor));test_copy(buffer,descriptor,sizeof(descriptor));result->actual_length=sizeof(descriptor);
 }else if(r->operation==TOS_USB_TRANSFER && r->transfer_type==TOS_USB_CONTROL){
  assert(mode!=4 || r->device==3);
  ++controls;uint16_t index=le16(r->setup+4),value=le16(r->setup+2);result->actual_length=r->length;
  if(mode==3 && controls==10){result->error=ESP_ERR_TIMEOUT;}
  else if(r->setup[0]==0x40 && index==0x610 && value==0xc6){reg_pointer=jobs[i].out[0];if(r->length==2)regs[reg_pointer]=jobs[i].out[1];}
  else if(r->setup[0]==0xc0){assert(capacity>=r->length);test_zero(buffer,0,r->length);if(index==0x600 && value==0xc6)((uint8_t*)buffer)[0]=regs[reg_pointer];}
 }else if(r->operation==TOS_USB_TRANSFER && r->transfer_type==TOS_USB_BULK){
  assert(r->length==16384 && capacity>=r->length);++bulk_count;
  result->actual_length=bulk_count%2?16383:16384; /* split I/Q pairs across completions */
  for(uint32_t k=0;k<result->actual_length;++k)((uint8_t*)buffer)[k]=(uint8_t)(120+(k%16));
 }
 jobs[i].live=false;return ESP_OK;
}
static esp_err_t stop_test(uint32_t s){assert(s==1);++stops;session_stopped=true;for(unsigned i=0;i<TEST_JOBS;++i)jobs[i].live=false;return ESP_OK;}
int main(void){
 tos_ui_api_t ui={.screen_open=screen_open,.screen_close=screen_close,.metrics=dimensions,.label=label_test,.rect=rect_test,.set_size=size_test,.set_pos=pos_test,.set_hidden=hidden_test,.set_text=text_test,.set_text_color=color_test,.set_bg_color=color_test,.palette=palette_test,.batch=batch_test,.poll_event=event_test,.image=image_test,.image_update=update_test};
 tos_usb_host_api_t usb={.start=start_test,.snapshot=snapshot_test,.submit=submit_test,.collect=collect_test,.stop=stop_test};
 tos_api_t api={.abi_major=1,.abi_minor=27,.ui=&ui,.usb_host=&usb,.should_stop=should_stop_test,.delay_ms=delay_test,.mem_alloc=allocate,.mem_free=release,.log=log_test};
 for(int orientation=0;orientation<2;++orientation){
 screen_width=orientation?320:240;screen_height=orientation?240:320;
 for(mode=0;mode<7;++mode){
  test_zero(jobs,0,sizeof(jobs));test_zero(regs,0,sizeof(regs));regs[0]=0xa3;regs[0x0e]=0x20;
  snapshot_calls=0;controls=draws=stops=submits=bulk_count=0;error_shown=session_stopped=false;
  app_main(&api,0,NULL);assert(s_width==screen_width-2*UI_PAD);assert(s_height==screen_height-UI_GRAPH_Y-UI_GRAPH_BOTTOM);assert(stops==1 && allocations==0);
  if(mode==0 || mode==4 || mode==5)assert(draws==1 && bulk_count>=25 && !error_shown);
  if(mode==6)assert(snapshot_calls==4 && controls==0 && !error_shown);
  if(mode==1)assert(controls==5 && !error_shown);
  if(mode==2 || mode==3)assert(error_shown && bulk_count==0);
 }
 }
 puts("PASS: app USB pipeline, split IQ pairs, BACK during init/stream, malformed descriptor and control timeout");
}
