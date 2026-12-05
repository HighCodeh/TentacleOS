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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef memcpy
#undef memset
#define memcpy nrfview_test_memcpy
#define memset nrfview_test_memset
#include "app.c"
#undef memcpy
#undef memset

static uint8_t regs[32][5];
static bool missing, timed_out, is_ce, no_memory, revoked, stopping, force_open_failure, broken_config, blit_failure;
static unsigned slept, ce_edges, frames, closes, deregisters, polls, payload_reads;
static bool present_packet;
static uint16_t panel[WIDTH*HEIGHT];
static esp_err_t fake_transfer(uint32_t session,const uint8_t *tx,uint8_t *rx,size_t n) {
  assert(session==1 && n<=33 && n>0);
  if(timed_out)return ESP_ERR_TIMEOUT;
  memset(rx,0,n);rx[0]=0x0E;
  if(missing){memset(rx,255,n);return ESP_OK;}
  uint8_t reg=tx[0]&31;
  if(tx[0]<32) {
    if(reg==REG_RPD){assert(!is_ce && slept>=DWELLS[s_dwell]);rx[1]=regs[REG_CHANNEL][0]==37;}
    else if(reg==REG_FIFO)rx[1]=present_packet?0:1;
    else if(reg==REG_CONFIG && broken_config)rx[1]=0;
    else for(size_t i=1;i<n;i++)rx[i]=regs[reg][i-1];
  } else if((tx[0]&0xE0)==CMD_WRITE) {
    assert(!is_ce || reg==REG_STATUS);
    if(reg==REG_CONFIG)assert(tx[1]==CONFIG_OFF || tx[1]==CONFIG_RX);
    if(reg==REG_EN_AA)assert(tx[1]==0);
    if(reg==REG_SETUP)assert((tx[1]&0x90)==0); /* no continuous carrier / PLL lock */
    for(size_t i=1;i<n;i++)regs[reg][i-1]=tx[i];
  } else if(tx[0]==CMD_PAYLOAD) {
    assert(n==(size_t)PAYLOADS[s_payload]+1);present_packet=false;payload_reads++;
    for(size_t i=1;i<n;i++)rx[i]=(uint8_t)(i+payload_reads);
  } else assert(tx[0]==CMD_FLUSH_RX || tx[0]==CMD_FLUSH_TX);
  return ESP_OK;
}
static esp_err_t fake_gpio(uint32_t session,uint8_t pin,bool high) {
  assert(session==1 && pin==CE_PIN);is_ce=high;
  if(high){assert(regs[REG_CONFIG][0]==CONFIG_RX && regs[REG_EN_AA][0]==0);ce_edges++;slept=0;}
  return ESP_OK;
}
static esp_err_t fake_open(const tos_header_spi_config_t *cfg,uint32_t *session) {
  assert(cfg->clock_hz==SPI_HZ && cfg->cs_pin==9 && cfg->control_pin==7);
  if(force_open_failure)return ESP_ERR_INVALID_STATE;
  *session=1;return ESP_OK;
}
static esp_err_t fake_close(uint32_t session){assert(session==1);closes++;assert(!is_ce);return ESP_OK;}
static void fake_delay(uint32_t ms){slept+=ms;}
static void fake_log(tos_log_level_t level,const char *tag,const char *fmt,...){(void)level;(void)tag;(void)fmt;}
static esp_err_t fake_led(uint8_t r,uint8_t g,uint8_t b){(void)r;(void)g;(void)b;return ESP_OK;}
static void *fake_alloc(size_t n){return no_memory?NULL:malloc(n);}
static int fake_stop(void){return stopping;}
static int fake_lost(void){return revoked;}
static void fake_yield(void){}
static esp_err_t fake_begin(int32_t *w,int32_t *h){*w=240;*h=320;return ESP_OK;}
static void fake_end(void){}
static esp_err_t fake_blit(const void *src,int32_t x,int32_t y,int32_t w,int32_t h){
  assert(src && x>=0 && y>=0 && w>0 && h>0 && x+w<=WIDTH && y+h<=HEIGHT);
  frames++;revoked=true;
  if(blit_failure)return ESP_FAIL;
  for(int row=0;row<h;row++)memcpy(panel+(y+row)*WIDTH+x,(const uint16_t*)src+row*w,(size_t)w*2);
  return ESP_OK;
}
static int fake_poll(tos_ui_event_t *out){(void)out;polls++;return 0;}
static esp_err_t fake_register(const char *name,const char *help,int(*fn)(int,char**)){assert(equal(name,"nrfview") && help && fn);return ESP_OK;}
static esp_err_t fake_unregister(const char *name){assert(equal(name,"nrfview"));deregisters++;return ESP_OK;}
static const tos_header_api_t HEADER={.spi_open=fake_open,.spi_transfer=fake_transfer,.gpio_write=fake_gpio,.close=fake_close};
static const tos_ui_api_t UI={.canvas_begin=fake_begin,.canvas_end=fake_end,.canvas_blit=fake_blit,.poll_event=fake_poll};
static const tos_api_t API={.abi_major=1,.abi_minor=24,.header=&HEADER,.ui=&UI,.log=fake_log,.led_set=fake_led,
  .mem_alloc=fake_alloc,.mem_free=free,.delay_ms=fake_delay,.should_stop=fake_stop,.resource_lost=fake_lost,.yield=fake_yield,
  .console_register=fake_register,.console_unregister=fake_unregister};

