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

"""Exercise production capture lifecycle, dimensions and memory placement."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/'firmware_p4/components/Service/lvgl/lvgl_screen_share.c').read_text()
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#define ESP_LOGI(...) ((void)TAG)
#define ESP_LOGE(...) ((void)TAG)
#define EXT_RAM_BSS_ATTR
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define pdPASS 1
#define SYS_CORE_UI 1
#define SYS_PRIO_SERVICE_LO 4
#define LV_COLOR_FORMAT_RGB565 1
#define LV_RESULT_OK 0
#define pdMS_TO_TICKS(x) (x)
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
#define portMUX_INITIALIZER_UNLOCKED 0
typedef int portMUX_TYPE;
typedef int lv_obj_t;
typedef struct {uint32_t width,height;void *data;} lv_draw_buf_t;
typedef struct {uint16_t y,rows,width;} spi_screen_strip_t;
#define SPI_CMD_CAT(x) ((x)>>8)
#define SPI_CMD_OP(x) ((x)&255)
#define SPI_ID_SCREEN_FRAME 10
#define SPI_ID_SCREEN_START 1
#define SPI_ID_SCREEN_STOP 2
#define SPI_ID_SCREEN_KEY 3
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define SPI_STATUS_BUSY 2
#define SPI_STATUS_UNSUPPORTED 3
#define SPI_STATUS_INVALID_ARG 4
#define SPI_SCREEN_KEY_UP 1
#define SPI_SCREEN_KEY_DOWN 2
#define SPI_SCREEN_KEY_LEFT 3
#define SPI_SCREEN_KEY_RIGHT 4
#define SPI_SCREEN_KEY_OK 5
#define SPI_SCREEN_KEY_BACK 6
#define LV_KEY_UP 1
#define LV_KEY_DOWN 2
#define LV_KEY_LEFT 3
#define LV_KEY_RIGHT 4
#define LV_KEY_ENTER 5
#define LV_KEY_ESC 6
static bool fail_task,fail_memory,fail_lock,fail_init,exclusive;
static unsigned allocation_count,delete_count,streams,task_stack,task_core;
static uint16_t width=240,height=320;
static uint32_t generation=7;
static size_t allocated_bytes;
static void (*worker)(void*);static void *worker_arg;
static void *heap_caps_malloc(size_t size,int caps){assert(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));if(fail_memory)return NULL;allocation_count++;allocated_bytes=size;return calloc(1,size);}
static void heap_caps_free(void *p){assert(p&&allocation_count);allocation_count--;free(p);}
static bool lvgl_glue_lock(unsigned ms){assert(ms==200);return !fail_lock;}
static void lvgl_glue_unlock(void){}
static lv_obj_t *lv_screen_active(void){static lv_obj_t obj;return &obj;}
static uint16_t lv_obj_get_width(lv_obj_t *obj){(void)obj;return width;}
static uint16_t lv_obj_get_height(lv_obj_t *obj){(void)obj;return height;}
static uint32_t lv_draw_buf_width_to_stride(uint32_t w,int format){(void)format;return w*2;}
static int lv_draw_buf_init(lv_draw_buf_t *buf,uint32_t w,uint32_t h,int format,uint32_t stride,void *data,size_t size){(void)format;assert(stride==w*2&&size==w*h*2);*buf=(lv_draw_buf_t){w,h,data};return fail_init?1:0;}
static int lv_snapshot_take_to_draw_buf(lv_obj_t *obj,int format,lv_draw_buf_t *buf){(void)obj;(void)format;assert(buf->data&&allocation_count==1);return 0;}
static void host_link_emit_stream_generation(uint32_t g,uint8_t cat,uint8_t op,const uint8_t *data,uint16_t len){(void)cat;(void)op;assert(g==generation&&len<=3846);spi_screen_strip_t h;memcpy(&h,data,sizeof(h));assert(h.width==width&&h.y+h.rows<=height);streams++;}
void lvgl_screen_share_stop(void);
static void vTaskDelay(unsigned ms){assert(ms==83);lvgl_screen_share_stop();}
static void vTaskDelete(void *task){assert(!task);delete_count++;}
static int xTaskCreatePinnedToCore(void(*fn)(void*),const char *name,unsigned stack,void *arg,unsigned priority,void *handle,unsigned core){assert(!strcmp(name,"screen_share")&&priority==SYS_PRIO_SERVICE_LO&&!handle);task_stack=stack;task_core=core;if(fail_task)return 0;worker=fn;worker_arg=arg;return 1;}
static uint32_t host_link_output_generation(void){return generation;}
static bool companion_session_is_exclusive(void){return exclusive;}
static void lv_port_indev_inject(uint32_t key){(void)key;}
"""
test=r"""
static uint8_t start(void){return lvgl_screen_share_handle(SPI_ID_SCREEN_START,NULL,0,NULL,0,NULL);}
int main(void){
 fail_task=true;assert(start()==SPI_STATUS_ERROR&&!lvgl_screen_share_is_running());fail_task=false;
 assert(start()==SPI_STATUS_OK&&task_stack==16384&&task_core==SYS_CORE_UI);
 assert(start()==SPI_STATUS_OK);generation++;assert(start()==SPI_STATUS_BUSY);generation--;
 worker(worker_arg);assert(!allocation_count&&!lvgl_screen_share_is_running()&&streams==40&&allocated_bytes==153600);
 width=320;height=240;streams=0;assert(start()==0);worker(worker_arg);assert(streams==40&&!allocation_count);
 fail_memory=true;assert(start()==0);worker(worker_arg);assert(!allocation_count&&!lvgl_screen_share_is_running());fail_memory=false;
 fail_init=true;assert(start()==0);worker(worker_arg);assert(!allocation_count&&!lvgl_screen_share_is_running());fail_init=false;
 fail_lock=true;assert(start()==0);worker(worker_arg);assert(!lvgl_screen_share_is_running());fail_lock=false;
 width=321;assert(start()==0);worker(worker_arg);assert(!allocation_count&&!lvgl_screen_share_is_running());width=240;
 assert(start()==0);lvgl_screen_share_stop();assert(start()==SPI_STATUS_BUSY);worker(worker_arg);assert(!allocation_count&&!lvgl_screen_share_is_running());
 assert(start()==0);worker(worker_arg);assert(!allocation_count&&delete_count==8);
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory);unit=path/'test.c'
 unit.write_text(source.split('#include')[0]+fixture+source[source.index('static const char *TAG'):]+test)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(unit),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('Screen snapshot stack budget, PSRAM-only allocation, geometry, failure unwind and reentry passed')
