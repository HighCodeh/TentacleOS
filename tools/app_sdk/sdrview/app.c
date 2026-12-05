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
#define WATER_ROWS 64U
#define SETTINGS_COUNT 11U
#define ASCII_FIRST 32U
#define ASCII_LAST 126U
#define COLOR_BLACK 0x000000U
#define COLOR_WHITE 0xF6F2FFU
#define COLOR_DIM 0xA5A0B5U
#define COLOR_PURPLE 0xBC8CFFU
#define COLOR_PANEL 0x120B22U
#define COLOR_GRID 0x271A3BU
#define COLOR_CYAN 0x4DE4E5U
#define COLOR_AMBER 0xFFC45EU
#define COLOR_RED 0xFF567DU
typedef struct {int x,y,w,h;} sdrview_rect_t;
static const tos_api_t *s_api;
static uint16_t *s_frame,*s_previous;
static uint8_t *s_water;
static unsigned s_water_head,s_water_count,s_setting,s_step=2,s_gain,s_frames;
static uint32_t s_commands,s_sequence,s_edit_frequency;
static bool s_landscape=true,s_previous_valid,s_menu,s_exit,s_hold,s_edit,s_reconfigure;
static unsigned s_digit=5;
static esp_err_t s_error;
static tos_sdr_snapshot_t s_status;
static tos_sdr_config_t s_config={.frequency_hz=100800000,.sample_rate=1024000,.automatic_gain=true,.squelch_dbfs=-120,.volume=60};
static const uint32_t STEPS[]={1000,10000,100000,1000000,10000000};
static const uint32_t RATES[]={240000,1024000,2048000};
static const char *const MODES[]={"Spectrum","WFM mono","NFM","AM"};
static const char *const NAMES[]={"Frequency","Tune step","Span","Mode","Tuner gain","Audio level","Squelch","Correction","Display","USB diagnostic","Restart receiver"};
static const char HEX[]="0123456789ABCDEF";
void *memcpy(void *dst,const void *src,size_t n){volatile uint8_t *d=dst;const volatile uint8_t *s=src;for(size_t i=0;i<n;i++)d[i]=s[i];return dst;}
void *memset(void *dst,int value,size_t n){volatile uint8_t *d=dst;for(size_t i=0;i<n;i++)d[i]=value;return dst;}
static bool equal(const char *a,const char *b){while(*a&&*a==*b){a++;b++;}return *a==*b;}
static char *text_add(char *p,const char *s){while(*s)*p++=*s++;*p=0;return p;}
static char *number_add(char *p,uint32_t n){char d[10];unsigned c=0;do{d[c++]='0'+n%10;n/=10;}while(n);while(c)*p++=d[--c];*p=0;return p;}
static char *signed_add(char *p,int n){if(n<0){*p++='-';n=-n;}return number_add(p,(unsigned)n);}
static void frequency(char *p,uint32_t hz){p=number_add(p,hz/1000000);*p++='.';unsigned f=hz%1000000;for(unsigned d=100000;d>=1000;d/=10){*p++='0'+f/d;f%=d;}*p=0;}
#include "drawing.h"
static uint32_t heat(unsigned v) {
 static const uint32_t stops[]={0x000008,0x21124D,0x6E32BF,0xCA64F1,0x50DBEA,0xFFF1B8};
 if(v>=255)return stops[5];
 unsigned n=v/51;return blend(stops[n],stops[n+1],v%51*5);
}
static unsigned intensity(int db){int n=(db+900)*255/800;return n<0?0:n>255?255:(unsigned)n;}
static void footer(const char *a,const char *b,const char *c) {
 const char *items[]={a,b,c};int step=(view_width()-9)/3,y=view_height()-29;
 for(int i=0;i<3;i++){sdrview_rect_t r={7+i*step,y,step-5,23};card(r,i==1);ink(i==1?COLOR_WHITE:COLOR_PURPLE);label(r.x+(r.w-text_width(12,items[i]))/2,y+3,12,items[i]);}
}
static void heading(void) {
 for(int y=0;y<29;y++)box((sdrview_rect_t){0,y,view_width(),1},blend(0x37135D,COLOR_BLACK,(unsigned)y*255/29),0);
 ink(COLOR_WHITE);label(9,2,24,"SDR");ink(COLOR_PURPLE);label(62,9,12,s_menu?"SETTINGS":s_status.identity.tuner[0]?s_status.identity.tuner:"USB RECEIVER");
 const char *state=s_status.state==4?(s_hold?"HOLD":"LIVE"):s_status.state==6?"ERROR":"USB";
 box((sdrview_rect_t){view_width()-51,4,44,20},0x2C1742,6);ink(s_status.state==6?COLOR_RED:COLOR_PURPLE);label(view_width()-46,6,12,state);
}
static void value(unsigned index,char *out) {
 char *p=out;
 switch(index) {
 case 0:frequency(out,s_config.frequency_hz);while(*p)p++;text_add(p," MHz");break;
 case 1:p=number_add(p,STEPS[s_step]/1000);text_add(p," kHz");break;
 case 2:p=number_add(p,(s_config.mode?240000:s_config.sample_rate)/1000);text_add(p," kHz");break;
 case 3:text_add(p,MODES[s_config.mode]);break;
 case 4:if(s_config.automatic_gain){text_add(p,"Automatic");break;}p=signed_add(p,s_config.gain_tenth_db);text_add(p," /10 dB");break;
 case 5:p=number_add(p,s_config.volume);text_add(p,"%");break;
 case 6:if(s_config.squelch_dbfs==-120)text_add(p,"Off");else{p=signed_add(p,s_config.squelch_dbfs);text_add(p," dBFS");}break;
 case 7:p=signed_add(p,s_config.ppm);text_add(p," ppm");break;
 case 8:text_add(p,s_landscape?"Landscape":"Portrait");break;
 case 9:text_add(p,s_config.test_pattern?"Counter test (no RF)":"Off / receive RF");break;
 default:text_add(p,"Press OK");break;
 }
}
static void menu(void) {
 unsigned visible=s_landscape?4:5,first=s_setting>=visible?s_setting-visible+1:0;
 int top=36,row=s_landscape?41:48;
 for(unsigned i=0;i<visible&&first+i<SETTINGS_COUNT;i++) {
  unsigned index=first+i;int y=top+(int)i*row;
  card((sdrview_rect_t){8,y,view_width()-25,row-3},index==s_setting);
  ink(COLOR_DIM);label(17,y+2,12,NAMES[index]);char text[64];value(index,text);
  ink(index==s_setting?COLOR_WHITE:COLOR_PURPLE);label(17,y+17,15,text);
 }
 int track=(int)visible*row-4;box((sdrview_rect_t){view_width()-10,top,2,track},COLOR_GRID,0);
 box((sdrview_rect_t){view_width()-12,top+(int)s_setting*(track-16)/(SETTINGS_COUNT-1),6,16},COLOR_PURPLE,3);
 footer("< > change","OK select","BACK done");
}
static void editor(void) {
 ink(COLOR_DIM);centered(54,15,"Frequency in Hz");
 char text[11];uint32_t n=s_edit_frequency;for(int i=9;i>=0;i--){text[i]='0'+n%10;n/=10;}text[10]=0;
 int step=(view_width()-24)/10,x=12,y=s_landscape?105:142;
 for(unsigned i=0;i<10;i++){if(i==s_digit)box((sdrview_rect_t){x+(int)i*step-1,y-4,step,35},0x542B82,5);char digit[]={text[i],0};ink(i==s_digit?COLOR_WHITE:COLOR_PURPLE);label(x+(int)i*step,y,24,digit);}
 ink(COLOR_DIM);centered(y+49,12,"UP / DOWN changes the digit");
 footer("< > digit","OK tune","BACK cancel");
}
static void band(void) {
 int w=view_width(),plot_x=29,plot_w=w-38,top=s_landscape?90:112,h=s_landscape?49:75;
 char text[64];frequency(text,s_config.frequency_hz);ink(COLOR_WHITE);label(9,32,24,text);
 ink(COLOR_DIM);label(w-39,41,12,"MHz");
 ink(COLOR_PURPLE);label(10,62,12,MODES[s_config.mode]);
 char *p=number_add(text,STEPS[s_step]/1000);text_add(p," kHz step");ink(COLOR_DIM);label(w-10-text_width(12,text),62,12,text);
 if(s_status.state!=4||s_config.test_pattern) {
  int y=s_landscape?98:130;card((sdrview_rect_t){9,y,w-18,s_landscape?88:126},false);
  ink(s_status.state==6?COLOR_RED:COLOR_WHITE);
  const char *title=s_config.test_pattern?"USB counter test":s_status.state==1?"Connect your receiver":s_status.state==6?"Receiver stopped":"Waiting for USB";
  if(s_status.state==6){p=text_add(text,"Error ");number_add(p,s_status.error);title=text;}
  centered(y+9,15,title);ink(COLOR_DIM);
  if(s_status.state==1){centered(y+36,12,"Unplug the Mac cable");centered(y+54,12,"Connect RTL-SDR to High Boy");}
  else if(s_config.test_pattern){p=number_add(text,s_status.pattern_errors);text_add(p," discontinuities");centered(y+36,15,text);p=number_add(text,s_status.bytes_per_second/1000);text_add(p," kB/s");centered(y+58,12,text);}
  else {wrapped_detail(y+32,s_status.detail[0]?s_status.detail:"Connect the USB dongle");}
 } else {
  for(unsigned i=0;i<3;i++) {
   int y=top+(int)i*h/2;box((sdrview_rect_t){plot_x,y,plot_w,1},COLOR_GRID,0);
   ink(COLOR_DIM);label(1,y-6,12,i==0?"-10":i==1?"-50":"-90");
  }
  int16_t peak=-1200;unsigned peak_bin=0;
  for(int x=0;x<plot_w;x++) {
   unsigned bin=(unsigned)x*TOS_SDR_BINS/plot_w;int db=s_status.bins[bin];
   if(db>peak){peak=db;peak_bin=bin;}
   unsigned level=intensity(db);int bar=(int)level*h/255;
   for(int y=0;y<bar;y++)pixel(plot_x+x,top+h-y,blend(0x20113D,heat(level),70+(unsigned)y*185/(unsigned)(bar?bar:1)));
   if(bar)pixel(plot_x+x,top+h-bar,COLOR_PURPLE);
  }
  box((sdrview_rect_t){plot_x+plot_w/2,top,1,h+1},COLOR_CYAN,0);
  int fy=top+h+2;ink(COLOR_DIM);label(plot_x,fy,12,"dBFS");
  p=number_add(text,s_status.actual_rate/1000);text_add(p," kHz span");label(w-9-text_width(12,text),fy,12,text);
  int wy=fy+18,wh=view_height()-wy-48;
  for(int y=0;y<wh;y++)for(int x=0;x<plot_w;x++) {
   unsigned age=(unsigned)y*WATER_ROWS/(unsigned)wh;
   unsigned index=(s_water_head+WATER_ROWS-1-age)%WATER_ROWS;
   pixel(plot_x+x,wy+y,age<s_water_count?heat(s_water[index*TOS_SDR_BINS+(unsigned)x*TOS_SDR_BINS/plot_w]):COLOR_BLACK);
  }
  uint32_t hz=s_status.applied_frequency-s_status.actual_rate/2+(uint64_t)peak_bin*s_status.actual_rate/TOS_SDR_BINS;
  frequency(text,hz);p=text;while(*p)p++;p=text_add(p,"  ");p=signed_add(p,peak/10);text_add(p," dBFS");
  ink(COLOR_DIM);label(9,view_height()-46,12,text);
  if(s_status.clipped_per_mille>10){ink(COLOR_RED);label(w-35,view_height()-46,12,"CLIP");}
 }
 footer("< > tune","OK setup","BACK exit");
}
static void render(void){memset(s_frame,0,WIDTH*HEIGHT*2);heading();if(s_edit)editor();else if(s_menu)menu();else band();}
static void reset_water(void){memset(s_water,0,WATER_ROWS*TOS_SDR_BINS);s_water_head=s_water_count=0;}
static void set_frequency(uint32_t hz) {
 uint32_t lo=s_status.identity.minimum_hz?s_status.identity.minimum_hz:24000000;
 uint32_t hi=s_status.identity.maximum_hz?s_status.identity.maximum_hz:1100000000;
 if(hz<lo||hz>hi)return;
 s_config.frequency_hz=hz;s_reconfigure=true;reset_water();
}
static void change(int direction) {
 switch(s_setting) {
 case 0:s_edit=true;s_edit_frequency=s_config.frequency_hz;return;
 case 1:s_step=(s_step+5+direction)%5;return;
 case 2:{unsigned i=0;while(i<2&&RATES[i]!=s_config.sample_rate)i++;s_config.sample_rate=RATES[(i+3+direction)%3];break;}
 case 3:s_config.mode=(s_config.mode+4+direction)%4;break;
 case 4:if(!s_status.identity.gain_count)return;
  if(s_config.automatic_gain){s_config.automatic_gain=false;s_gain=direction>0?0:s_status.identity.gain_count-1;}
  else {int next=(int)s_gain+direction;if(next<0||next>=s_status.identity.gain_count)s_config.automatic_gain=true;else s_gain=next;}
  s_config.gain_tenth_db=s_status.identity.gains[s_gain];break;
 case 5:{int v=s_config.volume+direction*10;s_config.volume=v<0?0:v>100?100:v;break;}
 case 6:{int v=s_config.squelch_dbfs+direction*5;s_config.squelch_dbfs=v < -120?-120:v>0?0:v;break;}
 case 7:{int v=s_config.ppm+direction;s_config.ppm=v < -200?-200:v>200?200:v;break;}
 case 8:s_landscape=!s_landscape;s_previous_valid=false;return;
 case 9:s_config.test_pattern=!s_config.test_pattern;break;
 case 10:s_api->sdr->stop();s_error=s_api->sdr->start(&s_config);return;
 default:return;
 }
 s_reconfigure=true;reset_water();
}
static void input(tos_ui_event_t *e) {
 if(e->action!=TOS_KEY_PRESS&&e->action!=TOS_KEY_REPEAT)return;
 unsigned k=e->key;
 if(s_landscape){if(k==TOS_KEY_UP)k=TOS_KEY_LEFT;else if(k==TOS_KEY_DOWN)k=TOS_KEY_RIGHT;else if(k==TOS_KEY_LEFT)k=TOS_KEY_DOWN;else if(k==TOS_KEY_RIGHT)k=TOS_KEY_UP;}
 if(s_edit) {
  if(k==TOS_KEY_BACK){s_edit=false;return;}
  if(k==TOS_KEY_OK){set_frequency(s_edit_frequency);s_edit=false;return;}
  if(k==TOS_KEY_LEFT)s_digit=(s_digit+9)%10;
  if(k==TOS_KEY_RIGHT)s_digit=(s_digit+1)%10;
  if(k==TOS_KEY_UP||k==TOS_KEY_DOWN) {
   uint32_t step=1;for(unsigned i=s_digit+1;i<10;i++)step*=10;
   int64_t hz=(int64_t)s_edit_frequency+(k==TOS_KEY_UP?(int64_t)step:-(int64_t)step);
   if(hz>=24000000&&hz<=1766000000)s_edit_frequency=hz;
  }return;
 }
 if(k==TOS_KEY_BACK){if(s_menu)s_menu=false;else s_exit=true;return;}
 if(s_menu) {
  if(k==TOS_KEY_UP)s_setting=(s_setting+SETTINGS_COUNT-1)%SETTINGS_COUNT;
  if(k==TOS_KEY_DOWN)s_setting=(s_setting+1)%SETTINGS_COUNT;
  if(k==TOS_KEY_LEFT)change(-1);
  if(k==TOS_KEY_RIGHT||k==TOS_KEY_OK)change(1);
 } else {
  if(k==TOS_KEY_OK||k==TOS_KEY_UP)s_menu=true;
  if(k==TOS_KEY_DOWN)s_hold=!s_hold;
  if(k==TOS_KEY_LEFT&&s_config.frequency_hz>STEPS[s_step])set_frequency(s_config.frequency_hz-STEPS[s_step]);
  if(k==TOS_KEY_RIGHT)set_frequency(s_config.frequency_hz+STEPS[s_step]);
 }
}
static void export_frame(void) {
  s_api->log(TOS_LOG_INFO,"SDRView","SDRVIEW FRAME_BEGIN 240 320 RGB565_RLE_HEX\n");
  for (unsigned y = 0; y < HEIGHT && !s_api->should_stop() && !s_api->resource_lost(); y++) {
    char row[WIDTH * 6 + 1], *out = row;
    for (unsigned x = 0; x < WIDTH;) {
      uint16_t color = s_frame[y * WIDTH + x]; unsigned count = 1;
      while (x + count < WIDTH && count < 255 && s_frame[y * WIDTH + x + count] == color) count++;
      *out++ = HEX[count >> 4]; *out++ = HEX[count & 15];
      for (int shift = 12; shift >= 0; shift -= 4) *out++ = HEX[(color >> shift) & 15];
      x += count;
    }
    *out = 0; s_api->log(TOS_LOG_INFO,"SDRView","ROW %u %s\n",y,row);
    s_api->yield();
  }
  s_api->log(TOS_LOG_INFO,"SDRView","SDRVIEW FRAME_END\n");
}

