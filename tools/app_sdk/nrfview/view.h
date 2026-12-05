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

#include "font.h"

static uint32_t s_ink=COLOR_WHITE;
static int view_width(void) { return s_landscape ? HEIGHT : WIDTH; }
static int view_height(void) { return s_landscape ? WIDTH : HEIGHT; }
static unsigned frame_index(int x, int y) {
  return s_landscape ? (unsigned)(x*WIDTH+WIDTH-1-y) : (unsigned)(y*WIDTH+x);
}
static uint16_t rgb565(uint32_t color) {
  return ((color >> 8) & 0xF800) | ((color >> 5) & 0x7E0) | ((color >> 3) & 0x1F);
}
static uint32_t unpack(uint16_t c) {
  return (((c>>11)*255/31)<<16) | ((((c>>5)&63)*255/63)<<8) | ((c&31)*255/31);
}
static uint32_t blend(uint32_t a,uint32_t b,unsigned weight) {
  unsigned r=(((a>>16)&255)*(255-weight)+((b>>16)&255)*weight)/255;
  unsigned g=(((a>>8)&255)*(255-weight)+((b>>8)&255)*weight)/255;
  unsigned blue=((a&255)*(255-weight)+(b&255)*weight)/255;
  return (r<<16)|(g<<8)|blue;
}
static void pixel(int x,int y,uint32_t color) {
  if(x>=0 && x<view_width() && y>=0 && y<view_height())s_frame[frame_index(x,y)]=rgb565(color);
}
static void box(nrfview_rect_t rect,uint32_t color,int radius) {
  if(rect.w<=0 || rect.h<=0)return;
  if(radius>rect.w/2)radius=rect.w/2;
  if(radius>rect.h/2)radius=rect.h/2;
  for(int y=0;y<rect.h;y++)for(int x=0;x<rect.w;x++) {
    int dx=x<radius ? radius-x-1 : x>=rect.w-radius ? x-(rect.w-radius) : 0;
    int dy=y<radius ? radius-y-1 : y>=rect.h-radius ? y-(rect.h-radius) : 0;
    if(dx*dx+dy*dy<=radius*radius)pixel(rect.x+x,rect.y+y,color);
  }
}
static void card(nrfview_rect_t r,bool selected) {
  box(r,selected?COLOR_PURPLE:COLOR_GRID,9);
  r.x++;r.y++;r.w-=2;r.h-=2;box(r,COLOR_PANEL,8);
  for(int y=3;y<r.h-3;y++) {
    unsigned weight=(unsigned)y*110/(unsigned)r.h;
    box((nrfview_rect_t){r.x+4,r.y+y,r.w-8,1},blend(COLOR_PANEL,selected?0x512283:0x26113D,weight),0);
  }
}
static void ink(uint32_t color) { s_ink=color; }
static const glyph_t *font(unsigned size) {
  return size==12?FONT_12:size==15?FONT_15:size==24?FONT_24:FONT_36;
}
static const uint8_t *font_data(unsigned size) {
  return size==12?FONT_12_DATA:size==15?FONT_15_DATA:size==24?FONT_24_DATA:FONT_36_DATA;
}
static int text_width(unsigned size,const char *text) {
  int width=0;while(*text) { unsigned c=(uint8_t)*text++; if(c>=ASCII_FIRST && c<=ASCII_LAST)width+=font(size)[c-ASCII_FIRST].advance; }
  return width;
}
static void label(int x,int y,unsigned size,const char *text) {
  const glyph_t *glyphs=font(size); const uint8_t *data=font_data(size);
  while(*text) {
    unsigned c=(uint8_t)*text++;if(c<ASCII_FIRST || c>ASCII_LAST)c='?';
    const glyph_t *g=&glyphs[c-ASCII_FIRST];
    for(unsigned row=0;row<g->h;row++)for(unsigned col=0;col<g->w;col++) {
      int px=x+g->x+(int)col,py=y+g->y+(int)row;
      unsigned alpha=data[g->offset+row*g->w+col];
      if(alpha && px>=0 && px<view_width() && py>=0 && py<view_height())
        pixel(px,py,blend(unpack(s_frame[frame_index(px,py)]),s_ink,alpha));
    }
    x+=g->advance;
  }
}
static void centered(int y,unsigned size,const char *text) { label((view_width()-text_width(size,text))/2,y,size,text); }
static uint32_t heat(unsigned value) {
  static const uint32_t stops[] = {0x05030B,0x8242E4,0xB268F3,0xDC9CFB,0xF6E7FF};
  if(value>=100)return stops[4];
  unsigned at=value/25;
  return blend(stops[at],stops[at+1],(value%25)*255/25);
}
static void footer(const char *left,const char *ok,const char *back) {
  const char *items[]={left,ok,back};
  int step=(view_width()-9)/3,y=view_height()-31;
  for(int i=0;i<3;i++) {
    nrfview_rect_t r={8+i*step,y,step-7,25};card(r,i==1);
    ink(i==1?COLOR_WHITE:COLOR_PURPLE);
    label(r.x+(r.w-text_width(12,items[i]))/2,y+4,12,items[i]);
  }
}
static void header(const char *title) {
  for(int y=0;y<33;y++)box((nrfview_rect_t){0,y,view_width(),1},blend(0x28113F,COLOR_BLACK,(unsigned)y*255/33),0);
  ink(COLOR_WHITE);label(10,4,24,title);
  const char *state=!s_ready?"OFF":s_settings?"SET":s_paused?"HOLD":"LIVE";
  box((nrfview_rect_t){view_width()-50,7,42,21},!s_ready?0x3D1120:s_paused?0x342713:0x2B1742,6);
  ink(!s_ready?COLOR_RED:s_paused?COLOR_AMBER:COLOR_PURPLE);label(view_width()-45,9,12,state);
}
static void tabs(void) {
  static const char *const names[]={"BAND","CHANNEL","PACKETS"};
  int step=(view_width()-9)/3,y=s_landscape?33:38;
  for(unsigned i=0;i<VIEW_COUNT;i++) {
    int x=8+(int)i*step;
    if(i==(unsigned)s_view)box((nrfview_rect_t){x,y,step-7,22},0x3C1B62,6);
    ink(i==(unsigned)s_view?COLOR_WHITE:COLOR_DIM);
    label(x+(step-7-text_width(12,names[i]))/2,y+2,12,names[i]);
  }
}
static void frequency(char *text) { char *out=number_add(text,2400+s_marker);text_add(out," MHz"); }
static void band_view(void) {
  char text[64];int width=view_width()-16;
  int top=s_landscape?84:125,bottom=s_landscape?128:177,height=bottom-top;
  if(!s_landscape)card((nrfview_rect_t){8,68,width,48},false);
  frequency(text);ink(COLOR_WHITE);label(s_landscape?10:16,s_landscape?57:71,s_landscape?15:24,text);
  char *out=number_add(text,activity(s_marker));text_add(out,"%");
  ink(activity(s_marker)?COLOR_PURPLE:COLOR_DIM);label(view_width()-16-text_width(24,text),s_landscape?55:71,24,text);
  ink(COLOR_DIM);
  if(s_landscape)label(view_width()-26-text_width(24,text)-text_width(12,"Activity"),62,12,"Activity");
  else {label(16,99,12,"Marker");label(170,99,12,"Activity");}
  for(unsigned i=0;i<=2;i++)box((nrfview_rect_t){8,top+(int)i*height/2,width,1},COLOR_GRID,0);
  for(unsigned ch=0;ch<CHANNELS;ch++) {
    int x=8+(int)ch*width/CHANNELS,x2=8+((int)ch+1)*width/CHANNELS;
    unsigned value=activity(ch);int h=(int)value*height/PERCENT;
    box((nrfview_rect_t){x,bottom-h,x2-x,h},heat(25+value*3/4),0);
    if(s_data->peak[ch])box((nrfview_rect_t){x,bottom-(int)s_data->peak[ch]*height/PERCENT,x2-x,1},0x645575,0);
  }
  box((nrfview_rect_t){8+(int)s_marker*width/CHANNELS,top,1,height+1},COLOR_CYAN,0);
  ink(COLOR_DIM);label(9,bottom+2,12,"2400");label((view_width()-text_width(12,"2442"))/2,bottom+2,12,"2442");label(view_width()-39,bottom+2,12,"2483");
  int wy=s_landscape?148:197,scale=s_landscape?1:2;
  for(unsigned row=0;row<WATER_ROWS;row++) {
    bool has=row>=WATER_ROWS-s_data->water_count;
    unsigned index=(s_data->water_head+row)%WATER_ROWS;
    for(unsigned ch=0;ch<CHANNELS;ch++) {
      int x=8+(int)ch*width/CHANNELS,x2=8+((int)ch+1)*width/CHANNELS;
      box((nrfview_rect_t){x,wy+(int)row*scale,x2-x,scale},has?heat(s_data->water[index][ch]):0x05030B,0);
    }
  }
  int hint=view_height()-50;
  for(int x=0;x<80;x++)box((nrfview_rect_t){8+x,hint+4,1,3},heat((unsigned)x*100/79),0);
  ink(COLOR_DIM);label(s_landscape?164:95,hint,12,"UP view / DN setup");
}
static void channel_view(void) {
  char text[64];frequency(text);ink(COLOR_WHITE);
  if(s_landscape)label(10,61,24,text);else centered(71,24,text);
  unsigned latest=s_data->focus_count?s_data->focus[(s_data->focus_head+FOCUS_POINTS-1)%FOCUS_POINTS]:0;
  char *out=number_add(text,latest);text_add(out,"%");ink(latest?COLOR_PURPLE:COLOR_DIM);
  if(s_landscape)label(view_width()-12-text_width(36,text),56,36,text);else centered(103,36,text);
  ink(COLOR_DIM);centered(s_landscape?103:148,12,"Activity / last 8 observations");
  int top=s_landscape?124:174,h=s_landscape?51:74,bottom=top+h-9,width=view_width()-24;
  card((nrfview_rect_t){8,top,view_width()-16,h},false);
  for(unsigned i=0;i<FOCUS_POINTS;i++) {
    unsigned value=i>=FOCUS_POINTS-s_data->focus_count ? s_data->focus[(s_data->focus_head+i)%FOCUS_POINTS] : 0;
    int bar_h=(int)value*(h-18)/PERCENT;
    int x=12+(int)i*width/FOCUS_POINTS,x2=12+((int)i+1)*width/FOCUS_POINTS;
    box((nrfview_rect_t){x,bottom-bar_h,x2-x-1,bar_h},heat(25+value*3/4),0);
  }
  ink(COLOR_DIM);label(12,top+h+2,12,"Older");label(view_width()-42,top+h+2,12,"Now");
  centered(view_height()-49,12,"UP view  /  DOWN setup");
}
static void packet_view(void) {
  char text[96];frequency(text);ink(COLOR_WHITE);label(10,s_landscape?57:69,15,text);
  ink(COLOR_PURPLE);label(view_width()-83,s_landscape?57:69,15,RATE_NAMES[s_rate]);
  address_text(text,s_address);ink(COLOR_PURPLE);centered(s_landscape?77:93,15,text);
  char *out=number_add(text,PAYLOADS[s_payload]);text_add(out," bytes  /  CRC16  /  ACK off");
  ink(COLOR_DIM);centered(s_landscape?95:115,12,text);
  int cy=s_landscape?114:145,ch=s_landscape?64:103;
  card((nrfview_rect_t){8,cy,view_width()-16,ch},false);
  if(!s_data->packet_count) {
    ink(COLOR_WHITE);centered(cy+(s_landscape?5:24),15,"Waiting for packets");
    ink(COLOR_DIM);centered(cy+(s_landscape?30:52),12,"Address, rate and size must match");
  } else {
    unsigned at=(s_data->packet_head+PACKETS-1-s_packet_offset)%PACKETS;
    ink(COLOR_PURPLE);
    for(unsigned row=0;row<4 && row*8<PAYLOADS[s_payload];row++) {
      out=text;
      for(unsigned col=0;col<8;col++) {
        uint8_t value=s_data->payload[at][row*8+col];
        *out++=HEX[value>>4];*out++=HEX[value&15];if(col<7)*out++=' ';
      }
      *out=0;centered(cy+(s_landscape?3:11)+(int)row*(s_landscape?14:20),12,text);
    }
  }
  out=text_add(text,"Received ");number_add(out,s_data->packets);ink(COLOR_WHITE);label(10,cy+ch+2,12,text);
  out=text_add(text,"History ");out=number_add(out,s_data->packet_count?s_packet_offset+1:0);out=text_add(out,"/");number_add(out,s_data->packet_count);
  ink(COLOR_DIM);label(view_width()-89,cy+ch+2,12,text);centered(view_height()-49,12,"UP view  /  DOWN setup");
}
static void settings_view(void) {
  static const char *const names[]={"Data rate","Dwell / channel","Packet size","RX channel","RX address","Clear history","Export to USB","Display"};
  header("Radio setup");
  ink(COLOR_DIM);label(10,39,12,"Radio paused while editing");
  unsigned visible=s_landscape?3:4,first=s_setting>=visible?s_setting-visible+1:0;
  for(unsigned row=0;row<visible;row++) {
    unsigned index=first+row;char text[64];text[0]=0;
    if(index==0)text_add(text,RATE_NAMES[s_rate]);
    if(index==1)text_add(number_add(text,DWELLS[s_dwell])," ms");
    if(index==2)text_add(number_add(text,PAYLOADS[s_payload])," bytes");
    if(index==3)frequency(text);
    if(index==4)address_text(text,s_address);
    if(index==5)text_add(text,"Reset this session");
    if(index==6)text_add(text,"CSV through the terminal");
    if(index==7)text_add(text,s_landscape?"Landscape":"Portrait");
    int y=(s_landscape?58:69)+(int)row*(s_landscape?42:49);card((nrfview_rect_t){8,y,view_width()-22,s_landscape?39:44},index==s_setting);
    ink(COLOR_WHITE);label(17,y+2,15,names[index]);
    ink(COLOR_PURPLE);label(17,y+21,12,text);
  }
  int track=s_landscape?123:191;
  box((nrfview_rect_t){view_width()-8,s_landscape?58:69,2,track},COLOR_GRID,0);
  box((nrfview_rect_t){view_width()-10,(s_landscape?58:69)+(int)s_setting*(track-18)/(SETTINGS_COUNT-1),6,18},COLOR_PURPLE,3);
  ink(COLOR_DIM);centered(view_height()-50,12,"UP / DOWN select  -  <> change");
  footer("<> Set","OK Edit","BACK");
}
static void address_view(void) {
  header("RX address");ink(COLOR_DIM);centered(43,12,"Five bytes / hexadecimal");
  int step=(view_width()-24)/5,cw=step-4,top=s_landscape?68:92,gap=s_landscape?47:57;
  for(unsigned i=0;i<ADDRESS_BYTES*2;i++) {
    int x=12+(int)(i%5)*step,y=top+(int)(i/5)*gap;char digit[2]={HEX[(s_edit[i/2]>>(i%2?0:4))&15],0};
    card((nrfview_rect_t){x,y,cw,s_landscape?40:48},i==s_nibble);
    ink(i==s_nibble?COLOR_WHITE:COLOR_PURPLE);label(x+(cw-text_width(24,digit))/2,y+(s_landscape?4:8),24,digit);
  }
  ink(COLOR_DIM);centered(s_landscape?164:217,12,"<> position  /  UP DOWN value");centered(s_landscape?185:239,12,"OK applies all five bytes");
  footer("<> Move","OK Apply","BACK");
}
static void error_view(void) {
  header("NRF24");ink(COLOR_RED);centered(s_landscape?45:76,24,"Module not ready");
  ink(COLOR_WHITE);centered(s_landscape?83:119,15,"Check power and SPI wiring");
  ink(COLOR_DIM);centered(s_landscape?111:150,12,"3.3 V  /  CE 7  /  CSN 9");centered(s_landscape?131:170,12,"SCK 14  /  MISO 16  /  MOSI 17");
  char text[64];text_add(number_add(text,(uint32_t)s_error)," / driver status");centered(s_landscape?158:206,12,text);
  if(s_bad_register) { char *out=text_add(text,"Register 0x");*out++=HEX[s_bad_register>>4];*out++=HEX[s_bad_register&15];*out=0;centered(s_landscape?178:228,12,text); }
  footer("3.3 V","OK Retry","BACK");
}
static void render(void) {
  memset(s_frame,0,WIDTH*HEIGHT*sizeof(*s_frame));
  if(!s_ready) {error_view();return;}
  if(s_edit_address) {address_view();return;}
  if(s_settings) {settings_view();return;}
  header("NRF24");tabs();
  if(s_view==VIEW_BAND)band_view();
  else if(s_view==VIEW_CHANNEL)channel_view();
  else packet_view();
  footer(s_view==VIEW_PACKETS?"<> History":"<> Tune",s_paused?"OK Play":"OK Pause","BACK");
}

static esp_err_t present(void) {
  int min_x=WIDTH,min_y=HEIGHT,max_x=-1,max_y=-1;
  if(!s_previous_valid){min_x=0;min_y=0;max_x=WIDTH-1;max_y=HEIGHT-1;}
  else for(int y=0;y<HEIGHT;y++)for(int x=0;x<WIDTH;x++) {
    unsigned at=(unsigned)(y*WIDTH+x);
    if(s_frame[at]!=s_previous[at]) {
      if(x<min_x)min_x=x;
      if(x>max_x)max_x=x;
      if(y<min_y)min_y=y;
      if(y>max_y)max_y=y;
    }
  }
  if(max_x<min_x)return ESP_OK;
  int width=max_x-min_x+1,height=max_y-min_y+1;
  for(int y=0;y<height;y++)
    memcpy(s_previous+(size_t)y*width,s_frame+(size_t)(min_y+y)*WIDTH+min_x,(size_t)width*sizeof(*s_frame));
  esp_err_t error=s_api->ui->canvas_blit(s_previous,min_x,min_y,width,height);
  if(error==ESP_OK){memcpy(s_previous,s_frame,WIDTH*HEIGHT*sizeof(*s_frame));s_previous_valid=true;s_frames++;}
  return error;
}
