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
#define memcpy ward_test_memcpy
#define memset ward_test_memset
#include "app.c"
#undef memcpy
#undef memset
static uint16_t panel[WIDTH*HEIGHT];
static unsigned starts,stops,pauses;
static esp_err_t start(uint8_t band){assert(band<3);starts++;return ESP_OK;}
static esp_err_t stop(void){stops++;return ESP_OK;}
static esp_err_t pause_test(bool b){s_status.paused=b;pauses++;return ESP_OK;}
static esp_err_t blit(const void *p,int32_t x,int32_t y,int32_t w,int32_t h){assert(x>=0&&y>=0&&w>0&&h>0&&x+w<=WIDTH&&y+h<=HEIGHT);for(int row=0;row<h;row++)memcpy(panel+(y+row)*WIDTH+x,(const uint16_t *)p+row*w,w*2);return ESP_OK;}
static void save(const char *dir,const char *name){render();assert(present()==ESP_OK);assert(memcmp(panel,s_frame,sizeof(panel))==0);char path[1024];snprintf(path,sizeof(path),"%s/%s.ppm",dir,name);FILE *f=fopen(path,"wb");assert(f);fprintf(f,"P6\n%d %d\n255\n",WIDTH,HEIGHT);for(int y=0;y<HEIGHT;y++)for(int x=0;x<WIDTH;x++){uint32_t c=unpack(s_frame[y*WIDTH+x]);uint8_t rgb[]={c>>16,c>>8,c};fwrite(rgb,1,3,f);}assert(fclose(f)==0);}
static void key(unsigned key){tos_ui_event_t e={.key=key,.action=TOS_KEY_PRESS};input(&e);}
int main(int argc,char **argv){assert(argc==2);tos_ui_api_t ui={.canvas_blit=blit};tos_wardrive_api_t ward={.start=start,.stop=stop,.pause=pause_test};tos_api_t api={.ui=&ui,.wardrive=&ward};s_api=&api;
 s_frame=calloc(WIDTH*HEIGHT,2);s_previous=calloc(WIDTH*HEIGHT,2);assert(s_frame&&s_previous);
 save(argv[1],"portrait-ready");key(TOS_KEY_LEFT);assert(s_menu);key(TOS_KEY_LEFT);assert(s_band==2);save(argv[1],"portrait-settings");key(TOS_KEY_BACK);assert(!s_menu&&!s_exit);
 key(TOS_KEY_OK);assert(starts==1&&s_opened);s_status.usb_state=1;save(argv[1],"portrait-connect");
 s_status.usb_state=5;s_status.unique=34;s_status.saved=168;s_status.running=s_status.gps_online=s_status.has_fix=s_status.storage_ok=true;s_status.visible=12;s_status.satellites=7;s_status.elapsed_s=125;s_status.latitude_e7=225431000;s_status.longitude_e7=1140579000;s_status.hdop_tenth=12;
 const char *names[]={"Office Wi-Fi","Example-long-network-123456789012","Test 5 GHz","Guest"};for(unsigned i=0;i<4;i++){snprintf(s_status.rows[i].ssid,sizeof(s_status.rows[i].ssid),"%s",names[i]);s_status.rows[i].rssi=-40-i*17;}
 save(argv[1],"portrait-live-fixture");key(TOS_KEY_RIGHT);assert(s_details);save(argv[1],"portrait-details-fixture");key(TOS_KEY_OK);assert(pauses==1&&s_status.paused);key(TOS_KEY_BACK);assert(!s_details&&stops==0);key(TOS_KEY_BACK);assert(stops==1&&s_status.stopping);key(TOS_KEY_BACK);assert(stops==1);save(argv[1],"portrait-saving-fixture");
 s_status.has_fix=false;s_status.gps_error=259;strcpy(s_status.detail,"5 V boost start failed: ESP_ERR_INVALID_STATE");s_details=true;save(argv[1],"portrait-error-fixture");
 free(s_frame);free(s_previous);puts("Portrait bounds, partial blit, navigation, pause and asynchronous stop passed");return 0;}
