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

"""Render the production Signal Locator with synthetic radio snapshots.

Usage: test_wifi_signal_locator_ui.py HOST_LVGL_DIR OUTPUT_DIR
HOST_LVGL_DIR contains lv_conf.h and build/lvgl-build/lib/liblvgl.a, as used by
other host UI tests. This never builds firmware or accesses radio hardware.
"""
from pathlib import Path
import argparse
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/'firmware_p4/components/Applications/ui'
WIFI=ROOT/'firmware_p4/components/Applications/wifi'
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("host_lvgl", type=Path)
parser.add_argument("output", type=Path)
args = parser.parse_args()
BASE = args.host_lvgl.resolve()
WORK = args.output.resolve()
if not (BASE / "build/lvgl-build/lib/liblvgl.a").is_file():
    parser.error("host_lvgl must contain build/lvgl-build/lib/liblvgl.a")
WORK.mkdir(parents=True,exist_ok=True)
NOTICE=(UI/'screens/wifi/wifi_signal_locator_ui.c').read_text().split('#include',1)[0]
for name in ('ui_chrome.h','ui_metrics.h','ui_theme.h','ui_feedback.h','input_manager.h','ui_manager.h','esp_timer.h','led_control.h','mac_vendor.h','audio_i2s.h'):
    (WORK/name).write_text(NOTICE+'#pragma once\n')