static int console(int argc,char **argv) {
 unsigned bit=argc==2&&equal(argv[1],"frame")?2:argc==1||(argc==2&&equal(argv[1],"status"))?1:0;
 if(!bit)return 1;
 __atomic_fetch_or(&s_commands,bit,__ATOMIC_RELAXED);return 0;
}
int app_main(const tos_api_t *api,int argc,char **argv) {
 (void)argc;(void)argv;
 if(!api||api->abi_major!=1||api->abi_minor<25||!api->sdr||!api->ui)return 1;
 s_api=api;int result=1;bool canvas=false,opened=false,registered=false;
 s_frame=api->mem_alloc(WIDTH*HEIGHT*2);s_previous=api->mem_alloc(WIDTH*HEIGHT*2);s_water=api->mem_alloc(WATER_ROWS*TOS_SDR_BINS);
 if(!s_frame||!s_previous||!s_water)goto cleanup;
 reset_water();for(unsigned i=0;i<TOS_SDR_BINS;i++)s_status.bins[i]=-1200;
 int32_t w=0,h=0;if(api->ui->canvas_begin(&w,&h)!=ESP_OK)goto cleanup;canvas=true;
 if(w!=WIDTH||h!=HEIGHT)goto cleanup;
 if(api->console_register("sdrview","SDRView status | frame",console)!=ESP_OK)goto cleanup;
 registered=true;
 s_error=api->sdr->start(&s_config);opened=s_error==ESP_OK;
 if(!opened){s_status.state=6;s_status.error=s_error;text_add(s_status.detail,"USB receiver unavailable");}
 while(!s_exit&&!api->should_stop()&&!api->resource_lost()) {
  tos_ui_event_t event;while(api->ui->poll_event(&event))input(&event);
  if(s_exit||api->should_stop()||api->resource_lost())break;
  if(s_reconfigure&&opened){s_error=api->sdr->configure(&s_config);s_reconfigure=false;}
  if(opened) {
   tos_sdr_snapshot_t next;
   if(api->sdr->get(&next)==ESP_OK) {
    if(!s_hold||next.state!=4)s_status=next;
    if(!s_hold&&next.sequence!=s_sequence) {
     s_sequence=next.sequence;
     for(unsigned i=0;i<TOS_SDR_BINS;i++)s_water[s_water_head*TOS_SDR_BINS+i]=intensity(next.bins[i]);
     s_water_head=(s_water_head+1)%WATER_ROWS;if(s_water_count<WATER_ROWS)s_water_count++;
    }
   }
  }
  render();if(present()!=ESP_OK)goto cleanup;
  unsigned commands=__atomic_exchange_n(&s_commands,0,__ATOMIC_RELAXED);
  if(commands&1)api->log(TOS_LOG_INFO,"SDRView","SDRVIEW state=%lu error=%lu freq=%lu rate=%lu mode=%u menu=%u setting=%u landscape=%u frames=%u bytes=%llu\n",
    (unsigned long)s_status.state,(unsigned long)s_status.error,(unsigned long)s_config.frequency_hz,(unsigned long)s_status.actual_rate,s_config.mode,s_menu,s_setting,s_landscape,s_frames,(unsigned long long)s_status.received_bytes);
  if(commands&2)export_frame();
  api->delay_ms(50);
 }
 result=0;
cleanup:
 if(registered)api->console_unregister("sdrview");
 if(opened)api->sdr->stop();
 if(canvas)api->ui->canvas_end();
 if(s_water)api->mem_free(s_water);
 if(s_previous)api->mem_free(s_previous);
 if(s_frame)api->mem_free(s_frame);
 return result;
}