static void press(uint8_t key){
  if(s_landscape) {
    if(key==TOS_KEY_UP)key=TOS_KEY_RIGHT;
    else if(key==TOS_KEY_RIGHT)key=TOS_KEY_DOWN;
    else if(key==TOS_KEY_DOWN)key=TOS_KEY_LEFT;
    else if(key==TOS_KEY_LEFT)key=TOS_KEY_UP;
  }
  tos_ui_event_t e={key,TOS_KEY_PRESS};input(&e);
}
static void ppm(const char *dir,const char *name) {
  char path[1024];snprintf(path,sizeof(path),"%s/%s-%s.ppm",dir,name,s_landscape?"landscape":"portrait");FILE *f=fopen(path,"wb");assert(f);
  render();fprintf(f,"P6\n%d %d\n255\n",view_width(),view_height());
  for(int y=0;y<view_height();y++)for(int x=0;x<view_width();x++){uint32_t c=unpack(s_frame[frame_index(x,y)]);uint8_t rgb[]={c>>16,c>>8,c};assert(fwrite(rgb,1,3,f)==3);}
  assert(fclose(f)==0);
}
int main(int argc,char **argv) {
  s_api=&API;s_data=calloc(1,sizeof(*s_data));s_frame=calloc(WIDTH*HEIGHT,2);assert(s_data && s_frame);
  missing=true;assert(initialize()==ESP_ERR_NOT_FOUND && !s_ready && !is_ce);
  missing=false;assert(initialize()==ESP_OK && s_ready && !is_ce);
  for(unsigned i=0;i<CHANNELS*20;i++)assert(sample()==ESP_OK);
  assert(s_data->sweeps==20 && s_data->history_count==WINDOW && ce_edges==CHANNELS*20 && !is_ce);
  for(unsigned ch=0;ch<CHANNELS;ch++)assert(activity(ch)==(ch==37?100:0));
  unsigned sample_count=s_data->samples;
  press(TOS_KEY_OK);assert(s_paused && !is_ce && s_data->samples==sample_count);
  press(TOS_KEY_OK);assert(!s_paused);
  press(TOS_KEY_UP);assert(s_view==VIEW_CHANNEL);s_marker=37;apply();
  for(unsigned i=0;i<WINDOW*3;i++)assert(sample()==ESP_OK);
  assert(s_data->focus_count==3 && s_data->focus[2]==100);
  press(TOS_KEY_RIGHT);assert(s_marker==38 && !s_data->focus_count);
  press(TOS_KEY_UP);assert(s_view==VIEW_PACKETS && is_ce);
  for(unsigned i=0;i<20;i++){present_packet=true;assert(receive()==ESP_OK);}
  assert(s_data->packets==20 && s_data->packet_count==PACKETS && payload_reads==20);
  for(unsigned i=0;i<20;i++)press(TOS_KEY_LEFT);assert(s_packet_offset==PACKETS-1);
  press(TOS_KEY_DOWN);assert(s_settings && !is_ce);
  s_setting=4;press(TOS_KEY_OK);assert(s_edit_address);
  uint8_t old=s_address[0];press(TOS_KEY_UP);press(TOS_KEY_BACK);assert(!s_edit_address && s_address[0]==old);
  press(TOS_KEY_OK);press(TOS_KEY_UP);press(TOS_KEY_OK);assert(!s_edit_address && s_address[0]!=old && !s_data->packets);
  press(TOS_KEY_BACK);assert(!s_settings && is_ce);
  timed_out=true;assert(receive()==ESP_ERR_TIMEOUT);fail(ESP_ERR_TIMEOUT);assert(!s_ready && !is_ce);
  timed_out=false;assert(!s_session);assert(initialize()==ESP_OK);
  broken_config=true;present_packet=true;assert(receive()==ESP_ERR_NOT_FOUND && payload_reads==20);broken_config=false;
  if(argc>1) for(unsigned orientation=0;orientation<2;orientation++) {
    s_landscape=orientation; s_ready=true;
    s_view=VIEW_BAND;s_settings=false;s_paused=false;s_marker=37;clear_data();
    s_data->history_count=WINDOW;s_data->water_count=WATER_ROWS;
    for(unsigned ch=0;ch<CHANNELS;ch++) {
      unsigned distance=ch>37?ch-37:37-ch;
      s_data->sum[ch]=distance<8?WINDOW-distance:ch>62&&ch<77?3:0;
      s_data->peak[ch]=activity(ch);
      for(unsigned row=0;row<WATER_ROWS;row++)s_data->water[row][ch]=activity(ch)*(50+row%7*7)/100;
    }
    ppm(argv[1],"band");s_view=VIEW_CHANNEL;s_data->focus_count=FOCUS_POINTS;
    for(unsigned i=0;i<FOCUS_POINTS;i++)s_data->focus[i]=i*17%100;
    ppm(argv[1],"channel");s_view=VIEW_PACKETS;s_data->packets=27;s_data->packet_count=8;ppm(argv[1],"packets");
    s_settings=true;s_setting=0;ppm(argv[1],"settings");s_setting=7;ppm(argv[1],"settings-bottom");
    s_edit_address=true;ppm(argv[1],"address");s_edit_address=false;s_settings=false;s_ready=false;ppm(argv[1],"error");
  }
  s_landscape=false;s_ready=true;s_settings=true;s_setting=7;
  press(TOS_KEY_OK);assert(s_landscape && view_width()==320 && view_height()==240);
  press(TOS_KEY_OK);assert(!s_landscape && view_width()==240 && view_height()==320);
  assert(frame_index(0,0)==0);s_landscape=true;
  assert(frame_index(0,0)==239 && frame_index(319,239)==319*240);
  s_previous=calloc(WIDTH*HEIGHT,2);assert(s_previous);s_previous_valid=false;
  render();assert(present()==ESP_OK && memcmp(panel,s_frame,sizeof(panel))==0);
  unsigned before_frames=frames;assert(present()==ESP_OK && frames==before_frames);
  pixel(319,239,COLOR_RED);assert(present()==ESP_OK && frames==before_frames+1 && memcmp(panel,s_frame,sizeof(panel))==0);
  pixel(0,0,COLOR_CYAN);assert(present()==ESP_OK && memcmp(panel,s_frame,sizeof(panel))==0);
  s_landscape=false;render();assert(present()==ESP_OK && memcmp(panel,s_frame,sizeof(panel))==0);
  free(s_previous);free(s_data);free(s_frame);frames=0;
  s_session=0;closes=0;s_view=VIEW_BAND;s_settings=s_edit_address=s_paused=s_exit=false;revoked=false;
  assert(app_main(&API,0,NULL)==0 && frames==1 && closes==1 && deregisters==1 && !is_ce);
  s_session=0;revoked=false;blit_failure=true;
  assert(app_main(&API,0,NULL)==1 && closes==2 && deregisters==2 && !is_ce);blit_failure=false;
  s_session=0;revoked=false;force_open_failure=true;
  assert(app_main(&API,0,NULL)==0 && !s_ready && closes==2 && deregisters==3 && !is_ce);force_open_failure=false;
  s_session=0;revoked=false;no_memory=true;assert(app_main(&API,0,NULL)==1);no_memory=false;
  puts("PASS: RX-only registers, RPD dwell/window, bounds, pause, address editing, faults, memory failure, display-preemption cleanup and production rendering");
  return 0;
}
