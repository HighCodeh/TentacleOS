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

"""Exercise production wallpaper validation lifecycle with UI/decoder fault injection."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=(root/'firmware_p4/components/Service/host_link/host_link_wallpaper.c').read_text()
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <stdatomic.h>
#include <stddef.h>
#define EXT_RAM_BSS_ATTR
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_TIMEOUT 0x107
#define SPI_STATUS_OK 0
#define SPI_STATUS_INVALID_ARG 1
#define SPI_STATUS_ERROR 2
#define SPI_STATUS_BUSY 3
#define SPI_STATUS_NOT_FOUND 4
#define SPI_STATUS_UNSUPPORTED 5
#define SPI_ID_HOST_WALLPAPER_GET 0x70
#define SPI_ID_HOST_WALLPAPER_SET 0x71
#define SPI_ID_HOST_WALLPAPER_STATUS 0x72
#define SPI_ID_HOST_WALLPAPER_CANCEL 0x73
#define TOS_WALLPAPER_PATH_SIZE 256
#define TOS_WALLPAPER_FILE 2
#define TOS_WALLPAPER_CONTAIN 1
#define LV_RESULT_OK 0
typedef int esp_err_t;
typedef int lv_result_t;
typedef int lv_obj_t;
typedef int lv_timer_t;
typedef int wallpaper_view_t;
typedef struct {int kind;char path[256];int fit,dim;bool motion;} tos_wallpaper_config_t;
static struct {tos_wallpaper_config_t wallpaper;} g_config_screen;
static bool ready,failed,locked=true,root_fail,timer_fail;
static int root_value,timer_value,view_value,saves,destroys,roots,timers,save_error,schedule_error;
static int64_t now;
static void (*scheduled)(void*);
static int64_t esp_timer_get_time(void){return now;}
static bool ui_acquire(void){return locked;}
static void ui_release(void){}
static int lv_async_call(void (*cb)(void*),void *ctx){(void)ctx;if(!schedule_error)scheduled=cb;return schedule_error;}
static int tos_config_set_wallpaper(const tos_wallpaper_config_t *config){saves++;if(!save_error)g_config_screen.wallpaper=*config;return save_error;}
static void led_signal_info(void){}
static void led_signal_warning(void){}
static void led_signal_error(void){}
static lv_obj_t *lv_obj_create(void *parent){assert(!parent);if(root_fail)return NULL;roots++;return &root_value;}
static void lv_obj_delete(lv_obj_t *obj){assert(obj==&root_value);roots--;}
static void lv_obj_set_size(lv_obj_t *obj,int w,int h){assert(obj&&w==240&&h==320);}
static void lv_obj_set_style_pad_all(lv_obj_t *obj,int pad,int part){assert(obj&&!pad&&!part);}
static int lv_display_get_horizontal_resolution(void *display){(void)display;return 240;}
static int lv_display_get_vertical_resolution(void *display){(void)display;return 320;}
static lv_timer_t *lv_timer_create(void (*cb)(lv_timer_t*),int ms,void *ctx){assert(cb&&ms==100&&!ctx);if(timer_fail)return NULL;timers++;return &timer_value;}
static void lv_timer_delete(lv_timer_t *timer){assert(timer==&timer_value);timers--;}
static wallpaper_view_t *wallpaper_view_create(lv_obj_t *parent,const tos_wallpaper_config_t *config){assert(parent&&config->kind==2);return &view_value;}
static void wallpaper_view_destroy(wallpaper_view_t *view){if(view)destroys++;}
static bool wallpaper_view_failed(wallpaper_view_t *view){return !view||failed;}
static bool wallpaper_view_ready(wallpaper_view_t *view){return view&&ready;}
static bool wallpaper_view_supports(const char *path){return strstr(path,".png")!=NULL;}
"""
tests=r"""
static uint8_t out[512];static uint16_t length;
static int start(const char *path){uint8_t data[262]={2,0,20,1};size_t n=strlen(path);data[4]=n;data[5]=n>>8;memcpy(data+6,path,n);return host_wallpaper_handle(0x71,data,n+6,out,sizeof(out),&length);}
int main(void){
 assert(start("/sdcard/other/a.png")==SPI_STATUS_INVALID_ARG);
 assert(start("/sdcard/wallpapers/../a.png")==SPI_STATUS_INVALID_ARG);
 assert(start("/sdcard/wallpapers/a.txt")==SPI_STATUS_INVALID_ARG);
 locked=false;assert(start("/sdcard/wallpapers/a.png")==SPI_STATUS_BUSY&&!host_wallpaper_is_active());locked=true;
 schedule_error=1;assert(start("/sdcard/wallpapers/a.png")==SPI_STATUS_ERROR&&!host_wallpaper_is_active());schedule_error=0;
 assert(start("/sdcard/wallpapers/a.png")==0);host_wallpaper_stop();scheduled(NULL);assert(!host_wallpaper_is_active()&&!saves&&!roots&&!timers);
 assert(start("/sdcard/wallpapers/a.png")==0);root_fail=true;scheduled(NULL);assert(!host_wallpaper_is_active()&&!roots&&!timers);root_fail=false;
 assert(start("/sdcard/wallpapers/a.png")==0);timer_fail=true;scheduled(NULL);assert(!host_wallpaper_is_active()&&!roots&&!timers);timer_fail=false;
 assert(start("/sdcard/wallpapers/a.png")==0);scheduled(NULL);assert(host_wallpaper_is_active()&&roots==1&&timers==1&&!saves);
 assert(start("/sdcard/wallpapers/b.png")==SPI_STATUS_BUSY);
 ready=true;check_preview(NULL);assert(!host_wallpaper_is_active()&&saves==1&&!roots&&!timers&&destroys==1);
 ready=false;assert(start("/sdcard/wallpapers/a.png")==0);scheduled(NULL);now+=WALLPAPER_TIMEOUT_US;check_preview(NULL);assert(!host_wallpaper_is_active()&&saves==1&&!roots&&!timers);
 assert(start("/sdcard/wallpapers/a.png")==0);scheduled(NULL);host_wallpaper_stop();check_preview(NULL);assert(!host_wallpaper_is_active()&&saves==1&&!roots&&!timers);
 failed=true;assert(start("/sdcard/wallpapers/a.png")==0);scheduled(NULL);assert(!host_wallpaper_is_active()&&saves==1&&!roots&&!timers);failed=false;
 ready=true;save_error=-1;assert(start("/sdcard/wallpapers/b.png")==0);uint32_t ticket;memcpy(&ticket,out,4);scheduled(NULL);assert(saves==2&&!roots&&!timers);
 assert(host_wallpaper_handle(0x72,(uint8_t*)&ticket,4,out,sizeof(out),&length)==0&&length==5&&!out[0]);int result;memcpy(&result,out+1,4);assert(result==-1);
 assert(host_wallpaper_handle(0x70,NULL,0,out,sizeof(out),&length)==0&&out[0]==2&&out[2]==20);
 (void)TAG;return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory);(path/'test.c').write_text(source.split('#include')[0]+fixture+source[source.index('#define WALLPAPER_HEADER_SIZE'):]+tests)
 subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('Wallpaper paths, queued cancellation, decoder failure, timeout and checked save passed')
