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

"""Exercise bounded wallpaper PNG loading with the production LVGL decoder.
Pass the native LVGL test directory produced by tools/highboy/test_ui.command.
"""
from pathlib import Path
import subprocess
import sys
import tempfile
import struct
import zlib
ROOT = Path(__file__).resolve().parents[2]
BASE = Path(sys.argv[1]).resolve()
LVGL = ROOT / "firmware_p4/managed_components/lvgl__lvgl"
source = (ROOT / "firmware_p4/components/Applications/ui/components/wallpaper/wallpaper_view.c").read_text()
def function(signature):
    start = source.index(signature)
    end = source.index("{", start) + 1
    depth = 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]
def png(width, height, pixels):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(pixels)) + chunk(b"IEND", b"")
with tempfile.TemporaryDirectory(prefix="wallpaper-png-") as folder:
    work = Path(folder)
    samples = [png(1, 1, b"\0\xff\0\0\xff"), png(65537, 1, b""), png(1024, 1024, b""), png(1, 1, bytes(3000000)), b"not a PNG", png(1, 1, b"\0\xff\0\0\xff")[:35], png(640, 480, (b"\0" + b"\xff\0\0\xff" * 640) * 480)]
    for i, data in enumerate(samples):
        (work / f"{i}.png").write_bytes(data)
    defines = "\n".join(line for line in source.splitlines() if line.startswith("#define "))
    code = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "lvgl.h"
#include "src/libs/lodepng/lodepng.h"
#include "src/misc/cache/instance/lv_image_cache.h"
#define WALLPAPER_MAX_PIXELS 76800U
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define ESP_LOGE(...) ((void)0)
static bool fail_input;
static void *heap_caps_malloc(size_t n, int caps) {assert(caps==3);return fail_input?NULL:malloc(n);}
typedef struct {lv_obj_t *layer,*image;lv_timer_t *timer;void *stream;uint16_t *pixels;char source[512];lv_draw_buf_t *png_buffer;lv_image_dsc_t descriptor;} wallpaper_view_t;
static int stream_closes;
static void wallpaper_stream_close(void *s) {if(s){stream_closes++;free(s);}}
static void noop(lv_timer_t *t) {(void)t;}
''' + defines + "\n" + function("static bool jpeg_signature_valid(") + "\n" + function("static bool image_dimensions_valid(") + "\n" + function("static bool load_png(") + "\n" + function("static void release_media(") + r'''
int main(int argc,char **argv) {
 assert(argc==2);lv_init();
 void *extra=malloc(3*1024*1024);assert(extra);lv_mem_pool_t pool=lv_mem_add_pool(extra,3*1024*1024);assert(pool);
 lv_display_t *display=lv_display_create(240,320);assert(display);
 for(int repeat=0;repeat<5;repeat++)for(int i=0;i<7;i++) {
  char path[1024];snprintf(path,sizeof(path),"%s/%d.png",argv[1],i);
  struct stat st;assert(stat(path,&st)==0);
  wallpaper_view_t view={.layer=lv_obj_create(lv_screen_active())};
  assert(!jpeg_signature_valid(path));
  bool ok=load_png(&view,path,st.st_size);if(ok!=(i==0 || i==6))fprintf(stderr,"Unexpected PNG result: repeat=%d fixture=%d ok=%d\n",repeat,i,ok);assert(ok==(i==0 || i==6));
  if(ok) {lv_color32_t *pixel=(void *)view.png_buffer->data;assert(pixel->red==255 && pixel->blue==0);}
  view.timer=lv_timer_create(noop,50,NULL);view.stream=malloc(1);view.pixels=malloc(10);
  int closed=stream_closes;release_media(&view);release_media(&view);
  assert(stream_closes==closed+1 && !view.timer && !view.stream && !view.pixels && !view.image && !view.png_buffer);
  lv_obj_delete(view.layer);
 }
 char path[1024];snprintf(path,sizeof(path),"%s/0.png",argv[1]);struct stat st;assert(stat(path,&st)==0);
 wallpaper_view_t view={.layer=lv_obj_create(lv_screen_active())};fail_input=true;
 assert(!load_png(&view,path,st.st_size) && !view.png_buffer && !view.image);lv_obj_delete(view.layer);
 lv_display_delete(display);lv_deinit();free(extra);
 puts("PASS: valid PNG colors, full-width IHDR rejection, pixel limit, inflation bomb, malformed/truncated input, PSRAM failure, repeated cleanup");
}
'''
    (work / "test.c").write_text(source.split("#include")[0] + code)
    subprocess.run(["cc", "-std=c11", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-DLV_CONF_INCLUDE_SIMPLE", "-DLV_KCONFIG_IGNORE", "-DLV_USE_LODEPNG=1", "-I"+str(BASE), "-I"+str(LVGL), str(work/"test.c"), str(LVGL/"src/libs/lodepng/lodepng.c"), str(BASE/"build/lvgl-build/lib/liblvgl.a"), "-lm", "-o", str(work/"test")], check=True)
    subprocess.run([str(work/"test"), str(work)], check=True, timeout=30)
