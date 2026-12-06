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

"""Native game UI builders retain gameplay layouts while sharing result cards."""
from pathlib import Path
import subprocess,sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"game-layout"
WORK.mkdir(parents=True,exist_ok=True)
NOTICE=(UI/"screens/games/snake_ui.c").read_text().split("#include",1)[0]
(WORK/"esp_err.h").write_text(NOTICE+"#pragma once\ntypedef int esp_err_t;\n")
(WORK/"esp_log.h").write_text(NOTICE+"#pragma once\n#define ESP_LOGE(tag,...) ((void)(tag))\n")
(WORK/"assets_manager.h").write_text(NOTICE+'#pragma once\n#include "lvgl.h"\nstatic inline lv_image_dsc_t *assets_get(const char *p){(void)p;return NULL;}\n')
def function(source,signature):
 start=source.index(signature);end=source.index("{",start)+1;depth=1
 while depth:
  depth+=(source[end]=="{")-(source[end]=="}");end+=1
 return source[start:end]+"\n"
for game in ("snake","breakout"):
 source=(UI/f"screens/games/{game}_ui.c").read_text()
 code=r'''
#include <assert.h>
#include <stdio.h>
#include "lvgl.h"
#include "ui_theme.h"
#include "ui_metrics.h"
#include "ui_chrome.h"
#include "control_skin_ui.h"
#include "esp_log.h"
ui_theme_t current_theme;
static const char *TAG="GAME_TEST";
#define NOTIFY_WARNING 1
#define SCREEN_GAMES_MENU 1
static unsigned allocations,fail_at,backs;
static bool fails(void){return ++allocations==fail_at;}
static lv_obj_t *object(lv_obj_t *p){return fails()?NULL:lv_obj_create(p);}
static lv_obj_t *label(lv_obj_t *p){return fails()?NULL:lv_label_create(p);}
static lv_obj_t *card(lv_obj_t *p,int w,int h){return fails()?NULL:control_skin_card_create(p,w,h);}
static lv_timer_t *timer(lv_timer_cb_t cb,uint32_t ms,void *u){return fails()?NULL:lv_timer_create(cb,ms,u);}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h){(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
static uint32_t load_best(void){return 0;}
static void notify(int n,const char *s){(void)n;(void)s;}
static void ui_switch_screen(int n){assert(n==SCREEN_GAMES_MENU);++backs;}
static void tick_cb(lv_timer_t *t){(void)t;}
static void handle_input(void){}
static void ui_input_set_screen_handler(void(*fn)(void),void *u){(void)fn;(void)u;}
static void ui_screen_load_owned(lv_obj_t **owner,lv_obj_t *screen){*owner=screen;lv_screen_load(screen);}
#define lv_obj_create object
#define lv_label_create label
#define control_skin_card_create card
#define lv_timer_create timer
'''
 code+=source[source.index("#define MESSAGE_MARGIN"):source.index("static uint32_t load_best(")]
 code+='static void reset_game(void){lv_label_set_text(s_msg_lbl,"Game over\\nOK restart / BACK exit");}\n'
 if game=="breakout":code+=function(source,"static lv_obj_t *make_rect(")
 for signature in (f"void ui_{game}_stop(","static void on_delete(",f"void ui_{game}_open("):
  code+=function(source,signature)
 code+=f"\n#define OPEN ui_{game}_open\n#define STOP ui_{game}_stop\n"
 code+=r'''
#undef lv_obj_create
#undef lv_label_create
#undef control_skin_card_create
#undef lv_timer_create
int main(void){
 lv_init();lv_display_t *d=lv_display_create(240,320);
 for(unsigned wide=0;wide<2;++wide)for(unsigned light=0;light<2;++light){
  lv_display_set_resolution(d,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.bg_item_top=lv_color_hex(light?0xdddddd:0x222222)};
  unsigned total=0;
  for(unsigned failure=0;failure<=total;++failure){
   allocations=0;fail_at=failure;unsigned before=backs;OPEN();
   if(failure&&failure<total){assert(!s_screen&&!s_timer&&backs==before+1);continue;}
   assert(s_screen);lv_obj_update_layout(s_screen);
   if(!failure){total=allocations;assert(s_timer);}else assert(!s_timer);
   lv_area_t a;lv_obj_get_coords(s_msg_panel,&a);assert(a.x1>=0&&a.x2<ui_screen_w()&&a.y1>=0&&a.y2<ui_screen_h());
   assert(lv_color_eq(lv_obj_get_style_text_color(s_msg_lbl,0),current_theme.text_main));
   lv_obj_t *old=s_screen;lv_screen_load(lv_obj_create(NULL));lv_obj_delete(old);assert(!s_screen&&!s_timer);STOP();
  }
 }
 puts("PASS: actual game builder shared card/theme/bounds, all allocation failures, timer fallback and delete cleanup; gameplay mocked");
}
'''
 (WORK/"test.c").write_text(NOTICE+code)
 command=["cc","-std=gnu11","-g","-fsanitize=undefined,bounds","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
 for folder in (WORK,BASE,UI/"include",UI/"components/chrome/include",UI/"components/button/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):
  command+=["-I"+str(folder)]
 command += [str(WORK/"test.c"),str(UI/"components/button/control_skin_ui.c"),str(UI/"components/button/control_glyphs.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
 subprocess.run(command,check=True,timeout=60)
 subprocess.run([str(WORK/"test")],check=True,timeout=30)
