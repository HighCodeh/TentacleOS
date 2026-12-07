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

"""Run the online update screen with native LVGL and mocked update service."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
UI = ROOT / "firmware_p4/components/Applications/ui"
base = Path(sys.argv[1]).resolve()
stubs = base / "online-stubs"
stubs.mkdir(exist_ok=True)
notice = (UI / "screens/settings/system_update_ui.c").read_text().split("#include", 1)[0]
for name in ("esp_log.h", "control_skin_ui.h", "keyboard_ui.h", "notify_ui.h", "ota_service.h",
             "ui_chrome.h", "ui_manager.h", "ui_metrics.h", "ui_theme.h", "ui_scroll.h", "system_update_ui.h"):
    (stubs / name).write_text(notice + "#pragma once\n")
(stubs / "esp_err.h").write_text(notice + "#pragma once\ntypedef int esp_err_t;\n")
code = r"""
#include <assert.h>
#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "lvgl.h"
#include "ota_online.h"
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
#define NOTIFY_WARNING 1
#define UI_CHROME_HEADER_H 42
#define UI_CHROME_FOOTER_H 32
#define UI_SCROLL_STEP 24
#define INPUT_ACTION_PRESS 1
#define INPUT_BTN_BACK 1
#define INPUT_BTN_OK 2
#define INPUT_BTN_LEFT 3
#define INPUT_BTN_RIGHT 4
#define INPUT_BTN_UP 5
#define INPUT_BTN_DOWN 6
#define KEYBOARD_TEXT 0
#define SCREEN_SETTINGS_DEV 1
#define OTA_UPDATE_PATH "/sdcard/update/tentacleos.bin"
typedef struct {int action,button;} input_event_t;
typedef struct {const char *title,*initial;uint32_t max_chars,min_chars;int mode;} keyboard_config_t;
static struct {lv_color_t bg_secondary,border_accent,text_main,text_secondary;} current_theme;
static ota_online_snapshot_t snapshot;
static unsigned starts,cancels,exits;
static bool keyboard;
static ota_online_action_t last_action;
static const char *ota_get_current_version(void) {return "1.5.0";}
void ota_online_get(ota_online_snapshot_t *out) {*out=snapshot;}
void ota_online_cancel(void) {cancels++;}
void ota_online_load_server(char *out,size_t cap) {snprintf(out,cap,"10.110.232.192:8080");}
esp_err_t ota_online_start(ota_online_action_t action,const char *server,bool ethernet) {
  (void)ethernet;assert(server[0]);last_action=action;starts++;snapshot.is_busy=true;return ESP_OK;
}
#define ONLINE_DECIMAL_BASE 10
#define ONLINE_PORT_MAX 65535
#define ONLINE_DNS_LABEL_MAX 63
#define ONLINE_IPV4_OCTETS 4
#define ONLINE_NET_PRIVATE_A 10
#define ONLINE_NET_LOOPBACK 127
#define ONLINE_NET_PRIVATE_B 172
#define ONLINE_NET_PRIVATE_B_MIN 16
#define ONLINE_NET_PRIVATE_B_MAX 31
#define ONLINE_NET_PRIVATE_C 192
#define ONLINE_NET_PRIVATE_C_SECOND 168
#define ONLINE_NET_LINK_LOCAL 169
#define ONLINE_NET_LINK_LOCAL_SECOND 254
esp_err_t ota_online_normalize_server(const char *input, char *out, size_t capacity) {
  if (input == NULL || out == NULL || capacity == 0)
    return ESP_ERR_INVALID_ARG;
  while (isspace((unsigned char)*input))
    input++;
  const char *scheme = NULL;
  if (strncmp(input, "http://", sizeof("http://") - 1) == 0) {
    scheme = "http";
    input += sizeof("http://") - 1;
  } else if (strncmp(input, "https://", sizeof("https://") - 1) == 0) {
    scheme = "https";
    input += sizeof("https://") - 1;
  }
  size_t length = strlen(input);
  while (length && isspace((unsigned char)input[length - 1]))
    length--;
  if (length && input[length - 1] == '/')
    length--;
  if (!length || length >= OTA_ONLINE_URL_SIZE)
    return ESP_ERR_INVALID_ARG;
  char authority[OTA_ONLINE_URL_SIZE];
  for (size_t i = 0; i < length; i++) {
    unsigned char ch = (unsigned char)input[i];
    if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
          (ch >= '0' && ch <= '9') || ch == '-' || ch == '.' || ch == ':'))
      return ESP_ERR_INVALID_ARG;
    authority[i] = (char)tolower(ch);
  }
  authority[length] = 0;
  char *port = strchr(authority, ':');
  size_t host_length = port ? (size_t)(port - authority) : length;
  if (port) {
    uint32_t value = 0;
    if (port[1] == 0)
      return ESP_ERR_INVALID_ARG;
    for (const char *digit = port + 1; *digit; digit++) {
      if (*digit < '0' || *digit > '9')
        return ESP_ERR_INVALID_ARG;
      value = value * ONLINE_DECIMAL_BASE + (uint32_t)(*digit - '0');
      if (value > ONLINE_PORT_MAX)
        return ESP_ERR_INVALID_ARG;
    }
    if (value == 0)
      return ESP_ERR_INVALID_ARG;
  }
  if (host_length == 0)
    return ESP_ERR_INVALID_ARG;
  size_t label_length = 0;
  bool numeric = true;
  for (size_t i = 0; i < host_length; i++) {
    char ch = authority[i];
    if (ch == '.') {
      if (label_length == 0 || authority[i - 1] == '-')
        return ESP_ERR_INVALID_ARG;
      label_length = 0;
    } else {
      if (ch == '-' && label_length == 0)
        return ESP_ERR_INVALID_ARG;
      if (++label_length > ONLINE_DNS_LABEL_MAX)
        return ESP_ERR_INVALID_ARG;
      if (ch < '0' || ch > '9')
        numeric = false;
    }
  }
  if (label_length == 0 || authority[host_length - 1] == '-')
    return ESP_ERR_INVALID_ARG;
  bool local = false;
  if (numeric) {
    unsigned octets[ONLINE_IPV4_OCTETS] = {0};
    unsigned part = 0;
    for (size_t i = 0; i < host_length; i++) {
      if (authority[i] == '.') {
        if (++part >= ONLINE_IPV4_OCTETS)
          return ESP_ERR_INVALID_ARG;
      } else {
        octets[part] = octets[part] * ONLINE_DECIMAL_BASE + (unsigned)(authority[i] - '0');
        if (octets[part] > UINT8_MAX)
          return ESP_ERR_INVALID_ARG;
      }
    }
    if (part != ONLINE_IPV4_OCTETS - 1)
      return ESP_ERR_INVALID_ARG;
    local = octets[0] == ONLINE_NET_PRIVATE_A || octets[0] == ONLINE_NET_LOOPBACK ||
            (octets[0] == ONLINE_NET_PRIVATE_B && octets[1] >= ONLINE_NET_PRIVATE_B_MIN &&
             octets[1] <= ONLINE_NET_PRIVATE_B_MAX) ||
            (octets[0] == ONLINE_NET_PRIVATE_C && octets[1] == ONLINE_NET_PRIVATE_C_SECOND) ||
            (octets[0] == ONLINE_NET_LINK_LOCAL && octets[1] == ONLINE_NET_LINK_LOCAL_SECOND);
  } else {
    local = memchr(authority, '.', host_length) == NULL ||
            (host_length > sizeof(".local") - 1 &&
             memcmp(authority + host_length - (sizeof(".local") - 1), ".local", sizeof(".local") - 1) == 0);
  }
  int written = snprintf(out, capacity, "%s://%s", scheme ? scheme : local ? "http" : "https", authority);
  return written >= 0 && (size_t)written < capacity && written < OTA_ONLINE_URL_SIZE
             ? ESP_OK : ESP_ERR_INVALID_ARG;
}
static const char *esp_err_to_name(int err) {(void)err;return "error";}
static void notify(int type,const char *s) {(void)type;(void)s;}
static bool keyboard_is_open(void) {return keyboard;}
static void keyboard_close(void) {keyboard=false;}
static void keyboard_open_config(const keyboard_config_t *c,void (*cb)(const char *,void *),void *ctx) {
  assert(c->max_chars==223);keyboard=true;(void)cb;(void)ctx;
}
static void ui_input_set_screen_handler(void (*cb)(const input_event_t *,void *),void *ctx) {(void)cb;(void)ctx;}
static void ui_switch_screen(int id) {assert(id==SCREEN_SETTINGS_DEV);exits++;}
static int ui_screen_w(void) {return lv_display_get_horizontal_resolution(NULL);}
static int ui_screen_h(void) {return lv_display_get_vertical_resolution(NULL);}
static lv_obj_t *ui_chrome_screen_create(void) {return lv_obj_create(NULL);}
static void ui_chrome_header(lv_obj_t *p,const char *title,const char *icon) {
  (void)icon;lv_obj_t *o=lv_label_create(p);lv_label_set_text(o,title);lv_obj_align(o,LV_ALIGN_TOP_MID,0,8);
}
static void ui_chrome_footer(lv_obj_t *p,const char *hint) {
  lv_obj_t *o=lv_label_create(p);lv_label_set_text(o,hint);lv_obj_set_width(o,ui_screen_w());
  lv_obj_set_style_text_font(o,&lv_font_montserrat_12,0);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);
}
static void ui_screen_load(lv_obj_t *o) {lv_screen_load(o);}
static lv_obj_t *control_skin_progress_create(lv_obj_t *p) {return lv_bar_create(p);}
static lv_obj_t *control_skin_card_create(lv_obj_t *p,int w,int h) {
  lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,w,h);return o;
}
static void ui_scroll_vertical(lv_obj_t *o) {lv_obj_set_scroll_dir(o,LV_DIR_VER);}
static void ui_scroll_move(lv_obj_t *o,int y) {lv_obj_scroll_by(o,0,-y,LV_ANIM_OFF);}
""" + f'#include "{UI}/screens/settings/system_update_ui.c"\n' + r"""
static uint8_t frame[320*320*3];
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *b) {
  int w=lv_area_get_width(a),width=lv_display_get_horizontal_resolution(d);
  for(int y=a->y1;y<=a->y2;y++)for(int x=a->x1;x<=a->x2;x++) {
    unsigned i=((y-a->y1)*w+x-a->x1)*2;
    unsigned v=b[i]|(b[i+1]<<8),o=(y*width+x)*3;
    frame[o]=((v>>11)&31)*255/31;frame[o+1]=((v>>5)&63)*255/63;frame[o+2]=(v&31)*255/31;
  }
  lv_display_flush_ready(d);
}
static void save_frame(const char *name) {
  lv_refr_now(NULL);FILE *f=fopen(name,"wb");assert(f);
  fprintf(f,"P6\n%d %d\n255\n",ui_screen_w(),ui_screen_h());
  fwrite(frame,3,ui_screen_w()*ui_screen_h(),f);fclose(f);
}
static void press(int button) {input_event_t e={.action=INPUT_ACTION_PRESS,.button=button};update_input(&e,NULL);}
int main(void) {
  lv_init();lv_display_t *d=lv_display_create(240,320);static uint8_t pixels[320*40*2];
  lv_display_set_buffers(d,pixels,NULL,sizeof(pixels),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);
  for(int wide=0;wide<2;wide++)for(int light=0;light<2;light++) {
    lv_display_set_resolution(d,wide?320:240,wide?240:320);
    current_theme.bg_secondary=lv_color_hex(light?0xeeeeee:0x202030);
    current_theme.text_main=lv_color_hex(light?0:0xffffff);
    current_theme.text_secondary=current_theme.text_main;current_theme.border_accent=lv_color_hex(0x9955ff);
    memset(&snapshot,0,sizeof(snapshot));ui_system_update_open();assert(s_timer);
    lv_obj_update_layout(s_screen);lv_area_t area;lv_obj_get_coords(s_body,&area);
    assert(area.x1>=0&&area.x2<ui_screen_w()&&area.y1>=42&&area.y2<ui_screen_h()-32);
    assert(lv_color_eq(lv_obj_get_style_text_color(s_status,0),current_theme.text_main));
    unsigned before=starts;press(INPUT_BTN_OK);assert(starts==before+1&&last_action==OTA_ONLINE_CHECK);
    press(INPUT_BTN_OK);assert(starts==before+1);
    snapshot.is_busy=false;snapshot.state=OTA_ONLINE_CURRENT;refresh(NULL);
    assert(strcmp(lv_label_get_text(s_title),"You're up to date")==0);
    before=starts;press(INPUT_BTN_OK);assert(starts==before+1&&last_action==OTA_ONLINE_CHECK);
    snapshot.is_busy=false;snapshot.state=OTA_ONLINE_NEWER_INSTALLED;refresh(NULL);
    assert(strcmp(lv_label_get_text(s_title),"You're ahead")==0);
    snapshot.is_busy=false;snapshot.state=OTA_ONLINE_AVAILABLE;strcpy(snapshot.version,"1.6.0");
    press(INPUT_BTN_OK);assert(last_action==OTA_ONLINE_DOWNLOAD);
    snapshot.is_busy=false;snapshot.state=OTA_ONLINE_READY;
    before=starts;press(INPUT_BTN_OK);assert(s_confirm_install&&starts==before);
    press(INPUT_BTN_BACK);assert(!s_confirm_install);press(INPUT_BTN_OK);press(INPUT_BTN_OK);
    assert(starts==before+1&&last_action==OTA_ONLINE_INSTALL);
    snapshot.state=OTA_ONLINE_INSTALLING_C5;snapshot.received=1024;snapshot.total=2048;snapshot.percent=50;
    strcpy(snapshot.message,"Installing C5");refresh(s_timer);assert(lv_bar_get_value(s_bar)==50);
    if(!light)save_frame(wide?"ota-landscape.ppm":"ota-portrait.ppm");
    before=exits;press(INPUT_BTN_BACK);assert(exits==before);
    snapshot.is_busy=false;snapshot.state=OTA_ONLINE_FAILED;strcpy(snapshot.message,"Long error: download interrupted. Please reconnect and check the release again.");
    refresh(s_timer);press(INPUT_BTN_DOWN);press(INPUT_BTN_UP);
    before=cancels;ui_system_update_close();ui_system_update_close();assert(s_timer==NULL&&cancels>=before+2);
    lv_obj_t *old=s_screen;lv_screen_load(lv_obj_create(NULL));lv_obj_delete(old);assert(s_screen==NULL);
  }
  lv_display_delete(d);lv_deinit();puts("PASS: update UI portrait/landscape, theme, confirmation, progress, cancel and teardown");
}
"""
test = base / "online_ui_test.c"
test.write_text(notice + code)
subprocess.run(["cc", "-std=gnu11", "-g", "-fsanitize=undefined", "-DLV_CONF_INCLUDE_SIMPLE", "-DLV_KCONFIG_IGNORE",
    str(test), "-I"+str(stubs), "-I"+str(base), "-I"+str(ROOT/"firmware_p4/components/Service/ota/include"),
    "-I"+str(ROOT/"firmware_p4/managed_components/lvgl__lvgl"), str(base/"build/lvgl-build/lib/liblvgl.a"),
    "-lm", "-o", str(base/"online_ui_test")], check=True)
subprocess.run([str(base/"online_ui_test")], check=True, timeout=30, cwd=base)
