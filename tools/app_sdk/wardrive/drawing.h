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

#include "../nrfview/font.h"
static uint32_t s_ink=COLOR_WHITE;
static int view_width(void) { return WIDTH; }
static int view_height(void) { return HEIGHT; }
static unsigned frame_index(int x, int y) {
  return (unsigned)(y*WIDTH+x);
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
static void box(wardview_rect_t rect,uint32_t color,int radius) {
  if(rect.w<=0 || rect.h<=0)return;
  if(radius>rect.w/2)radius=rect.w/2;
  if(radius>rect.h/2)radius=rect.h/2;
  for(int y=0;y<rect.h;y++)for(int x=0;x<rect.w;x++) {
    int dx=x<radius ? radius-x-1 : x>=rect.w-radius ? x-(rect.w-radius) : 0;
    int dy=y<radius ? radius-y-1 : y>=rect.h-radius ? y-(rect.h-radius) : 0;
    if(dx*dx+dy*dy<=radius*radius)pixel(rect.x+x,rect.y+y,color);
  }
}
static void card(wardview_rect_t r,bool selected) {
  box(r,selected?COLOR_PURPLE:COLOR_GRID,9);
  r.x++;r.y++;r.w-=2;r.h-=2;box(r,COLOR_PANEL,8);
  for(int y=3;y<r.h-3;y++) {
    unsigned weight=(unsigned)y*110/(unsigned)r.h;
    box((wardview_rect_t){r.x+4,r.y+y,r.w-8,1},blend(COLOR_PANEL,selected?0x512283:0x26113D,weight),0);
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
static void wrapped_detail(int y,const char *text) {
  for(unsigned row=0;row<3&&*text;row++) {
    char line[64];unsigned length=0,space=0;
    while(text[length]&&length<sizeof(line)-1) {
      line[length]=text[length];line[length+1]=0;
      if(text_width(12,line)>view_width()-36)break;
      if(text[length]==' ')space=length;
      length++;
    }
    if(text[length]&&space)length=space;
    if(!length)break;
    memcpy(line,text,length);line[length]=0;centered(y+(int)row*14,12,line);
    text+=length;while(*text==' ')text++;
  }
}
static esp_err_t present(void) {
  // Native overlays or display wake can repaint the canvas without changing our
  // pixels. Periodically restore the complete picture, keeping delta blits between.
  if(++s_refresh_ticks>=FULL_REFRESH_TICKS)s_previous_valid=false;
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
  if(error==ESP_OK){
    if(!s_previous_valid)s_refresh_ticks=0;
    memcpy(s_previous,s_frame,WIDTH*HEIGHT*sizeof(*s_frame));s_previous_valid=true;s_frames++;
  }else{
    // s_previous now contains a packed rectangle, not a valid complete frame.
    // A retry must repaint everything instead of comparing against this scratch.
    s_previous_valid=false;
  }
  return error;
}
