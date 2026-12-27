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

"""Verify the production shared list and scrollbar against real LVGL geometry."""
from pathlib import Path
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "shared-components"
WORK.mkdir(parents=True, exist_ok=True)
NOTICE = (UI / "include/ui_list.h").read_text().split("#ifndef", 1)[0]
(WORK / "esp_err.h").write_text(NOTICE + "#pragma once\ntypedef int esp_err_t;\n")
(WORK / "esp_log.h").write_text(NOTICE + "#pragma once\n#define ESP_LOGE(tag, ...) ((void)(tag))\n")
(WORK / "assets_manager.h").write_text(NOTICE + "#pragma once\n#include \"lvgl.h\"\nstatic inline lv_image_dsc_t *assets_get(const char *path) { (void)path; return NULL; }\n")
code = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "lvgl.h"
#include "ui_theme.h"
#include "ui_chrome.h"
#include "ui_list.h"
#include "ui_scroll.h"
#include "button_ui.h"
#include "control_skin_ui.h"
ui_theme_t current_theme;
esp_err_t ui_chrome_gradient(lv_obj_t *object, lv_color_t top, lv_color_t bottom, int height) {
  (void)height;
  lv_obj_set_style_bg_color(object, top, 0);
  lv_obj_set_style_bg_grad_color(object, bottom, 0);
  lv_obj_set_style_bg_grad_dir(object, LV_GRAD_DIR_VER, 0);
  return 0;
}
static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *buffer) {
  (void)area; (void)buffer; lv_display_flush_ready(display);
}
static void inside(lv_obj_t *child, lv_obj_t *parent) {
  lv_area_t a, b;
  lv_obj_get_coords(child, &a); lv_obj_get_coords(parent, &b);
  assert(a.x1 >= b.x1 && a.x2 <= b.x2);
  if (a.y1 < b.y1 || a.y2 > b.y2) fprintf(stderr, "child %d,%d..%d,%d parent %d,%d..%d,%d\n", a.x1,a.y1,a.x2,a.y2,b.x1,b.y1,b.x2,b.y2);
  assert(a.y1 >= b.y1 && a.y2 <= b.y2);
}
static void snapshot(lv_obj_t *screen, int wide, int light) {
  lv_obj_update_layout(screen);
  lv_draw_buf_t *shot = lv_snapshot_take(screen, LV_COLOR_FORMAT_RGB888);
  assert(shot);
  char name[64]; snprintf(name, sizeof(name), "files-%d-%d.ppm", wide, light);
  FILE *file = fopen(name, "wb"); assert(file);
  fprintf(file, "P6\n%u %u\n255\n", shot->header.w, shot->header.h);
  for (unsigned y = 0; y < shot->header.h; ++y) {
    for (unsigned x = 0; x < shot->header.w; ++x) {
      uint8_t *pixel = shot->data + y * shot->header.stride + x * 3;
      uint8_t rgb[] = {pixel[2], pixel[1], pixel[0]};
      assert(fwrite(rgb, 1, 3, file) == 3);
    }
  }
  assert(fclose(file) == 0); lv_draw_buf_destroy(shot);
}
int main(void) {
  lv_init();
  lv_display_t *display = lv_display_create(240,320);
  static uint8_t pixels[320 * 40 * 4];
  lv_display_set_buffers(display, pixels, NULL, sizeof(pixels), LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(display, flush);
  for (int rotation = 0; rotation < 2; ++rotation) {
    lv_display_set_resolution(display, rotation ? 320 : 240, rotation ? 240 : 320);
    for (int light = 0; light < 2; ++light) {
      current_theme = (ui_theme_t){
        .text_main = lv_color_hex(light ? 0x101010 : 0xFFFFFF),
        .text_secondary = lv_color_hex(light ? 0x303030 : 0xCCCCCC),
        .screen_base = lv_color_hex(light ? 0xFFFFFF : 0x101010),
        .bg_item_top = lv_color_hex(light ? 0xEEEEEE : 0x252525),
        .bg_item_bot = lv_color_hex(light ? 0xDDDDDD : 0x151515),
        .border_selected = lv_color_hex(light ? 0x007c45 : 0x00e676),
        .border_accent = lv_color_hex(light ? 0x005555 : 0x44CCCC)};
      for (int pass = 0; pass < 3; ++pass) {
        lv_obj_t *screen = lv_obj_create(NULL);
        lv_obj_set_style_pad_all(screen, 0, 0);
        lv_obj_set_style_border_width(screen, 0, 0);
        lv_obj_set_style_bg_color(screen, current_theme.screen_base, 0);
        lv_obj_t *previous = lv_screen_active();
        lv_screen_load(screen);
        lv_obj_delete(previous);
        for (int width=80; width<=240; width+=80) {
          button_ui_t button=button_ui_create(screen,width,36,
            "A long action label that must fit beside its status dot",NULL,&current_theme.border_accent);
          assert(button.obj && button.label && button.dot);
          lv_obj_update_layout(button.obj);inside(button.label,button.obj);inside(button.dot,button.obj);
          button_ui_set_selected(&button,true);button_ui_set_dim(&button,true);
          assert(lv_label_get_long_mode(button.label)==LV_LABEL_LONG_DOT);
          button_ui_set_dim(&button,false);
          assert(lv_label_get_long_mode(button.label)==LV_LABEL_LONG_SCROLL_CIRCULAR);
          button_ui_set_selected(&button,false);button_ui_set_text(&button,"Save");
          lv_obj_update_layout(button.obj);inside(button.label,button.obj);
          lv_obj_delete(button.obj);
        }
        for (int width=160; width<=320; width+=80) {
          for(int value=0; value<2; ++value) {
            ui_list_value_row_t row=ui_list_value_row_create(screen,width,34,LV_SYMBOL_SETTINGS,
              "A long setting or action name",value?"Very long status value":NULL);
            assert(row.root && row.icon && row.title);
            lv_obj_update_layout(row.root);inside(row.icon,row.root);inside(row.title,row.root);
            if(value) {assert(row.value);inside(row.value,row.root);}
            ui_list_value_row_focus(row.root,true);
            assert(lv_label_get_long_mode(row.title)==LV_LABEL_LONG_SCROLL_CIRCULAR);
            ui_list_value_row_focus(row.root,false);
            assert(lv_label_get_long_mode(row.title)==LV_LABEL_LONG_DOT);
            lv_obj_delete(row.root);
          }
        }
        for (unsigned outgoing=0;outgoing<2;++outgoing) {
            lv_obj_t *message=control_skin_message_create(screen,outgoing,LV_PCT(85));assert(message);
            lv_obj_t *row=lv_obj_get_parent(message);
            lv_obj_t *body=lv_label_create(message);lv_obj_set_width(body,LV_PCT(100));
            lv_label_set_long_mode(body,LV_LABEL_LONG_WRAP);
            lv_label_set_text(body,"A long message that wraps inside the shared bubble without losing its metadata.");
            lv_obj_update_layout(screen);
            lv_area_t r,b;lv_obj_get_coords(row,&r);lv_obj_get_coords(message,&b);
            assert(b.x1>=r.x1 && b.x2<=r.x2);
            assert(lv_obj_get_style_flex_main_place(row,0)==(outgoing?LV_FLEX_ALIGN_END:LV_FLEX_ALIGN_START));
            assert(lv_color_eq(lv_obj_get_style_text_color(message,0),current_theme.text_main));
            assert(!lv_obj_has_flag(message,LV_OBJ_FLAG_SCROLLABLE));
            lv_obj_delete(row);
        }
        lv_obj_t *progress=control_skin_progress_create(screen);assert(progress);
        lv_obj_set_size(progress,160,8);lv_bar_set_range(progress,0,100);lv_bar_set_value(progress,63,LV_ANIM_OFF);
        assert(lv_bar_get_value(progress)==63);
        assert(lv_color_eq(lv_obj_get_style_bg_color(progress,LV_PART_MAIN),current_theme.bg_secondary));
        assert(lv_color_eq(lv_obj_get_style_bg_color(progress,LV_PART_INDICATOR),current_theme.border_accent));
        assert(!lv_obj_has_flag(progress,LV_OBJ_FLAG_SCROLLABLE));lv_obj_delete(progress);
        lv_obj_t *list = ui_list_create(screen);
        assert(list);
        lv_obj_update_layout(list);
        assert(lv_obj_get_y(list) == UI_CHROME_HEADER_H);
        ui_scroll_move(list, INT32_MAX);
        assert(lv_obj_get_scroll_y(list) == 0);
        ui_list_row_t rows[FILE_ICON_COUNT];
        for (int i = 0; i < FILE_ICON_COUNT; ++i) {
          ui_list_entry_t entry = {.icon=i,
            .title="A very long filename that must remain inside the row without covering its icon.sub",
            .detail="433.92 MHz / protocol / metadata that also exceeds the row width"};
          rows[i] = ui_list_row_create(list, &entry);
          assert(rows[i].root && rows[i].title && rows[i].detail);
          ui_list_row_focus(rows[i].root, i == 0);
        }
        lv_obj_update_layout(list);
        for (int i = 0; i < FILE_ICON_COUNT; ++i) {
          inside(rows[i].title, rows[i].root);
          inside(rows[i].detail, rows[i].root);
          assert(lv_label_get_long_mode(rows[i].title) ==
            (i == 0 ? LV_LABEL_LONG_SCROLL_CIRCULAR : LV_LABEL_LONG_DOT));
        }
        if (pass == 0) snapshot(screen, rotation, light);
        assert(lv_obj_get_scroll_bottom(list) > 0);
        ui_scroll_move(list, INT32_MAX);
        assert(lv_obj_get_scroll_bottom(list) == 0);
        ui_scroll_move(list, INT32_MIN);
        assert(lv_obj_get_scroll_y(list) == 0);
        for (int i = 0; i < FILE_ICON_COUNT; ++i) ui_list_row_focus(rows[i].root, false);
        lv_obj_clean(list);
        ui_scroll_move(list, 0);
        assert(lv_obj_get_scroll_y(list) == 0);
        ui_list_window_t window = ui_list_window_create(list);
        assert(window.before && window.after);
        for (unsigned i = 0; i < 2; ++i) {
          ui_list_entry_t entry = {.title="Pooled file", .detail="Metadata", .icon=FILE_ICON_FILE};
          assert(ui_list_row_create(list, &entry).root);
        }
        ui_list_window_set(&window, 100, 50, 2);
        assert(lv_obj_get_scroll_y(list) == 50 * (UI_LIST_ROW_HEIGHT + UI_LIST_ROW_GAP));
        int32_t extent = lv_obj_get_scroll_top(list) + lv_obj_get_scroll_bottom(list);
        assert(extent > 90 * (UI_LIST_ROW_HEIGHT + UI_LIST_ROW_GAP));
        ui_list_window_set(&window, 100, 0, 2);
        assert(lv_obj_get_scroll_y(list) == 0);
        assert(lv_obj_has_flag(window.before, LV_OBJ_FLAG_HIDDEN));
        ui_list_window_set(&window, 100, 98, 2);
        assert(lv_obj_get_scroll_bottom(list) == 0);
        assert(lv_obj_has_flag(window.after, LV_OBJ_FLAG_HIDDEN));
        lv_obj_t *blank = lv_obj_create(NULL);
        lv_screen_load(blank); lv_obj_delete(screen);
      }
    }
  }
  puts("PASS: shared list bounds, all file icons, long names/details, two themes and orientations, scroll clamping, virtualized 100-entry geometry, emptying and repeated deletion");
}
"""
source = WORK / "test.c"
source.write_text(NOTICE + code)
command = [os.environ.get("CC", "cc"), "-std=gnu11", "-g", "-fsanitize=undefined,bounds",
           "-fno-sanitize-recover=all", "-DLV_CONF_INCLUDE_SIMPLE", "-DLV_KCONFIG_IGNORE"]
for folder in (WORK, BASE, UI / "include", UI / "components/chrome/include",
               UI / "components/button/include", UI / "components/file_icon/include",
               ROOT / "firmware_p4/managed_components/lvgl__lvgl"):
    command += ["-I" + str(folder)]
command += [str(source)]
for filename in ("scroll/ui_scroll.c", "list/ui_list.c", "button/control_skin_ui.c", "button/control_glyphs.c", "button/button_ui.c", "file_icon/file_icon_ui.c"):
    command += [str(UI / "components" / filename)]
command += [str(BASE / "build/lvgl-build/lib/liblvgl.a"), "-lm", "-o", str(WORK / "test")]
subprocess.run(command, check=True, timeout=60)
subprocess.run([str(WORK / "test")], cwd=WORK, check=True, timeout=30)
