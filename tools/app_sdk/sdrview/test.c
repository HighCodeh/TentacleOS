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
#define memcpy sdrview_test_memcpy
#define memset sdrview_test_memset
#include "app.c"
#undef memcpy
#undef memset
static uint16_t panel[WIDTH*HEIGHT];
static esp_err_t blit(const void *p,int32_t x,int32_t y,int32_t w,int32_t h){assert(x>=0&&y>=0&&w>0&&h>0&&x+w<=WIDTH&&y+h<=HEIGHT);for(int row=0;row<h;row++)memcpy(panel+(y+row)*WIDTH+x,(const uint16_t *)p+row*w,w*2);return ESP_OK;}
static void save(const char *dir,const char *name){char path[1024];snprintf(path,sizeof(path),"%s/%s.ppm",dir,name);FILE *f=fopen(path,"wb");assert(f);fprintf(f,"P6\n%d %d\n255\n",view_width(),view_height());for(int y=0;y<view_height();y++)for(int x=0;x<view_width();x++){uint32_t c=unpack(s_frame[frame_index(x,y)]);uint8_t rgb[]={c>>16,c>>8,c};fwrite(rgb,1,3,f);}assert(fclose(f)==0);}
int main(int argc,char **argv){assert(argc==2);tos_ui_api_t ui={.canvas_blit=blit};tos_api_t api={.ui=&ui};s_api=&api;
 s_frame=calloc(WIDTH*HEIGHT,2);s_previous=calloc(WIDTH*HEIGHT,2);s_water=calloc(WATER_ROWS*TOS_SDR_BINS,1);assert(s_frame&&s_previous&&s_water);
 s_status.state=4;s_status.actual_rate=1024000;s_status.applied_frequency=100000000;memcpy(s_status.identity.tuner,"FC0013",7);s_status.identity.minimum_hz=24000000;s_status.identity.maximum_hz=1100000000;
 for(unsigned i=0;i<TOS_SDR_BINS;i++){int distance=abs((int)i-158);s_status.bins[i]=-780+(distance<18?(18-distance)*35:0)+(int)(i%7)*8;}
 s_water_count=64;for(unsigned row=0;row<WATER_ROWS;row++)for(unsigned i=0;i<TOS_SDR_BINS;i++)s_water[row*TOS_SDR_BINS+i]=intensity(s_status.bins[i]-(int)(row%8)*9);
 for(unsigned orient=0;orient<2;orient++){
  s_landscape=orient==0;s_menu=s_edit=false;render();assert(present()==ESP_OK);assert(memcmp(panel,s_frame,WIDTH*HEIGHT*2)==0);save(argv[1],orient?"portrait":"landscape");
  s_menu=true;for(s_setting=0;s_setting<SETTINGS_COUNT;s_setting++){render();assert(present()==ESP_OK);assert(memcmp(panel,s_frame,WIDTH*HEIGHT*2)==0);}s_setting=3;render();save(argv[1],orient?"portrait-settings":"landscape-settings");
  s_edit=true;s_edit_frequency=433920000;render();save(argv[1],orient?"portrait-frequency":"landscape-frequency");
  s_edit=s_menu=false;s_status.state=6;s_status.error=259;strcpy(s_status.detail,"USB data route: ESP_ERR_INVALID_STATE");render();assert(present()==ESP_OK);assert(memcmp(panel,s_frame,WIDTH*HEIGHT*2)==0);save(argv[1],orient?"portrait-error":"landscape-error");s_status.state=4;
 }
 uint32_t before=s_config.frequency_hz;set_frequency(100);assert(s_config.frequency_hz==before);set_frequency(1500000000);assert(s_config.frequency_hz==before);set_frequency(315000000);assert(s_config.frequency_hz==315000000);
 assert(heat(255)==0xFFF1B8);assert(intensity(-900)==0&&intensity(-100)==255);free(s_water);free(s_previous);free(s_frame);puts("UI bounds, redraw and frequency limits passed");return 0;}