(WORK/'esp_attr.h').write_text(NOTICE+'#define EXT_RAM_BSS_ATTR\n')
(WORK/'esp_log.h').write_text(NOTICE+'#define ESP_LOGE(tag, ...) ((void)(tag))\n#define ESP_LOGI(tag, ...) ((void)(tag))\n#define ESP_LOGW(tag, ...) ((void)(tag))\n')
(WORK/'esp_err.h').write_text(NOTICE+"""#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_NOT_FOUND 0x105
""")
code=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "wifi_live_scan.h"
#include "wifi_ap_inspect.h"
#define UI_CHROME_HEADER_H 42
#define UI_CHROME_FOOTER_H 32
#define UI_FB_NAV 1
#define UI_FB_SELECT 2
#define UI_FB_READ 3
#define UI_FB_BACK 4
#define UI_FB_ERROR 5
enum {INPUT_ACTION_PRESS,INPUT_ACTION_REPEAT,INPUT_ACTION_RELEASE,INPUT_ACTION_LONG_PRESS};
enum {INPUT_BTN_BACK,INPUT_BTN_UP,INPUT_BTN_DOWN,INPUT_BTN_LEFT,INPUT_BTN_RIGHT,INPUT_BTN_OK};
typedef struct {int button,action;} input_event_t;
static struct {lv_color_t icon_info,icon_coverflow,screen_base,bg_primary,bg_secondary,text_main,text_secondary,border_accent,border_selected,border_inactive,bg_item_top,bg_item_bot,border_interface,protocol_wifi;} current_theme;
static int ui_screen_w(void){return lv_display_get_horizontal_resolution(NULL);}
static int ui_screen_h(void){return lv_display_get_vertical_resolution(NULL);}
static unsigned feedback_cues;
static void ui_feedback(int event){if (event == UI_FB_NAV) feedback_cues++;}
'''
def function(source, signature):
    start=source.index(signature);opening=source.index('{',start);depth=1;end=opening+1
    while depth:
        depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[start:end]+'\n'
# Render the same header widgets/assets with explicit, simulated status readings.
header = (UI / "components/header/header_ui.c").read_text()
code += "\n#define LCD_V_RES 320\n"
code += "\n".join(line for line in header.splitlines() if line.startswith(
    ("#define HEADER_HEIGHT", "#define HEADER_ACTIVE_TINT_HEX", "#define BATTERY_"))) + "\n"
code += r'''
static lv_font_t *inter_font;
static lv_image_dsc_t *wifi_dscs[4], *battery_dscs[BATTERY_FRAME_COUNT];
static const char *wifi_paths[]={"wifi_icon_0","wifi_icon_1","wifi_icon_2","wifi_icon_3"};
static const char *battery_paths[]={"battery_1","battery_2","battery_3","battery_4"};
static bool s_sd_mounted=true;
static struct {bool enabled;} g_config_wifi={true},g_config_ble={true};
static bool bluetooth_service_is_running_cached(void){return false;}
static bool bluetooth_visible(void){return false;}
static bool wifi_service_is_active(void){return true;}
static bool wifi_service_is_connected(void){return true;}
typedef struct {bool valid,present,charging,vbus_present,is_soc_estimated;int soc;} battery_snapshot_t;
static bool battery_service_get(battery_snapshot_t *out){*out=(battery_snapshot_t){.valid=true,.present=true,.soc=76};return true;}
static battery_snapshot_t battery_display_snapshot(void){battery_snapshot_t out; battery_service_get(&out); return out;}
static bool sys_time_format_local(char *out,size_t n,const char *fmt){(void)fmt;snprintf(out,n,"12:30");return true;}
static void *font_open(lv_fs_drv_t *drv,const char *path,lv_fs_mode_t mode){(void)drv;(void)mode;return fopen(path,"rb");}
static lv_fs_res_t font_close(lv_fs_drv_t *drv,void *file){(void)drv;return fclose(file)==0?LV_FS_RES_OK:LV_FS_RES_UNKNOWN;}
static lv_fs_res_t font_read(lv_fs_drv_t *drv,void *file,void *buffer,uint32_t count,uint32_t *read){(void)drv;*read=fread(buffer,1,count,file);return ferror(file)?LV_FS_RES_UNKNOWN:LV_FS_RES_OK;}
static lv_fs_res_t font_seek(lv_fs_drv_t *drv,void *file,uint32_t position,lv_fs_whence_t origin){(void)drv;return fseek(file,position,origin==LV_FS_SEEK_SET?SEEK_SET:origin==LV_FS_SEEK_CUR?SEEK_CUR:SEEK_END)==0?LV_FS_RES_OK:LV_FS_RES_UNKNOWN;}
static lv_fs_res_t font_tell(lv_fs_drv_t *drv,void *file,uint32_t *position){(void)drv;long n=ftell(file);if(n<0)return LV_FS_RES_UNKNOWN;*position=n;return LV_FS_RES_OK;}
static void font_fs_init(void){static lv_fs_drv_t drv;lv_fs_drv_init(&drv);drv.letter='A';drv.open_cb=font_open;drv.close_cb=font_close;drv.read_cb=font_read;drv.seek_cb=font_seek;drv.tell_cb=font_tell;lv_fs_drv_register(&drv);}
'''
from PIL import Image
import json
asset_names = [f"wifi_icon_{i}" for i in range(4)] + [f"battery_{i}" for i in range(1, 5)]
for i, name in enumerate(asset_names):
    asset = Image.open(ROOT / "firmware_p4/assets/icons" / (name + ".png")).convert("RGBA")
    pixels = asset.tobytes("raw", "BGRA")
    code += f"static const uint8_t header_pixels_{i}[]={{" + ",".join(map(str, pixels)) + "};\n"
    code += f"static lv_image_dsc_t header_asset_{i}={{.header={{.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_ARGB8888,.w={asset.width},.h={asset.height},.stride={asset.width * 4}}},.data_size={len(pixels)},.data=header_pixels_{i}}};\n"
code += "static lv_image_dsc_t *assets_get(const char *path){\n"
for i, name in enumerate(asset_names):
    code += f'if(strstr(path,"{name}"))return &header_asset_{i};\n'
code += "return NULL;}\n"
for signature in ("static void apply_active_tint(", "static void header_set_clock_label(",
                  "static int battery_level_frame(", "static void battery_charge_anim_cb(",
                  "static void battery_render(", "static lv_obj_t *battery_cluster_create(",
                  "void header_ui_attach_status_snapshot(", "void header_ui_create_snapshot("):
    part = function(header, signature)
    part = part.replace('"A:assets/fonts/Inter.bin"', json.dumps("A:" + str(ROOT / "firmware_p4/assets/fonts/Inter.bin")))
    code += part
code += "static bool s_status_enabled=true;\nstatic void header_ui_create(lv_obj_t *root){header_ui_create_snapshot(root); }\n"
code += "static void ui_chrome_compose_title(char *out,size_t n,const char *title){snprintf(out,n,\"%s\",title); }\n"
chrome = (UI / "components/chrome/ui_chrome.c").read_text()
code += '\n#include "esp_log.h"\n'
for signature in ("lv_obj_t *ui_chrome_light_title(", "static lv_obj_t *make_header_container(", "lv_obj_t *ui_chrome_header("):
    code += function(chrome, signature).replace("TAG", '"UI_CHROME"')
code += '\n#include "esp_log.h"\n#include "src/misc/cache/instance/lv_image_cache.h"\n#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_8BIT 2\n#define heap_caps_calloc(n, size, caps) calloc(n, size)\n'
code += "#define GRADIENT_TILE_W" + (UI / "components/chrome/ui_chrome.c").read_text().split("#define GRADIENT_TILE_W", 1)[1]
code += f'\n#define TAG control_skin_tag\n#include "{UI / "components/button/control_skin_ui.c"}"\n#undef TAG\n'

(WORK/'wifi_service.h').write_text(NOTICE+"""#pragma once
#include <stdint.h>
typedef enum {WIFI_AUTH_OPEN,WIFI_AUTH_WEP,WIFI_AUTH_WPA_PSK,WIFI_AUTH_WPA2_PSK,
WIFI_AUTH_WPA_WPA2_PSK,WIFI_AUTH_WPA2_ENTERPRISE,WIFI_AUTH_WPA3_PSK,WIFI_AUTH_WPA2_WPA3_PSK,
WIFI_AUTH_WPA3_ENT_192,WIFI_AUTH_OWE} wifi_auth_mode_t;
typedef struct {uint8_t ssid[33], bssid[6], primary; int8_t rssi; wifi_auth_mode_t authmode;} wifi_ap_record_t;
""")
(WORK/'spi_protocol.h').write_text(NOTICE+'#pragma once\n#define SPI_WIFI_BAND_DUAL 0\n#define SPI_WIFI_BAND_2G 1\n#define SPI_WIFI_BAND_5G 2\n')
code += function(chrome, 'lv_obj_t *ui_chrome_screen_create(').replace("TAG", '"UI_CHROME"')

for signature in ("void ui_chrome_footer_set_text(", "lv_obj_t *ui_chrome_footer("):
    code += function(chrome, signature).replace("TAG", '"UI_CHROME"')

code += r'''
enum { SCREEN_WIFI_MENU, SCREEN_WIFI_SIGNAL_LOCATOR };
static wifi_ap_record_t fixtures[WIFI_LIVE_SCAN_MAX_APS];
static wifi_live_scan_observation_t observations[WIFI_LIVE_SCAN_MAX_APS];
static wifi_live_scan_status_t fixture_status;
static wifi_ap_inspect_snapshot_t fixture_inspect;
static unsigned scan_starts, scan_stops, inspect_starts, inspect_stops, navigations;
static unsigned snapshot_reads, timer_creates, timer_deletes;
static unsigned audio_requests, audio_accepted, audio_cancels;
static uint16_t audio_frequency, audio_duration;
static uint32_t audio_max_age;
static bool audio_can_accept = true;
static int16_t fixture_filtered_offset;
static bool fixture_history_gap;
static bool fail_timer, fail_root;
static unsigned fail_label_at, label_creates;
static esp_err_t scan_start_error, inspect_start_error;
static int current_screen = SCREEN_WIFI_SIGNAL_LOCATOR;
static void (*input_cb)(const input_event_t *, void *);
void ui_wifi_signal_locator_stop(void);
static int64_t esp_timer_get_time(void) { return (int64_t)lv_tick_get() * 1000; }
static int ui_current_screen(void) { return current_screen; }
static void ui_screen_load(lv_obj_t *root) {
  lv_obj_set_style_text_color(root, current_theme.text_main, 0);
  lv_screen_load(root);
}
static void clear_slot(lv_event_t *event) {
  lv_obj_t **slot = lv_event_get_user_data(event);
  if (slot != NULL && *slot == lv_event_get_target(event)) *slot = NULL;
}
static void ui_screen_load_owned(lv_obj_t **slot, lv_obj_t *root) {
  *slot = root;
  lv_obj_add_event_cb(root, clear_slot, LV_EVENT_DELETE, slot);
  ui_screen_load(root);
}
static void ui_input_set_screen_handler(void (*cb)(const input_event_t *, void *), void *ctx) {
  assert(ctx == NULL); input_cb = cb;
}
static void ui_switch_screen(int screen) {
  lv_obj_t *previous = lv_screen_active();
  ui_wifi_signal_locator_stop();
  current_screen = screen;
  input_cb = NULL;
  navigations++;
  ui_screen_load(ui_chrome_screen_create());
  lv_obj_delete(previous);
}
static void led_signal_info(void) {}
static void led_signal_warning(void) {}
static void led_signal_error(void) {}
static bool audio_i2s_locator_cue(uint16_t hz, uint16_t duration_ms, uint32_t max_age_ms) {
  assert(hz >= 900 && hz <= 2400);
  assert(duration_ms >= 35 && duration_ms <= 55);
  assert(max_age_ms > 0 && max_age_ms <= 1000);
  audio_requests++; audio_frequency = hz; audio_duration = duration_ms;
  audio_max_age = max_age_ms;
  if (audio_can_accept) audio_accepted++;
  return audio_can_accept;
}
static void audio_i2s_locator_cancel(void) { audio_cancels++; }
static const char *mac_vendor_get_name(const uint8_t *mac) {
  return mac[0] & 2 ? "Randomized" : "Synthetic fixture vendor";
}
esp_err_t wifi_live_scan_start(uint8_t band) {
  assert(band == SPI_WIFI_BAND_DUAL);
  assert(!fixture_status.is_running && !fixture_inspect.is_busy);
  scan_starts++;
  if (scan_start_error != ESP_OK) return scan_start_error;
  fixture_status = (wifi_live_scan_status_t){.is_running = true};
  return ESP_OK;
}
esp_err_t wifi_live_scan_resume(void) {
  assert(!fixture_status.is_running && !fixture_inspect.is_busy);
  scan_starts++; fixture_status.is_running = true; return ESP_OK;
}
void wifi_live_scan_stop(void) { scan_stops++; }
void wifi_live_scan_get_status(wifi_live_scan_status_t *out) {
  snapshot_reads++; *out = fixture_status;
}
esp_err_t wifi_live_scan_get_entry(uint16_t index, wifi_ap_record_t *ap,
                                  wifi_live_scan_observation_t *observation) {
  if (index >= fixture_status.count) return ESP_ERR_NOT_FOUND;
  if (ap != NULL) *ap = fixtures[index];
  if (observation != NULL) *observation = observations[index];
  return ESP_OK;
}
esp_err_t wifi_live_scan_get_record(uint16_t index, wifi_ap_record_t *ap) {
  return wifi_live_scan_get_entry(index, ap, NULL);
}
esp_err_t wifi_live_scan_get_observation(uint16_t index, wifi_live_scan_observation_t *observation) {
  return wifi_live_scan_get_entry(index, NULL, observation);
}
esp_err_t wifi_ap_inspect_start(const wifi_ap_record_t *ap) {
  assert(ap != NULL && !fixture_inspect.is_busy);
  inspect_starts++;
  fixture_inspect = (wifi_ap_inspect_snapshot_t){.ap = *ap};
  if (inspect_start_error != ESP_OK) return inspect_start_error;
  fixture_inspect.is_busy = true;
  return ESP_OK;
}
void wifi_ap_inspect_stop(void) { inspect_stops++; }
bool wifi_ap_inspect_is_busy(void) { return fixture_inspect.is_busy; }
void wifi_ap_inspect_snapshot(wifi_ap_inspect_snapshot_t *out) {
  snapshot_reads++; *out = fixture_inspect;
}
bool wifi_ap_inspect_signal_read(const uint8_t *mac, wifi_signal_reading_t *out) {
  const wifi_live_scan_observation_t *observation = NULL;
  int8_t rssi = 0;
  bool has_signal = false;
  if (memcmp(mac, fixture_inspect.ap.bssid, 6) == 0) {
    observation = &fixture_inspect.signal;
    rssi = fixture_inspect.ap.rssi;
    has_signal = fixture_inspect.has_signal;
  } else {
    for (unsigned index = 0; index < fixture_inspect.client_count; index++) {
      if (memcmp(mac, fixture_inspect.clients[index].mac, 6) == 0) {
        observation = &fixture_inspect.clients[index].signal;
        rssi = fixture_inspect.clients[index].rssi;
        has_signal = fixture_inspect.clients[index].has_rssi;
        break;
      }
    }
  }
  *out = (wifi_signal_reading_t){0};
  if (observation == NULL || !has_signal) return false;
  // These are synchronized service-result fixtures, not a second DSP implementation.
  out->rssi = rssi + fixture_filtered_offset;
  out->raw_rssi = rssi;
  out->age_ms = lv_tick_get() - observation->last_seen_ms;
  out->sample_count = LV_MIN(observation->samples, 5);
  out->valid = observation->samples > 0 && out->age_ms < WIFI_SIGNAL_STALE_MS;
  out->stable = out->valid && out->sample_count >= 3;
  unsigned count = LV_MIN(observation->history_count, WIFI_SIGNAL_HISTORY_COUNT);
  unsigned first = (observation->history_head + WIFI_SIGNAL_HISTORY_COUNT - count) % WIFI_SIGNAL_HISTORY_COUNT;
  unsigned elapsed_bins = out->age_ms / WIFI_SIGNAL_HISTORY_BIN_MS;
  for (unsigned index = 0; index < count; index++) {
    unsigned unshifted = WIFI_SIGNAL_HISTORY_COUNT - count + index;
    if (unshifted < elapsed_bins) continue;
    unsigned column = unshifted - elapsed_bins;
    out->history[column] = observation->recent_rssi[(first + index) % WIFI_SIGNAL_HISTORY_COUNT];
    out->history_valid[column] = !(fixture_history_gap && column == 7);
  }
  return out->valid;
}
static lv_timer_t *test_timer_create(lv_timer_cb_t callback, uint32_t period, void *ctx) {
  if (fail_timer) return NULL;
  timer_creates++;
  return lv_timer_create(callback, period, ctx);
}
static void test_timer_delete(lv_timer_t *timer) {
  assert(timer != NULL); timer_deletes++; lv_timer_delete(timer);
}
static lv_obj_t *test_label_create(lv_obj_t *parent) {
  label_creates++;
  return label_creates == fail_label_at ? NULL : lv_label_create(parent);
}
static lv_obj_t *test_screen_create(void) {
  return fail_root ? NULL : ui_chrome_screen_create();
}
#define lv_timer_create test_timer_create
#define lv_timer_delete test_timer_delete
#define lv_label_create test_label_create
#define ui_chrome_screen_create test_screen_create
'''
code += f'\n#include "{UI / "screens/wifi/wifi_signal_locator_ui.c"}"\n'
code += r'''
#undef lv_timer_create
#undef lv_timer_delete
#undef lv_label_create
#undef ui_chrome_screen_create
static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *data) {
  (void)area; (void)data; lv_display_flush_ready(display);
}
static void press(int button) {
  assert(input_cb != NULL);
  input_cb(&(input_event_t){.button = button, .action = INPUT_ACTION_PRESS}, NULL);
}
static void pump(void) { lv_tick_inc(350); lv_timer_handler(); }
static void receive_for(unsigned duration_ms) {
  for (unsigned elapsed = 0; elapsed < duration_ms; elapsed += 50) {
    fixture_inspect.signal.last_seen_ms = lv_tick_get();
    fixture_inspect.signal.samples++;
    lv_tick_inc(50); lv_timer_handler();
  }
}
static void check_bounds(lv_obj_t *obj, lv_obj_t *parent) {
  if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return;
  lv_area_t bounds, outer;
  lv_obj_get_coords(obj, &bounds);
  lv_obj_get_coords(parent, &outer);
  lv_obj_get_transformed_area(obj, &bounds, LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);
  lv_obj_get_transformed_area(parent, &outer, LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);
  if (bounds.x1 < outer.x1 || bounds.y1 < outer.y1 ||
      bounds.x2 > outer.x2 || bounds.y2 > outer.y2) {
    fprintf(stderr, "Bounds %d,%d..%d,%d exceed parent %d,%d..%d,%d (%s)\n",
            bounds.x1, bounds.y1, bounds.x2, bounds.y2,
            outer.x1, outer.y1, outer.x2, outer.y2,
            lv_obj_check_type(obj, &lv_label_class) ? lv_label_get_text(obj) : "container");
    abort();
  }
  for (uint32_t index = 0; index < lv_obj_get_child_count(obj); index++)
    check_bounds(lv_obj_get_child(obj, index), obj);
}
static void check_footer(lv_obj_t *obj) {
  if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return;
  // Shared keycap skins intentionally crop their decorative bottom edge.
  if (lv_obj_check_type(obj, &lv_label_class) || lv_obj_check_type(obj, &lv_image_class))
    check_bounds(obj, s_footer);
  if (lv_obj_check_type(obj, &lv_label_class)) {
    lv_point_t size;
    lv_text_get_size(&size, lv_label_get_text(obj), lv_obj_get_style_text_font(obj, 0),
                    0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    assert(size.x <= lv_obj_get_width(obj) && size.y <= lv_obj_get_height(obj));
  }
  for (uint32_t index = 0; index < lv_obj_get_child_count(obj); index++)
    check_footer(lv_obj_get_child(obj, index));
}
static void check_reading(void) {
  if (s_value == NULL) return;
  lv_point_t text_size;
  lv_text_get_size(&text_size, lv_label_get_text(s_value),
                  lv_obj_get_style_text_font(s_value, 0), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  lv_area_t value, unit;
  lv_obj_get_coords(s_value, &value); lv_obj_get_coords(s_unit, &unit);
  value.x2 = value.x1 + text_size.x - 1;
  value.y2 = value.y1 + text_size.y - 1;
  lv_obj_get_transformed_area(s_value, &value, LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);
  assert(value.x2 < unit.x1 || value.y2 < unit.y1 || value.y1 > unit.y2);
}
static void check(void) {
  assert(s_screen != NULL);
  lv_obj_update_layout(s_screen);
  check_bounds(s_body, s_screen);
  check_footer(s_footer);
  lv_area_t body, footer;
  lv_obj_get_coords(s_body, &body); lv_obj_get_coords(s_footer, &footer);
  assert(body.y1 >= UI_CHROME_HEADER_H && body.y2 < footer.y1);
  check_reading();
}
static void snapshot(const char *name, unsigned wide, unsigned theme) {
  check(); lv_refr_now(NULL);
  lv_draw_buf_t *shot = lv_snapshot_take(s_screen, LV_COLOR_FORMAT_RGB888);
  assert(shot != NULL);
  char path[128];
  snprintf(path, sizeof(path), "%s-%s-%s.ppm", name,
           wide ? "320x240" : "240x320", theme ? "light" : "default-purple");
  FILE *file = fopen(path, "wb"); assert(file != NULL);
  fprintf(file, "P6\n%u %u\n255\n", shot->header.w, shot->header.h);
  for (unsigned y = 0; y < shot->header.h; y++) {
    for (unsigned x = 0; x < shot->header.w; x++) {
      const uint8_t *pixel = shot->data + y * shot->header.stride + x * 3;
      uint8_t rgb[] = {pixel[2], pixel[1], pixel[0]};
      assert(fwrite(rgb, 1, sizeof(rgb), file) == sizeof(rgb));
    }
  }
  assert(fclose(file) == 0); lv_draw_buf_destroy(shot);
}
static void fill_aps(unsigned count) {
  fixture_status.count = count;
  fixture_status.revision++;
  for (unsigned index = 0; index < count; index++) {
    fixtures[index] = (wifi_ap_record_t){.bssid = {2, 0, 0, 0, 0, index},
      .primary = index % 2 ? 36 : 6, .rssi = -42 - (index % 50),
      .authmode = WIFI_AUTH_WPA2_PSK};
    snprintf((char *)fixtures[index].ssid, sizeof(fixtures[index].ssid), "%s",
             index == 0 ? "SYNTHETIC Lab AP" : index == 1 ? "Guest fixture" :
             index == 2 ? "" : "Synthetic long network name 12345");
  }
}
static wifi_live_scan_observation_t signal_fixture(int8_t rssi) {
  wifi_live_scan_observation_t result = {.first_seen_ms = lv_tick_get() - 4000,
    .last_seen_ms = lv_tick_get(), .rssi_min = LV_MIN(-80, rssi), .rssi_max = LV_MAX(-45, rssi),
    .rssi_sum = rssi * 32, .samples = 32, .history_count = 16, .history_head = 5};
  for (unsigned index = 0; index < 16; index++)
    result.recent_rssi[index] = -78 + (index * 7 % 29);
  result.recent_rssi[(result.history_head + 15) % 16] = rssi;
  return result;
}
static void fill_clients(void) {
  fixture_inspect.client_count = WIFI_AP_INSPECT_CLIENTS;
  for (unsigned index = 0; index < WIFI_AP_INSPECT_CLIENTS; index++) {
    fixture_inspect.clients[index] = (wifi_ap_inspect_client_t){
      .mac = {2, 0, 0, 1, 0, index}, .rssi = -57 - index % 25,
      .frames = 1234 + index, .last_seen_ms = lv_tick_get(),
      .has_rssi = index != 1, .signal = signal_fixture(-57 - index % 25)};
    if (index == 1) fixture_inspect.clients[index].signal = (wifi_live_scan_observation_t){0};
  }
}
'''

default_theme = json.loads((ROOT / "firmware_p4/assets/config/screen/screen_themes.conf").read_text())["default"]
default_theme.update(screen_base="0x000000", bg_primary="0x000000", text_secondary="0x8A8594", protocol_wifi="0x834EC6")
light_theme = dict(default_theme, screen_base="0xF7F4FA", bg_primary="0xF7F4FA",
                   bg_secondary="0xECE4F4", bg_item_top="0xF1E8FA", bg_item_bot="0xDDCFEE",
                   text_main="0x1B0C2B", text_secondary="0x574765", border_accent="0x6F32A4",
                   border_interface="0x6F32A4", border_inactive="0xBEB1CA", protocol_wifi="0x6F32A4")
code += "static void set_theme(unsigned light) {\n"
for key, value in default_theme.items():
    if key == "icon_coverflow" and value == "original":
        continue  # This fixture renders informational glyphs, not coverflow artwork.
    code += f"current_theme.{key} = lv_color_hex(light ? {light_theme[key]} : {value});\n"
code += "}\n"

code += r'''
static void open_fixture(void) {
  fixture_status = (wifi_live_scan_status_t){0};
  fixture_inspect = (wifi_ap_inspect_snapshot_t){0};
  current_screen = SCREEN_WIFI_SIGNAL_LOCATOR;
  ui_wifi_signal_locator_open();
  assert(input_cb != NULL && s_screen != NULL);
}
static void close_fixture(void) {
  unsigned before = snapshot_reads;
  ui_switch_screen(SCREEN_WIFI_MENU);
  assert(s_timer == NULL && s_screen == NULL);
  pump();
  assert(snapshot_reads == before);
  assert(timer_creates == timer_deletes);
  fixture_status.is_running = false;
  fixture_inspect.is_busy = false;
}
int main(void) {
  lv_init(); font_fs_init();
  lv_display_t *display = lv_display_create(240, 320);
  _Alignas(LV_DRAW_BUF_ALIGN) static uint8_t buffer[320 * 20 * 2];
  lv_display_set_buffers(display, buffer, NULL, sizeof(buffer), LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(display, flush);
  lv_tick_inc(10000);
  for (unsigned wide = 0; wide < 2; wide++) {
    for (unsigned theme = 0; theme < 2; theme++) {
      lv_display_set_resolution(display, wide ? 320 : 240, wide ? 240 : 320);
      set_theme(theme);
      open_fixture();
      snapshot("discovery-wait", wide, theme);
      fill_aps(WIFI_LIVE_SCAN_MAX_APS); pump();
      snapshot("ap-list", wide, theme);
      for (unsigned index = 0; index < WIFI_LIVE_SCAN_MAX_APS; index++) press(INPUT_BTN_DOWN);
      assert(s_selected_ap == WIFI_LIVE_SCAN_MAX_APS - 1);
      snapshot("ap-last-page", wide, theme);
      for (unsigned index = 0; index < WIFI_LIVE_SCAN_MAX_APS; index++) press(INPUT_BTN_UP);
      uint8_t ap_mac[6]; memcpy(ap_mac, fixtures[0].bssid, sizeof(ap_mac));
      wifi_ap_record_t first_ap = fixtures[0];
      fixtures[0] = fixtures[7]; fixtures[7] = first_ap;
      pump();
      press(INPUT_BTN_OK);
      assert(inspect_starts > 0 && scan_stops > 0);
      assert(memcmp(ap_mac, fixture_inspect.ap.bssid, sizeof(ap_mac)) == 0);
      assert(strcmp(lv_label_get_text(s_value), "--") == 0);
      press(INPUT_BTN_LEFT); assert(!s_reference_enabled);
      snapshot("target-wait", wide, theme);
      fixture_status.is_running = false;
      fixture_inspect.is_monitoring = true;
      fixture_inspect.has_signal = true;
      fixture_inspect.ap.rssi = -52;
      fixture_inspect.signal = signal_fixture(-52);
      unsigned cues = audio_requests;
      pump();
      assert(audio_requests == cues);
      snapshot("target-live", wide, theme);
      fixture_filtered_offset = -4; pump();
      assert(strcmp(lv_label_get_text(s_value), "-56") == 0);
      assert(strstr(lv_label_get_text(s_stats), "Raw -52") != NULL);
      press(INPUT_BTN_LEFT);
      assert(s_reference_enabled && s_reference_dbm == -56);
      snapshot("reference-set", wide, theme);
      fixture_filtered_offset = 1; pump();
      assert(strstr(lv_label_get_text(s_stats), "+5 dB") != NULL);
      assert(strstr(lv_label_get_text(s_status), "Stronger") != NULL);
      snapshot("reference-stronger", wide, theme);
      fixture_filtered_offset = -10; pump();
      assert(strstr(lv_label_get_text(s_stats), "-6 dB") != NULL);
      assert(strstr(lv_label_get_text(s_status), "Weaker") != NULL);
      snapshot("reference-weaker", wide, theme);
      press(INPUT_BTN_LEFT); assert(!s_reference_enabled);
      fixture_filtered_offset = 0;
      fixture_inspect.signal = signal_fixture(-52);
      fixture_inspect.signal.samples = 2; pump();
      press(INPUT_BTN_LEFT); assert(!s_reference_enabled);
      snapshot("target-sparse", wide, theme);
      press(INPUT_BTN_RIGHT);
      for (unsigned index = 0; index < 5; index++) pump();
      assert(audio_requests > cues);
      // Sparse but valid traffic may beep; unstable readings cannot establish a reference.
      assert(!s_reading.stable && audio_accepted > 0);
      audio_can_accept = false;
      fixture_inspect.signal.last_seen_ms = lv_tick_get();
      unsigned accepted = audio_accepted;
      cues = audio_requests;
      for (unsigned index = 0; index < 5; index++) pump();
      assert(audio_requests > cues && audio_accepted == accepted);
      audio_can_accept = true;
      fixture_inspect.signal = signal_fixture(-52); pump();
      assert(audio_accepted > accepted);
      fixture_history_gap = true; pump();
      snapshot("target-history-gap", wide, theme);
      fixture_history_gap = false;
      // Actual timer cadence and the production cue map must respond monotonically to strength.
      fixture_inspect.ap.rssi = -90;
      fixture_inspect.signal = signal_fixture(-90);
      cues = audio_requests; receive_for(2000);
      unsigned weak_cues = audio_requests - cues;
      uint16_t weak_frequency = audio_frequency;
      fixture_inspect.ap.rssi = -30;
      fixture_inspect.signal = signal_fixture(-30);
      cues = audio_requests; receive_for(2000);
      assert(audio_requests - cues > weak_cues && audio_frequency > weak_frequency);
      assert(audio_duration == 40 && feedback_cues == 0);
      snapshot("target-strong", wide, theme);
      // Queue TTL allows startup, but a delayed cue cannot outlive its real RF sample.
      fixture_inspect.ap.rssi = 10;
      fixture_inspect.signal = signal_fixture(10);
      receive_for(1000);
      assert(audio_max_age == 500);
      fixture_inspect.signal.last_seen_ms = lv_tick_get() - 2700;
      cues = audio_requests;
      lv_tick_inc(200); lv_timer_handler();
      assert(audio_requests > cues && audio_max_age == 100);
      cues = audio_requests;
      unsigned expiry_cancels = audio_cancels;
      lv_tick_inc(100); lv_timer_handler();
      assert(audio_requests == cues && audio_cancels > expiry_cancels);
      receive_for(1000);
      fixture_inspect.ap.rssi = -100;
      fixture_inspect.signal = signal_fixture(-100);
      pump();
      assert(strcmp(lv_label_get_text(s_value), "-100") == 0);
      snapshot("target-minimum", wide, theme);
      fixture_inspect.ap.rssi = -52;
      fixture_inspect.signal.last_seen_ms = lv_tick_get() - 30000;
      cues = audio_requests;
      unsigned cancelled = audio_cancels;
      pump();
      assert(audio_requests == cues);
      assert(audio_cancels > cancelled);
      assert(strcmp(lv_label_get_text(s_value), "--") == 0);
      snapshot("target-stale", wide, theme);
      press(INPUT_BTN_RIGHT);
      press(INPUT_BTN_OK);
      snapshot("clients-wait", wide, theme);
      fill_clients(); pump();
      snapshot("clients-list", wide, theme);
      press(INPUT_BTN_DOWN); press(INPUT_BTN_OK);
      assert(strcmp(lv_label_get_text(s_value), "--") == 0);
      snapshot("client-downlink-only", wide, theme);
      press(INPUT_BTN_BACK); press(INPUT_BTN_UP);
      press(INPUT_BTN_OK);
      snapshot("client-live", wide, theme);
      uint8_t selected_mac[6]; memcpy(selected_mac, s_client_mac, sizeof(selected_mac));
      wifi_ap_inspect_client_t first = fixture_inspect.clients[0];
      fixture_inspect.clients[0] = fixture_inspect.clients[7];
      fixture_inspect.clients[7] = first;
      fixture_inspect.clients[7].rssi = -61;
      fixture_inspect.clients[7].signal = signal_fixture(-61);
      pump();
      assert(memcmp(selected_mac, s_client_mac, sizeof(selected_mac)) == 0);
      assert(strcmp(lv_label_get_text(s_value), "-61") == 0);
      fixture_inspect.clients[7].signal.last_seen_ms = lv_tick_get() - 30000;
      fixture_inspect.clients[7].last_seen_ms = lv_tick_get();
      pump(); assert(strcmp(lv_label_get_text(s_value), "--") == 0);
      snapshot("client-stale", wide, theme);
      press(INPUT_BTN_BACK);
      for (unsigned index = 0; index < WIFI_AP_INSPECT_CLIENTS; index++) press(INPUT_BTN_DOWN);
      assert(s_selected_client == WIFI_AP_INSPECT_CLIENTS - 1);
      check(); snapshot("clients-last-page", wide, theme);
      press(INPUT_BTN_BACK);
      fixture_inspect.error = ESP_ERR_TIMEOUT;
      fixture_inspect.is_monitoring = false;
      fixture_inspect.is_busy = false;
      pump(); snapshot("observer-error", wide, theme);
      close_fixture();

      // BACK requests observer stop before leaving; busy workers drain asynchronously.
      open_fixture(); fill_aps(4); pump(); press(INPUT_BTN_OK);
      unsigned stopped = inspect_stops;
      press(INPUT_BTN_BACK);
      assert(inspect_stops == stopped + 1);
      unsigned started = inspect_starts;
      press(INPUT_BTN_OK); assert(inspect_starts == started);
      fixture_inspect.is_busy = false; fixture_status.is_running = false; pump();
      unsigned navigated = navigations;
      press(INPUT_BTN_BACK);
      assert(navigations == navigated + 1 && s_timer == NULL && s_screen == NULL);
      pump(); assert(timer_creates == timer_deletes);

      // Deletion fallback and repeated close cannot retain or double-delete the timer.
      open_fixture(); fill_aps(1); pump(); press(INPUT_BTN_OK);
      lv_obj_t *previous = s_screen;
      stopped = inspect_stops;
      ui_wifi_signal_locator_stop(); ui_wifi_signal_locator_stop();
      assert(inspect_stops == stopped + 1 && s_timer == NULL);
      ui_screen_load(ui_chrome_screen_create()); lv_obj_delete(previous);
      assert(s_screen == NULL && timer_creates == timer_deletes);
      open_fixture(); previous = s_screen; stopped = scan_stops;
      ui_screen_load(ui_chrome_screen_create()); lv_obj_delete(previous);
      assert(scan_stops == stopped + 1 && s_timer == NULL && s_screen == NULL);
      assert(timer_creates == timer_deletes);

      // Reentry must wait for an observer from the prior screen to finish releasing the radio.
      fixture_inspect.is_busy = true; fixture_status.is_running = false;
      started = scan_starts; current_screen = SCREEN_WIFI_SIGNAL_LOCATOR;
      ui_wifi_signal_locator_open(); pump();
      assert(scan_starts == started);
      fixture_inspect.is_busy = false; pump();
      assert(scan_starts == started + 1);
      close_fixture();

      // The manager's explicit stop/delete/open sequence also waits for discovery drain.
      open_fixture(); previous = s_screen;
      ui_wifi_signal_locator_stop();
      ui_screen_load(ui_chrome_screen_create()); lv_obj_delete(previous);
      started = scan_starts; current_screen = SCREEN_WIFI_SIGNAL_LOCATOR;
      ui_wifi_signal_locator_open(); pump();
      assert(scan_starts == started);
      fixture_status.is_running = false; pump();
      assert(scan_starts == started + 1);
      close_fixture();

      // Failure before a refresh timer exists must never start radio work; BACK remains usable.
      fail_timer = true; started = scan_starts;
      open_fixture(); assert(scan_starts == started && s_timer == NULL);
      snapshot("timer-error", wide, theme);
      press(INPUT_BTN_BACK); assert(s_screen == NULL); fail_timer = false;
      fail_root = true; started = scan_starts;
      ui_wifi_signal_locator_open();
      assert(s_screen == NULL && s_timer == NULL && scan_starts == started);
      press(INPUT_BTN_BACK); fail_root = false;
      fail_label_at = label_creates + 1; started = scan_starts;
      open_fixture(); assert(s_timer == NULL && scan_starts == started);
      snapshot("content-error", wide, theme);
      press(INPUT_BTN_DOWN); press(INPUT_BTN_BACK);
      assert(s_screen == NULL); fail_label_at = 0;
      open_fixture(); fill_aps(4); pump();
      fail_label_at = label_creates + 1;
      press(INPUT_BTN_OK); assert(s_timer == NULL);
      press(INPUT_BTN_DOWN); press(INPUT_BTN_BACK);
      assert(s_screen == NULL); fail_label_at = 0;
      scan_start_error = ESP_ERR_INVALID_STATE;
      open_fixture(); snapshot("scan-error", wide, theme);
      press(INPUT_BTN_BACK); assert(s_screen == NULL); scan_start_error = ESP_OK;
      inspect_start_error = ESP_ERR_INVALID_STATE;
      open_fixture(); fill_aps(1); pump(); press(INPUT_BTN_OK);
      snapshot("start-error", wide, theme);
      press(INPUT_BTN_BACK); close_fixture(); inspect_start_error = ESP_OK;
      assert(timer_creates == timer_deletes);
    }
  }
  puts("PASS: production Signal Locator renders, content/glyph/footer bounds, 128 APs/32 clients, stable MAC selection, filtered/raw reading, stable-only reference, reference deltas, history gaps, stale/downlink-only data, sparse valid cues, monotonic cue pitch/cadence, bounded queue TTL and expiry, rejected/cancelled audio requests, muted default, BACK, observer/discovery drain, repeated close, deletion, root/content/timer/start failure, both orientations and themes");
  puts("Synthetic radio fixtures only; this host test does not establish RF or hardware behavior.");
  return 0;
}
'''

source = WORK / "test.c"
source.write_text(NOTICE + code)
command = ["cc", "-std=gnu11", "-g", "-fsanitize=undefined,bounds", "-fno-sanitize-recover=all",
           "-DLV_CONF_INCLUDE_SIMPLE", "-DLV_KCONFIG_IGNORE"]
for folder in (WORK, BASE, UI / "components/button/include", UI / "screens/wifi/include",
               UI / "components/chrome/include", UI / "include", WIFI / "include", ROOT / "firmware_p4/components/Service/wifi/include",
               ROOT / "firmware_p4/managed_components/lvgl__lvgl"):
    command += ["-I" + str(folder)]
command += [str(source), str(UI / "components/button/control_glyphs.c"),
            str(UI / "components/chrome/ui_rssi_font.c"),
            str(ROOT / "firmware_p4/components/Service/wifi/wifi_signal_tracker.c"),
            str(BASE / "build/lvgl-build/lib/liblvgl.a"), "-lm", "-o", str(WORK / "test")]
subprocess.run(command, check=True, timeout=60)
result = subprocess.run([str(WORK / "test")], cwd=WORK, check=False, timeout=60,
                        text=True, capture_output=True)
print(result.stdout, end="")
(WORK / "validation.log").write_text(NOTICE + result.stdout + result.stderr)
if result.returncode != 0:
    print(result.stderr, file=sys.stderr, end="")
    result.check_returncode()
for ppm in WORK.glob("*.ppm"):
    Image.open(ppm).save(ppm.with_suffix(".png"))

from PIL import ImageDraw

states = ("ap-list", "target-wait", "target-live", "target-stale", "clients-list", "client-live")
for dimensions, width, height in (("240x320", 240, 320), ("320x240", 320, 240)):
    gap, top, caption = 16, 64, 24
    overview = Image.new("RGB", (gap + len(states) * (width + gap), top + 2 * (height + caption + gap)), "#16131D")
    draw = ImageDraw.Draw(overview)
    draw.text((gap, 12), f"Signal Locator | {dimensions} | production LVGL render", fill="white")
    draw.text((gap, 32), "SYNTHETIC RADIO FIXTURES - not RF measurements; lower row is a light-palette stress test", fill="#C1B5D2")
    for row, theme in enumerate(("default-purple", "light")):
        for column, state in enumerate(states):
            x, y = gap + column * (width + gap), top + row * (height + caption + gap)
            draw.text((x, y), f"{state} / {theme}", fill="white")
            overview.paste(Image.open(WORK / f"{state}-{dimensions}-{theme}.png"), (x, y + caption))
    overview.save(WORK / f"overview-{dimensions}.png")

readme = """# Signal Locator host renders

All radio values, network/client identities, device status and clocks are synthetic fixtures.
The screen, header, footer, fonts and graph are rendered from the production C implementation
using the repository LVGL dependency. Raw PNG files preserve the native framebuffer dimensions.
Overview images add captions outside those unchanged screen captures.

The default-purple palette follows the shipped default theme and black-background policy.
The light palette is an injected contrast/layout stress test, not a claim that firmware installs
a selectable light theme. No radio hardware, wireless clients, firmware build or flashing is involved.

The executable tests user input, synchronized snapshot consumption, AP/client identity retention,
filtered versus raw readings, stable-only reference capture, reference deltas, history gaps,
stale and downlink-only data, transformed object bounds, asynchronous worker cancellation,
timer cleanup, deletion fallback and partial initialization failures at both resolutions.
The production cue-level helper is linked. Timer-driven checks cover valid sparse samples,
increasing cue pitch/cadence, rejected requests, mute, cancellation, a 500 ms startup TTL and
shortening that TTL to a sample's remaining validity. Accepted requests are distinct from
audible playback: no speaker or amplifier is exercised. UBSan/bounds instrumentation is enabled.
Service readings are synthetic fixtures; this test does not validate the median estimator,
production radio workers, distance calibration, RF behavior or physical display.
"""
(WORK / "README.md").write_text("<!--\n" + "\n".join(line.removeprefix("// ").removeprefix("//") for line in NOTICE.splitlines()) + "\n-->\n\n" + readme)
for artifact in WORK.rglob("*"):
    if artifact.is_file() and artifact.suffix not in (".license", ".c", ".h", ".md", ".log"):
        artifact.with_name(artifact.name + ".license").write_text(NOTICE)
