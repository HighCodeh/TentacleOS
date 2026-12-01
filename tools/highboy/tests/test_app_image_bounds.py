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

"""Exercise production app image bounds and PSRAM allocation cleanup."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[3]
source=(ROOT/'firmware_p4/components/Service/app_runtime/tos_api_ui.c').read_text()
start=source.index('static lv_image_dsc_t *decode_image_bin(')
end=source.index('// Frees the dsc + pixels', start)
fixture=r"""
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#define UI_IMG_HDR 8U
#define MALLOC_CAP_SPIRAM 1U
#define MALLOC_CAP_8BIT 2U
#define LV_IMAGE_HEADER_MAGIC 0x19U
#define LV_COLOR_FORMAT_RGB565 0x12U
#define LV_COLOR_FORMAT_ARGB8888 0x10U
#define LV_COLOR_FORMAT_RGB565A8 0x14U
typedef uint32_t lv_color_format_t;
typedef int lv_display_t;
typedef struct {struct {uint32_t magic,cf,w,h,stride;} header;const uint8_t *data;uint32_t data_size;} lv_image_dsc_t;
static int display_width=240,display_height=320,allocs,live,fail_at;
static bool present=true;
static lv_display_t display;
static lv_display_t *lv_display_get_default(void){return present?&display:NULL;}
static int lv_display_get_horizontal_resolution(lv_display_t *d){assert(d==&display);return display_width;}
static int lv_display_get_vertical_resolution(lv_display_t *d){assert(d==&display);return display_height;}
static uint32_t lv_draw_buf_width_to_stride(uint32_t w,lv_color_format_t cf){return (w*(cf==LV_COLOR_FORMAT_ARGB8888?4:2)+3)&~3U;}
static void *heap_caps_malloc(size_t n,unsigned caps){assert(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));if(++allocs==fail_at)return NULL;void *p=malloc(n);assert(p);++live;return p;}
static void heap_caps_free(void *p){assert(live);--live;free(p);}
"""
main=r"""
static void check(unsigned w,unsigned h,bool valid) {
 uint32_t length=UI_IMG_HDR+w*h*2;
 uint8_t *bin=calloc(1,length);assert(bin);
 bin[0]=LV_IMAGE_HEADER_MAGIC;bin[1]=LV_COLOR_FORMAT_RGB565;
 bin[4]=w;bin[5]=w>>8;bin[6]=h;bin[7]=h>>8;
 allocs=0;
 lv_image_dsc_t *image=decode_image_bin(bin,length);
 assert((image!=NULL)==valid);
 if(image){assert(image->header.w==w && image->header.h==h);free_image_dsc(image);}
 assert(live==0);
 assert(decode_image_bin(bin,UI_IMG_HDR)==NULL);
 free(bin);
}
int main(void){
 check(232,224,true);check(312,144,false);
 display_width=320;display_height=240;
 check(312,144,true);check(320,240,true);
 check(324,144,false);check(312,244,false);check(0,144,false);
 fail_at=1;check(312,144,false);
 fail_at=2;check(312,144,false);
 fail_at=0;present=false;check(312,144,false);
 assert(decode_image_bin(NULL,0)==NULL);
}
"""
with tempfile.TemporaryDirectory() as directory:
    path=Path(directory)
    (path/'test.c').write_text(fixture+source[start:end]+main)
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
    subprocess.run([str(path/'test')],check=True)
print('PASS: production image decoder, portrait/landscape bounds, PSRAM and allocation failure cleanup')
