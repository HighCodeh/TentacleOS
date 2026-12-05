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
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef memcpy
#undef memset
#include "app.c"

#define TEST_NORMAL 0
#define TEST_STALE 1
#define TEST_DRAW_FAIL 2
#define TEST_LIGHT 3
#define TEST_UNREGISTER_FAIL 4
#define TEST_RESOURCE_LOST 5
static int s_mode, s_alloc_failure, s_registration_failure, s_theme_failure, s_canvas_failure;
static unsigned s_alloc_calls, s_frees, s_loops, s_draws, s_unregisters, s_closes;
static bool s_registered, s_theme_changed;
static void *s_allocations[8];
static tos_ui_event_t s_event;
static host_link_handler_t s_handler;
static const char *s_preview_dir;

static void *mock_alloc(size_t bytes) {
  unsigned index=s_alloc_calls++;
  if ((int)s_alloc_calls==s_alloc_failure) return NULL;
  assert(index<8);
  void *allocation=calloc(1,bytes);
  assert(allocation!=NULL);
  s_allocations[index]=allocation;
  return allocation;
}
static void mock_free(void *allocation) {
  if(allocation==NULL)return;
  assert(!s_registered);
  for(unsigned i=0;i<8;i++)if(s_allocations[i]==allocation){
    s_allocations[i]=NULL;s_frees++;free(allocation);return;
  }
  assert(!"unowned free");
}
static void mock_log(tos_log_level_t level,const char *tag,const char *format,...) {
  (void)level;(void)tag;(void)format;
}
static int mock_stop(void) { return s_loops>320; }
static int mock_resource_lost(void) { return s_mode==TEST_RESOURCE_LOST && s_loops>=2; }
static int mock_event(tos_ui_event_t *event) {
  if(s_event.key==0)return 0;
  *event=s_event;s_event.key=0;return 1;
}
static esp_err_t mock_theme(tos_ui_theme_t *out) {
  if(s_theme_failure)return 1;
  if(s_mode==TEST_LIGHT && s_loops>=50){
    *out=(tos_ui_theme_t){.background=0xF5F2FA,.text=0x130D21,.muted=0x50435F,
      .accent=0x7035BC,.border=0xB6A1D4,.selection=0xE2D6F1};s_theme_changed=true;
  }else *out=(tos_ui_theme_t){.background=0x06040B,.text=0xF4EDFF,.muted=0xA79AB9,
    .accent=0xBA8FFF,.border=0x3D255D,.selection=0x281540};
  return 0;
}
static esp_err_t mock_begin(int32_t *width,int32_t *height) {
  *width=240;*height=320;return s_canvas_failure;
}
static void preview(const char *name,const void *pixels) {
  if(s_preview_dir==NULL)return;
  char path[512];
  assert(snprintf(path,sizeof(path),"%s/%s.rgb565",s_preview_dir,name)>0);
  FILE *file=fopen(path,"wb");assert(file!=NULL);
  assert(fwrite(pixels,2,CANVAS_PIXELS,file)==CANVAS_PIXELS);
  assert(fclose(file)==0);
}
static esp_err_t mock_blit(const void *pixels,int32_t x,int32_t y,int32_t width,int32_t height) {
  assert(pixels!=NULL && x==0 && y==0 && width==240 && height==320);
  s_draws++;
  if(s_mode==TEST_DRAW_FAIL)return 1;
  if(s_mode==TEST_NORMAL){
    if(s_loops==0)preview("waiting",pixels);
    if(s_loops==1)preview("live",pixels);
    if(s_loops==2)preview("menu",pixels);
    if(s_is_paused)preview("paused",pixels);
  }
  if(s_mode==TEST_STALE && s_is_stale && s_snapshot_id)preview("stale",pixels);
  if(s_mode==TEST_LIGHT && s_theme_changed)preview("light",pixels);
  return 0;
}
static void mock_end(void) { assert(!s_registered || s_mode==TEST_UNREGISTER_FAIL);s_closes++; }
static esp_err_t mock_register(const host_link_handler_t *handler) {
  assert(handler->category==0x7D && handler->op_min==0 && handler->op_max==4 && handler->out_cap==28);
  if(s_registration_failure)return 1;
  s_handler=*handler;s_registered=true;return 0;
}
static esp_err_t mock_unregister(uint8_t category,uint8_t operation) {
  assert(category==0x7D && operation==0 && s_registered);
  uint8_t input[4]={1,0,0,0},out[28];uint16_t out_length=99;
  assert(s_handler.handle(0x7D00,input,4,out,28,&out_length)==SCREENVIEW_BUSY);
  assert(out_length==0);
  s_unregisters++;
  if(s_mode==TEST_UNREGISTER_FAIL)return 1;
  s_registered=false;return 0;
}
static uint8_t call(uint8_t operation,const uint8_t *input,uint16_t length) {
  uint8_t out[28];uint16_t out_length=0;
  uint8_t status=s_handler.handle((uint16_t)(0x7D00U|operation),input,length,out,28,&out_length);
  if(status==0)assert(out_length==28 && screenview_read32(input)==screenview_read32(out));
  else assert(out_length==0);
  return status;
}
static void frame(void) {
  uint8_t input[532]={1,0,0,0};
  screenview_write32(input+4,1);screenview_write16(input+12,160);screenview_write16(input+14,96);
  assert(call(1,input,16)==0);
  uint8_t expected[160*96];
  for(unsigned y=0;y<96;y++)for(unsigned x=0;x<160;x++){
    uint8_t pixel=(uint8_t)(((x/23U)<<5)|((y/14U)<<2)|((x+y)%4U));
    if(x>=8 && x<152 && y>=8 && y<88)pixel=0x25;
    if(x>=8 && x<152 && y>=8 && y<18)pixel=0x6B;
    if(x>=14 && x<56 && y>=25 && y<79)pixel=0x49;
    if(x>=63 && x<142 && y>=26 && y<31)pixel=0xB7;
    if(x>=63 && x<120 && y>=39 && y<43)pixel=0x92;
    if(x>=63 && x<134 && y>=51 && y<55)pixel=0x6B;
    if(x>=63 && x<105 && y>=63 && y<67)pixel=0x6B;
    expected[y*160+x]=pixel;
  }
  for(unsigned y=0;y<96;y+=16)for(unsigned x=0;x<160;x+=32){
    memset(input,0,sizeof(input));screenview_write32(input,2);screenview_write32(input+4,1);
    screenview_write16(input+8,(uint16_t)x);screenview_write16(input+10,(uint16_t)y);
    screenview_write16(input+12,32);screenview_write16(input+14,16);
    for(unsigned row=0;row<16;row++)memcpy(input+20+row*32,expected+(y+row)*160+x,32);
    assert(call(2,input,sizeof(input))==0);
  }
  memset(input,0,12);screenview_write32(input,3);screenview_write32(input+4,1);
  screenview_write32(input+8,screenview_crc32(expected,sizeof(expected)));
  assert(call(3,input,12)==0);
  atomic_store(&s_lock,1);
  assert(call(0,input,4)==SCREENVIEW_BUSY);
  atomic_store(&s_lock,0);
}
static void event(uint8_t key_code) {s_event=(tos_ui_event_t){.key=key_code,.action=TOS_KEY_PRESS};}
static void mock_delay(uint32_t milliseconds) {
  assert(milliseconds==20 || milliseconds==1);
  if(milliseconds==1)return;
  s_loops++;
  if(s_loops==1 && s_registered && s_mode!=TEST_DRAW_FAIL)frame();
  if(s_mode==TEST_NORMAL || s_mode==TEST_UNREGISTER_FAIL){
    if(s_loops==2)event(TOS_KEY_OK);
    if(s_loops==3)event(TOS_KEY_DOWN);
    if(s_loops==4)event(TOS_KEY_OK);
    if(s_loops==5)event(TOS_KEY_BACK);
    if(s_loops==6)event(TOS_KEY_RIGHT);
    if(s_loops==7)event(TOS_KEY_OK);
    if(s_loops==8)event(TOS_KEY_OK);
    if(s_loops==9){
      assert(s_receiver.is_paused && s_receiver.zoom_index==1 && s_receiver.pan_x==125);
      assert(s_receiver.revision==3);
      uint8_t input[16]={1,0,0,0};
      assert(call(0,input,4)==0);
      assert(call(1,input,16)==SCREENVIEW_BUSY);
      event(TOS_KEY_BACK);
    }
  }
  if((s_mode==TEST_STALE || s_mode==TEST_LIGHT) && s_loops==270){
    assert(s_is_stale && s_snapshot_id==1);event(TOS_KEY_BACK);
  }
}
static const tos_ui_api_t UI={.canvas_begin=mock_begin,.canvas_blit=mock_blit,.canvas_end=mock_end,
                              .get_theme=mock_theme,.poll_event=mock_event};
