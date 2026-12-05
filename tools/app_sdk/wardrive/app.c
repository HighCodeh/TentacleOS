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

#include "tos_api.h"
#define WIDTH 240
#define HEIGHT 320
#define ASCII_FIRST 32U
#define ASCII_LAST 126U
#define COLOR_BLACK 0x000000U
#define COLOR_WHITE 0xF6F2FFU
#define COLOR_DIM 0xAAA1BAU
#define COLOR_PURPLE 0xBD98FFU
#define COLOR_PANEL 0x120B22U
#define COLOR_GRID 0x37234FU
#define COLOR_GREEN 0x64E6ACU
#define COLOR_AMBER 0xFFC45EU
#define COLOR_RED 0xFF668CU
#define REFRESH_MS 100U
#define FULL_REFRESH_TICKS 10U
#define UI_RETRY_LIMIT 5U
typedef struct {int x,y,w,h;} wardview_rect_t;
static const tos_api_t *s_api;
static uint16_t *s_frame,*s_previous;
static bool s_previous_valid,s_menu,s_details,s_exit,s_opened,s_finished;
static unsigned s_band,s_frames,s_refresh_ticks,s_ui_retries,s_ui_timeouts;
static uint32_t s_commands;
static esp_err_t s_error;
static tos_wardrive_snapshot_t s_status;
static bool s_last_fix_valid;
static int32_t s_last_latitude_e7,s_last_longitude_e7;
static uint16_t s_last_hdop_tenth;
static const char HEX[]="0123456789ABCDEF";
void *memcpy(void *dst,const void *src,size_t n){volatile uint8_t *d=dst;const volatile uint8_t *s=src;for(size_t i=0;i<n;i++)d[i]=s[i];return dst;}
void *memset(void *dst,int value,size_t n){volatile uint8_t *d=dst;for(size_t i=0;i<n;i++)d[i]=value;return dst;}
static bool equal(const char *a,const char *b){while(*a&&*a==*b){a++;b++;}return *a==*b;}
static char *text_add(char *p,const char *s){while(*s)*p++=*s++;*p=0;return p;}
static char *number_add(char *p,uint32_t n){char d[10];unsigned c=0;do{d[c++]='0'+n%10;n/=10;}while(n);while(c)*p++=d[--c];*p=0;return p;}
static char *signed_add(char *p,int n){if(n<0){*p++='-';n=-n;}return number_add(p,(unsigned)n);}
#include "drawing.h"
static void clipped(int x,int y,unsigned size,const char *text,int width) {
 char out[64];unsigned n=0;
 while(text[n]&&n<sizeof(out)-4){out[n]=((unsigned char)text[n]>=32&&(unsigned char)text[n]<127)?text[n]:'?';out[++n]=0;if(text_width(size,out)>width-10){out[--n]=0;text_add(out+n,"..");break;}}
 if(!n)out[0]=0;
 label(x,y,size,out);
}
static const char *band_name(void) {return s_band==1?"2.4 GHz":s_band==2?"5 GHz":"2.4 + 5 GHz";}
static void footer(const char *left,const char *ok,const char *back) {
 const char *words[]={left,ok,back};
 for(unsigned i=0;i<3;i++){int x=6+(int)i*78;card((wardview_rect_t){x,290,73,25},i==1);ink(i==1?COLOR_WHITE:COLOR_PURPLE);label(x+(73-text_width(12,words[i]))/2,295,12,words[i]);}
}
static void metric(int x,const char *name,uint32_t value,uint32_t color) {
 card((wardview_rect_t){x,61,108,52},false);ink(COLOR_DIM);label(x+9,66,12,name);
 char text[16];number_add(text,value);ink(color);label(x+9,81,24,text);
}
static void heading(void) {
 for(int y=0;y<35;y++)box((wardview_rect_t){0,y,WIDTH,1},blend(0x37135D,COLOR_BLACK,(unsigned)y*255/35),0);
 ink(COLOR_WHITE);label(9,3,24,"Wardrive");
 box((wardview_rect_t){183,8,49,20},COLOR_GRID,6);ink(COLOR_PURPLE);label(191,11,12,"USB");
 const char *state=s_status.stopping?"SAVING":s_error||s_status.radio_error?"ERROR":s_status.running?(s_status.paused?"PAUSED":"SCANNING"):s_finished?"FINISHED":"READY";
 ink(s_error||s_status.radio_error?COLOR_RED:s_status.running?COLOR_GREEN:COLOR_PURPLE);label(9,39,12,state);
 ink(COLOR_DIM);label(WIDTH-9-text_width(12,band_name()),39,12,band_name());
}
static void coordinates(int y,int32_t value) {
 char text[32],*p=text;
 if(value<0){*p++='-';value=-value;}
 p=number_add(p,(uint32_t)value/10000000);*p++='.';
 uint32_t decimals=((uint32_t)value%10000000)/100;
 for(unsigned div=10000;div;div/=10){*p++='0'+decimals/div;decimals%=div;}*p=0;
 label(16,y,15,text);
}
static void dashboard(void) {
 metric(8,"NETWORKS",s_status.unique,COLOR_PURPLE);metric(124,"SAVED",s_status.saved,s_status.storage_error?COLOR_RED:COLOR_GREEN);
 card((wardview_rect_t){8,119,224,91},false);ink(COLOR_DIM);label(16,125,12,"STRONGEST / LAST SCAN");
 for(unsigned i=0;i<TOS_WARDRIVE_ROWS;i++) {
  const tos_wardrive_row_t *r=&s_status.rows[i];int y=144+(int)i*15;
  ink(COLOR_WHITE);clipped(16,y,12,r->ssid[0]?r->ssid:i?"--":"Waiting for scan",153);
  if(r->ssid[0]){char text[12];signed_add(text,r->rssi);ink(r->rssi>=-60?COLOR_GREEN:r->rssi>=-75?COLOR_AMBER:COLOR_RED);label(225-text_width(12,text),y,12,text);}
 }
 card((wardview_rect_t){8,216,224,66},false);
 const char *gps=s_finished?(s_status.located?"GPS RECORDED":s_last_fix_valid?"GPS FIX RECEIVED":"NO GPS POSITION"):s_status.has_fix?"GPS FIX":s_status.gps_error?"GPS ERROR":s_status.gps_online?"FINDING SATELLITES":"GPS USB";
 ink((s_finished?s_status.located!=0:s_status.has_fix)?COLOR_GREEN:s_status.gps_error?COLOR_RED:COLOR_PURPLE);label(16,222,12,gps);
 char text[32],*p;
 if(s_finished){p=number_add(text,s_status.located);text_add(p," loc");}
 else {p=number_add(text,s_status.satellites);p=text_add(p,"/");number_add(p,s_status.visible);}
 ink(COLOR_DIM);label(224-text_width(12,text),222,12,text);
 const char *hint=s_status.stopping?"Saving and stopping USB...":s_finished?(s_status.buffered?"Unsaved records / RIGHT info":"Session stored on microSD"):s_status.gps_error?"Press RIGHT for details":s_status.usb_state==1?"Swap Mac cable for USB GPS":s_status.has_fix?"Position linked to observations":s_status.gps_online?"Use outside / near a window":s_status.running?"Connect your u-blox USB GPS":"Press OK to begin";
 ink(COLOR_WHITE);clipped(16,243,12,hint,207);
 p=number_add(text,s_status.elapsed_s/60);*p++=':';*p++='0'+s_status.elapsed_s%60/10;*p++='0'+s_status.elapsed_s%10;*p=0;
 ink(COLOR_DIM);label(16,263,12,text);ink(s_status.storage_ok?COLOR_GREEN:s_status.storage_error?COLOR_RED:COLOR_DIM);
 const char *sd=s_status.storage_error?"SD ERROR":s_status.storage_ok?"SD OK":"microSD";label(224-text_width(12,sd),263,12,sd);
 footer(s_status.running?"< Info":"< Setup",s_status.stopping?"Wait":s_status.running?(s_status.paused?"OK Resume":"OK Pause"):"OK Start",s_status.running?"BACK Save":"BACK Exit");
}
static void settings(void) {
 card((wardview_rect_t){8,64,224,60},true);ink(COLOR_DIM);label(18,73,12,"WI-FI BAND");ink(COLOR_WHITE);label(18,94,15,band_name());
 card((wardview_rect_t){8,135,224,96},false);ink(COLOR_PURPLE);label(18,145,15,"USB GPS / u-blox 7");ink(COLOR_DIM);label(18,173,12,"Auto reconnect");label(18,193,12,"Locations saved as JSONL");label(18,211,12,"No fix = no invented position");
 ink(COLOR_DIM);centered(250,12,"Connect the GPS after starting");footer("< > Band","OK Change","BACK Done");
}
static void pair(int y,const char *name,uint32_t value) {char text[20];number_add(text,value);ink(COLOR_DIM);label(16,y,12,name);ink(COLOR_WHITE);label(223-text_width(12,text),y,12,text);}
static void details(void) {
 bool last=s_finished&&s_last_fix_valid;
 const char *title=last?"LAST GPS POSITION":s_finished&&s_status.located?"GPS POSITIONS RECORDED":s_status.has_fix?"VALID GPS POSITION":"NO CURRENT GPS FIX";
 card((wardview_rect_t){8,62,224,104},false);ink(COLOR_PURPLE);label(16,69,12,title);
 if(last||s_status.has_fix){ink(COLOR_WHITE);coordinates(91,last?s_last_latitude_e7:s_status.latitude_e7);coordinates(113,last?s_last_longitude_e7:s_status.longitude_e7);pair(143,"HDOP x10",last?s_last_hdop_tenth:s_status.hdop_tenth);}
 else {ink(s_status.gps_error||s_error?COLOR_RED:COLOR_DIM);if(s_finished)wrapped_detail(91,"Session ended / USB released");else if(s_error){char err[32];number_add(text_add(err,"Start error: "),(uint32_t)s_error);wrapped_detail(91,err);}else wrapped_detail(91,s_status.detail[0]?s_status.detail:"Waiting for USB GPS data");}
 pair(176,"Scan cycles",s_status.cycles);pair(194,"NMEA bytes",s_status.gps_bytes);pair(212,"Located records",s_status.located);pair(230,"Pending save",s_status.buffered);
 char text[48],*p=text_add(text,"Errors W/G/S: ");p=number_add(p,s_status.scan_errors);p=text_add(p,"/");p=number_add(p,s_status.checksum_errors);p=text_add(p,"/");number_add(p,s_status.storage_errors);
 ink(COLOR_DIM);label(16,253,12,text);
 footer("< Overview",s_status.stopping?"Wait":s_status.running?(s_status.paused?"OK Resume":"OK Pause"):"OK Start","BACK Done");
}
static void render(void) {memset(s_frame,0,WIDTH*HEIGHT*2);heading();if(s_menu)settings();else if(s_details)details();else dashboard();}
static void input(const tos_ui_event_t *event) {
 if(event->action!=TOS_KEY_PRESS)return;
 unsigned key=event->key;
 if(key==TOS_KEY_BACK){if(s_menu||s_details){s_menu=s_details=false;return;}if(s_status.stopping)return;if(s_opened){s_error=s_api->wardrive->stop();if(s_error==ESP_OK)s_status.stopping=true;}else s_exit=true;return;}
 if(s_status.stopping)return;
 if(s_menu){if(key==TOS_KEY_LEFT)s_band=(s_band+2)%3;else if(key==TOS_KEY_RIGHT||key==TOS_KEY_OK)s_band=(s_band+1)%3;return;}
 if(key==TOS_KEY_LEFT){if(s_opened||s_details)s_details=!s_details;else s_menu=true;return;}
 if(key==TOS_KEY_RIGHT){s_details=!s_details;return;}
 if(key==TOS_KEY_OK){if(s_opened)s_error=s_api->wardrive->pause(!s_status.paused);else {s_error=s_api->wardrive->start((uint8_t)s_band);if(s_error==ESP_OK){memset(&s_status,0,sizeof(s_status));s_status.running=true;s_opened=true;s_finished=false;s_last_fix_valid=false;}}}
}
static void accept_snapshot(const tos_wardrive_snapshot_t *next) {
 s_status=*next;
 if(next->has_fix){s_last_fix_valid=true;s_last_latitude_e7=next->latitude_e7;s_last_longitude_e7=next->longitude_e7;s_last_hdop_tenth=next->hdop_tenth;}
 if(!next->running){s_opened=false;s_finished=true;}
}
static void export_frame(void) {
  s_api->log(TOS_LOG_INFO,"Wardrive","WARDRIVE_APP FRAME_BEGIN 240 320 RGB565_RLE_HEX\n");
  for (unsigned y = 0; y < HEIGHT && !s_api->should_stop() && !s_api->resource_lost(); y++) {
    char row[WIDTH * 6 + 1], *out = row;
    for (unsigned x = 0; x < WIDTH;) {
      uint16_t color = s_frame[y * WIDTH + x]; unsigned count = 1;
      while (x + count < WIDTH && count < 255 && s_frame[y * WIDTH + x + count] == color) count++;
      *out++ = HEX[count >> 4]; *out++ = HEX[count & 15];
      for (int shift = 12; shift >= 0; shift -= 4) *out++ = HEX[(color >> shift) & 15];
      x += count;
    }
    *out = 0; s_api->log(TOS_LOG_INFO,"Wardrive","ROW %u %s\n",y,row);
    s_api->yield();
  }
  s_api->log(TOS_LOG_INFO,"Wardrive","WARDRIVE_APP FRAME_END\n");
}