static const tos_api_t API={.abi_major=1,.abi_minor=30,.mem_alloc=mock_alloc,.mem_free=mock_free,
  .log=mock_log,.should_stop=mock_stop,.resource_lost=mock_resource_lost,.delay_ms=mock_delay,.ui=&UI,
  .host_link_register=mock_register,.host_link_unregister=mock_unregister};
static void reset(int mode) {
  s_mode=mode;s_alloc_failure=s_registration_failure=s_theme_failure=s_canvas_failure=0;
  s_alloc_calls=s_frees=s_loops=s_draws=s_unregisters=s_closes=0;
  s_registered=s_theme_changed=false;s_event.key=0;
  memset(s_allocations,0,sizeof(s_allocations));
}
int main(int argc,char **argv){
  s_preview_dir=argc>1?argv[1]:NULL;
  reset(TEST_NORMAL);assert(app_main(&API, 0, NULL)==0);
  assert(s_alloc_calls==4 && s_frees==4 && s_unregisters==1 && s_closes==1 && s_draws>=5);
  reset(TEST_STALE);assert(app_main(&API, 0, NULL)==0);assert(s_frees==4 && s_draws>=7);
  reset(TEST_RESOURCE_LOST);assert(app_main(&API, 0, NULL)==0);
  assert(s_loops==2 && s_draws==2 && s_frees==4 && s_unregisters==1 && s_closes==1);
  reset(TEST_LIGHT);assert(app_main(&API, 0, NULL)==0);assert(s_theme_changed && s_frees==4);
  reset(TEST_DRAW_FAIL);assert(app_main(&API, 0, NULL)==-1);assert(s_draws==5 && s_frees==4 && s_unregisters==1);
  for(int fail=1;fail<=4;fail++){
    reset(TEST_NORMAL);s_alloc_failure=fail;assert(app_main(&API, 0, NULL)==-1);
    assert(s_frees==3 && !s_registered && s_closes==0);
  }
  reset(TEST_NORMAL);s_registration_failure=1;assert(app_main(&API, 0, NULL)==-1);
  assert(s_frees==4 && s_unregisters==0 && s_closes==1);
  reset(TEST_NORMAL);s_theme_failure=1;assert(app_main(&API, 0, NULL)==-1);assert(s_frees==4 && s_closes==0);
  reset(TEST_NORMAL);s_canvas_failure=1;assert(app_main(&API, 0, NULL)==-1);assert(s_frees==4 && s_closes==0);
  reset(TEST_UNREGISTER_FAIL);assert(app_main(&API, 0, NULL)==-1);assert(s_frees==0 && s_registered);
  s_registered=false;for(unsigned i=0;i<8;i++)if(s_allocations[i]!=NULL)mock_free(s_allocations[i]);
  reset(TEST_NORMAL);tos_api_t old=API;old.abi_minor=29;
  assert(app_main(&old, 0, NULL)==-1 && s_alloc_calls==0);
  puts("PASS app: BACK/menu/pause/zoom/pan, theme switch, stale, periodic repaint, resource preemption, busy, 4 allocation failures, register/display failures, deferred cleanup, ABI gate");
  return 0;
}