static int console(int argc,char **argv) {
 unsigned bit=argc==2&&equal(argv[1],"frame")?2:argc==1||(argc==2&&equal(argv[1],"status"))?1:0;
 if(!bit)return 1;
 __atomic_fetch_or(&s_commands,bit,__ATOMIC_RELAXED);return 0;
}
int app_main(const tos_api_t *api,int argc,char **argv) {
 (void)argc;(void)argv;
 if(!api||api->abi_major!=1||api->abi_minor<26||!api->wardrive||!api->ui)return 1;
 s_api=api;int result=1;bool canvas=false,registered=false;
 s_frame=api->mem_alloc(WIDTH*HEIGHT*2);s_previous=api->mem_alloc(WIDTH*HEIGHT*2);
 if(!s_frame||!s_previous)goto cleanup;
 int32_t w=0,h=0;if(api->ui->canvas_begin(&w,&h)!=ESP_OK)goto cleanup;canvas=true;
 if(w!=WIDTH||h!=HEIGHT)goto cleanup;
 if(api->console_register("wardview","Wardrive status | frame",console)!=ESP_OK)goto cleanup;
 registered=true;
 while(!s_exit&&!api->should_stop()&&!api->resource_lost()) {
  tos_ui_event_t event;while(api->ui->poll_event(&event))input(&event);
  if(s_opened){tos_wardrive_snapshot_t next;s_error=api->wardrive->get(&next);if(s_error==ESP_OK)accept_snapshot(&next);}
  render();
  esp_err_t draw_error=present();
  if(draw_error==ESP_ERR_TIMEOUT){
   s_ui_timeouts++;
   if(++s_ui_retries>=UI_RETRY_LIMIT){api->log(TOS_LOG_ERROR,"Wardrive","Display unavailable after %u retries\n",s_ui_retries);goto cleanup;}
  }else if(draw_error!=ESP_OK){api->log(TOS_LOG_ERROR,"Wardrive","Display error %d\n",draw_error);goto cleanup;}
  else s_ui_retries=0;
  unsigned commands=__atomic_exchange_n(&s_commands,0,__ATOMIC_RELAXED);
  if(commands&1)api->log(TOS_LOG_INFO,"Wardrive","WARDVIEW vertical=1 running=%u fix=%u menu=%u details=%u error=%d frames=%u ui_timeouts=%u located=%u last_fix=%u\n",s_status.running,s_status.has_fix,s_menu,s_details,s_error,s_frames,s_ui_timeouts,s_status.located,s_last_fix_valid);
  if(commands&2)export_frame();
  api->delay_ms(REFRESH_MS);
 }
 result=0;
cleanup:
 if(registered)api->console_unregister("wardview");
 if(s_opened){api->wardrive->stop();while(api->wardrive->get(&s_status)==ESP_OK&&s_status.running)api->delay_ms(REFRESH_MS);}
 if(canvas)api->ui->canvas_end();
 if(s_previous)api->mem_free(s_previous);
 if(s_frame)api->mem_free(s_frame);
 return result;
}
