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
#

"""Exercise the complete Sub-GHz acquisition with host LVGL after test_keyboard_ui.py."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
APPS = ROOT / "firmware_p4/components/Applications/SubGhz"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "subghz-read"
WORK.mkdir(parents=True, exist_ok=True)
NOTICE = (UI / "screens/subghz/subghz_read_ui.c").read_text().split("#include", 1)[0]
for name in ("ui_chrome.h", "ui_metrics.h", "ui_feedback.h", "ui_manager.h", "ui_theme.h",
             "st7789.h", "assets_manager.h", "led_control.h", "notify_ui.h", "octobit_ui.h", "input_manager.h", "keyboard_ui.h"):
    (WORK / name).write_text(NOTICE + "#pragma once\n")
(WORK / "esp_attr.h").write_text(NOTICE + "#define EXT_RAM_BSS_ATTR\n")
(WORK / "esp_err.h").write_text(NOTICE + """#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_INVALID_ARG 0x102
static const char *esp_err_to_name(int error) { (void)error; return "failure"; }
""")
(WORK / "esp_log.h").write_text(NOTICE + "#define ESP_LOGE(tag, ...) ((void)(tag))\n#define ESP_LOGD(tag, ...) ((void)(tag))\n#define ESP_LOGI(tag, ...) ((void)(tag))\n")
code = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "subghz_receiver.h"
#include "subghz_settings.h"
#include "subghz_send_ui.h"
#include "subghz_storage.h"
#define SCREEN_SUBGHZ_MENU 1
#define SCREEN_SUBGHZ_SEND 2
#define UI_FB_READ 2
#define UI_FB_WRITE 3
#define NOTIFY_SAVED 2
#define NOTIFY_INFO 3
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_NO_MEM 0x101
#define UI_FB_NAV 1
#define NOTIFY_WARNING 1
#define UI_CHROME_HEADER_H 46
#define UI_CHROME_FOOTER_H 32
enum { INPUT_ACTION_PRESS, INPUT_ACTION_REPEAT, INPUT_ACTION_RELEASE, INPUT_ACTION_LONG_PRESS };
enum { INPUT_BTN_BACK, INPUT_BTN_UP, INPUT_BTN_DOWN, INPUT_BTN_LEFT, INPUT_BTN_RIGHT, INPUT_BTN_OK };
typedef struct { int action, button; } input_event_t;
ui_theme_t current_theme;
static unsigned stops, finishes, recordings, starts, threshold_updates;
static bool session_open;
void ui_subghz_single_read_open(void) { session_open = true; }
void ui_subghz_single_read_stop(void) { session_open = false; }
bool ui_subghz_receive_is_open(void) { return session_open; }
static bool fail_load;
static bool ready, running;
static subghz_rx_progress_t fixture_progress;
static subghz_rx_result_t fixture_result;
static bool input_is_down(int button) { assert(button == INPUT_BTN_OK); return false; }
static int32_t pulses[] = {350, -1000};

static int ui_screen_w(void) { return lv_display_get_horizontal_resolution(NULL); }
static int ui_screen_h(void) { return lv_display_get_vertical_resolution(NULL); }
static void ui_feedback(int event) { (void)event; }
static lv_obj_t *ui_chrome_screen_create(void) {
  lv_obj_t *screen = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(screen, current_theme.screen_base, 0);
  lv_obj_set_style_pad_all(screen, 0, 0); lv_obj_set_style_border_width(screen, 0, 0);
  lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE); return screen;
}
static void ui_input_set_screen_handler(void (*cb)(const input_event_t *, void *), void *ctx) {
  assert(cb != NULL && ctx == NULL);
}
static void clear_slot(lv_event_t *event) {
  lv_obj_t **slot = lv_event_get_user_data(event);
  if (*slot == lv_event_get_target(event)) *slot = NULL;
}
static void ui_screen_load_owned(lv_obj_t **slot, lv_obj_t *root) {
  *slot = root; lv_obj_add_event_cb(root, clear_slot, LV_EVENT_DELETE, slot); lv_screen_load(root);
}
static void ui_switch_screen(int screen) { assert(screen == SCREEN_SUBGHZ_MENU || screen == SCREEN_SUBGHZ_SEND); }
static void led_signal_info(void) {}
static bool is_gone;
static void led_signal_error(void) { assert(fail_load || is_gone); }
static int keyboards, gone_notices;
static void notify(int type, const char *message) {
  if (is_gone) { assert(type == NOTIFY_WARNING && strcmp(message, "Capture no longer available") == 0); ++gone_notices; }
  else assert(type == NOTIFY_SAVED || type == NOTIFY_INFO);
}
static void octobit_create(lv_obj_t *root, const char *text) { (void)root; (void)text; }

static subghz_settings_t fixture_config = {.freq=315000000, .preset=CC1101_PRESET_OOK_270KHZ, .raw_rssi_threshold_dbm=-90};
subghz_settings_t subghz_settings_get(void) { return fixture_config; }
static const uint32_t fixture_frequencies[] = {315000000, 433920000, 868350000, 0};
const uint32_t *subghz_settings_get_frequencies(size_t *count) { *count=4; return fixture_frequencies; }
void subghz_settings_set_freq(uint32_t hz) { fixture_config.freq=hz; }
esp_err_t subghz_settings_set_radio(const cc1101_radio_config_t *radio) { fixture_config.radio=*radio; fixture_config.preset=radio->preset; return ESP_OK; }
esp_err_t subghz_settings_set_raw_rssi_threshold(int16_t dbm) { fixture_config.raw_rssi_threshold_dbm=dbm; return ESP_OK; }
static subghz_mode_t expected_mode = SUBGHZ_MODE_RAW;
esp_err_t subghz_receiver_start_raw(const cc1101_radio_config_t *config, uint32_t freq, int16_t dbm) {
  assert(freq != 0 && (dbm == SUBGHZ_RAW_RSSI_OFF || (dbm >= -120 && dbm <= -20)));
  ++starts; fixture_progress.frequency_hz=freq; fixture_progress.raw_threshold_dbm=dbm;
  running = !fail_load; return fail_load ? ESP_FAIL : ESP_OK;
}
esp_err_t subghz_receiver_raw_record(void) { assert(running); ++recordings; return ESP_OK; }
esp_err_t subghz_receiver_raw_set_threshold(int16_t dbm) { assert(running); ++threshold_updates; fixture_progress.raw_threshold_dbm=dbm; return ESP_OK; }
bool subghz_receiver_is_running(void) { return running; }
void subghz_receiver_stop(void) { running = false; ++stops; }
void subghz_receiver_finish(void) { assert(running); ++finishes; }
esp_err_t subghz_receiver_get_error(void) { return ESP_OK; }
bool subghz_receiver_get_progress(subghz_rx_progress_t *out) { *out = fixture_progress; return true; }
bool subghz_receiver_get_result(subghz_rx_result_t *out) {
  if (!ready) return false;
  *out = fixture_result; out->data.protocol_name = out->name_buf; return true;
}
void ui_subghz_send_select(const char *name) { assert(name[0]); }
static unsigned saves, prepared;
esp_err_t subghz_receiver_save(uint32_t seq, const char *name) { if (is_gone) return ESP_ERR_NOT_FOUND; ++saves; return ESP_OK; }
void subghz_receiver_discard(void) {}
esp_err_t ui_subghz_send_capture(uint32_t seq) { ++prepared; return ESP_OK; }
static void keyboard_open_filename(const char *prompt, const char *name, size_t max, void (*cb)(const char *, void *)) {
  (void)prompt; (void)name; (void)max; (void)cb; ++keyboards;
}

"""
code = code.replace('#include "lvgl.h"', '#include "lvgl.h"\n#include "' + str(UI / 'include/ui_theme.h') + '"', 1)
# Use real shared chrome, menu selectors, switches and footer tabs in screenshots.
subprocess.run([sys.executable, str(ROOT / "tools/highboy/tests/test_subghz_receive_ui.py"), str(BASE)], check=True)
common = (BASE / "subghz-receive/test.c").read_text()
start = common.index("#define LCD_V_RES")
end = common.index(f'#include "{UI / "screens/subghz/subghz_receive_ui.c"}"')
code += common[start:end].replace("s_status_enabled=false", "s_status_enabled=true")
def function(source, signature):
    start = source.index(signature)
    brace = source.index("{", start)
    end, depth = brace + 1, 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end] + "\n"
chrome = (UI / "components/chrome/ui_chrome.c").read_text()
code += '\n#include "esp_log.h"\n'
code += "void ui_chrome_footer_set_text(lv_obj_t *, const char *);\n"
for signature in ("lv_obj_t *ui_chrome_footer(", "void ui_chrome_footer_set_text("):
    code += function(chrome, signature).replace("TAG", '"UI_CHROME"')
code += "static void ui_chrome_set_breadcrumb_root(const char *root) {(void)root;}\n"
for source in ("file_icon/file_icon_ui.c", "list/ui_list.c", "toggle/toggle_ui.c", "intensity_bar/intensity_bar_ui.c", "menu_component/menu_component_ui.c"):
    code += f'\n#define TAG fixture_{Path(source).stem}_tag\n#include "{UI / "components" / source}"\n#undef TAG\n'
code += f'\n#undef ICON_CELL\n#define TAG CAPTURE_TAG\n#include "{UI / "components/capture_result/capture_result_ui.c"}"\n#undef TAG\n'
code += f'\n#include "{UI / "screens/subghz/subghz_read_ui.c"}"\n'
code += r"""
static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *buffer) {
  (void)area; (void)buffer; lv_display_flush_ready(display);
}
static void capture(const char *path) {
  lv_obj_update_layout(s_screen); lv_refr_now(NULL);
  lv_draw_buf_t *snapshot = lv_snapshot_take(s_screen, LV_COLOR_FORMAT_RGB565); assert(snapshot);
  FILE *file = fopen(path, "wb"); assert(file);
  fprintf(file, "P6\n%u %u\n255\n", snapshot->header.w, snapshot->header.h);
  for (unsigned y = 0; y < snapshot->header.h; ++y) for (unsigned x = 0; x < snapshot->header.w; ++x) {
    const uint8_t *p = snapshot->data + y * snapshot->header.stride + x * 2;
    uint16_t c = p[0] | p[1] << 8;
    uint8_t rgb[] = {(uint8_t)(((c >> 11) & 31) * 255 / 31),
                     (uint8_t)(((c >> 5) & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31)};
    fwrite(rgb, 1, 3, file);
  }
  fclose(file); lv_draw_buf_destroy(snapshot);
}
static void check_live(void) {
  lv_obj_update_layout(s_screen);
  lv_obj_t *objects[] = {s_status, s_freq, s_rssi, s_graph, s_stats};
  for (unsigned i = 0; i < sizeof(objects) / sizeof(objects[0]); ++i) {
    lv_area_t area; lv_obj_get_coords(objects[i], &area);
    assert(area.x1 >= 0 && area.x2 < ui_screen_w());
    assert(area.y1 >= UI_CHROME_HEADER_H && area.y2 < ui_screen_h() - UI_CHROME_FOOTER_H);
  }
  lv_area_t freq, rssi;
  lv_obj_get_coords(s_freq, &freq); lv_obj_get_coords(s_rssi, &rssi);
  assert(freq.x2 < rssi.x1);
  assert(lv_obj_get_content_height(s_graph) > 10);
  for (unsigned i = 0; i < fixture_progress.rssi_count; ++i) {
    assert(s_trace_points[i].x >= 0 && s_trace_points[i].x < lv_obj_get_content_width(s_graph));
    assert(s_trace_points[i].y >= 0 && s_trace_points[i].y < lv_obj_get_content_height(s_graph));
  }
  assert(lv_color_eq(lv_obj_get_style_bg_color(s_graph, 0), current_theme.screen_base));
}
int main(int argc, char **argv) {
  assert(argc == 2);
  ui_subghz_read_set_raw(true);
  lv_init(); font_fs_init(); lv_display_t *display = lv_display_create(240, 320);
  _Alignas(LV_DRAW_BUF_ALIGN) static uint8_t buffer[320 * 20 * 2];
  lv_display_set_buffers(display, buffer, NULL, sizeof(buffer), LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(display, flush);
  lv_obj_t *blank = lv_screen_active();
  for (unsigned wide = 0; wide < 2; ++wide) {
    lv_display_set_resolution(display, wide ? 320 : 240, wide ? 240 : 320);
    for (unsigned theme = 0; theme < 2; ++theme) {
      current_theme.screen_base = lv_color_hex(theme ? 0xffffff : 0x000000);
      current_theme.bg_item_top = current_theme.screen_base;
      current_theme.bg_item_bot = lv_color_hex(theme ? 0xeadcf5 : 0x2e0157);
      current_theme.border_inactive = lv_color_hex(theme ? 0xc8bfd0 : 0x333333);
      current_theme.bg_primary = current_theme.bg_secondary = current_theme.screen_base;
      current_theme.text_main = current_theme.text_secondary = lv_color_hex(theme ? 0x101010 : 0xffffff);
      current_theme.border_accent = lv_color_hex(theme ? 0x6540c8 : 0xb98aff);
      ready = false; fixture_progress = (subghz_rx_progress_t){.frequency_hz=315000000};
      ui_subghz_read_open(); assert(running); read_tick_cb(NULL); check_live();
      assert(strstr(lv_label_get_text(s_status), "Ready"));
      input_event_t config_event = {.action=INPUT_ACTION_PRESS, .button=INPUT_BTN_LEFT};
      subghz_read_input(&config_event, NULL); assert(s_config_open && !s_recording);
      lv_obj_update_layout(s_screen);
      for (unsigned row=0; row<RAW_CONFIG_FIELDS; ++row) {
        lv_area_t bounds; lv_obj_scroll_to_view(s_config_menu.items[row], LV_ANIM_OFF); lv_obj_update_layout(s_screen);
        lv_obj_get_coords(s_config_menu.items[row], &bounds);
        assert(bounds.y1 >= UI_CHROME_HEADER_H && bounds.y2 < ui_screen_h()-UI_CHROME_FOOTER_H);
      }
      menu_component_select(&s_config_menu, 0); lv_obj_scroll_to_y(s_config_menu.items_cont, 0, LV_ANIM_OFF);
      char config_image[512]; snprintf(config_image,sizeof(config_image),"%s/config-%u-%u.ppm",argv[1],wide,theme); capture(config_image);
      config_event.button=INPUT_BTN_RIGHT; subghz_read_input(&config_event,NULL);
      uint32_t changed_frequency=s_config.freq;
      config_event.button=INPUT_BTN_BACK; subghz_read_input(&config_event,NULL);
      assert(!s_config_open && s_restart_pending && !running);
      read_tick_cb(NULL); assert(running && !s_restart_pending);
      assert(fixture_progress.frequency_hz==changed_frequency);
      config_event.button=INPUT_BTN_OK; subghz_read_input(&config_event,NULL);
      assert(s_recording);
      fixture_progress.raw_gate_open=true;
      config_event.button=INPUT_BTN_LEFT; subghz_read_input(&config_event,NULL);
      assert(s_config_open && s_config_field==2);
      int old_limit=s_config.raw_rssi_threshold_dbm;
      config_event.button=INPUT_BTN_RIGHT; subghz_read_input(&config_event,NULL);
      assert(s_config.raw_rssi_threshold_dbm==old_limit+5 && threshold_updates);
      s_config_field=0; subghz_read_input(&config_event,NULL);
      assert(s_config.freq==changed_frequency && !s_radio_changed);
      config_event.button=INPUT_BTN_BACK; subghz_read_input(&config_event,NULL);
      assert(!s_config_open && !s_restart_pending && running);
      fixture_progress.phase = SUBGHZ_RX_PHASE_CAPTURING;
      fixture_progress.rssi_count = SUBGHZ_RX_RSSI_SAMPLES;
      fixture_progress.pulse_count = 8192; fixture_progress.frame_count = 128;
      fixture_progress.elapsed_ms = 10000;
      for (unsigned i = 0; i < SUBGHZ_RX_RSSI_SAMPLES; ++i) {
        int phase = i % 32;
        fixture_progress.rssi_dbm[i] = -110 + (phase < 16 ? phase : 32 - phase) * 4;
      }
      read_tick_cb(NULL); check_live(); assert(strstr(lv_label_get_text(s_status), "Recording"));
      char image_path[512];
      snprintf(image_path, sizeof(image_path), "%s/raw-%u-%u.ppm", argv[1], wide, theme);
      capture(image_path);
      fixture_progress.pulse_count = 1310720; fixture_progress.frame_count = 160;
      fixture_progress.elapsed_ms = 7200000;
      read_tick_cb(NULL); check_live();
      assert(strcmp(lv_label_get_text(s_stats), "1310720 pulses  |  02:00:00") == 0);
      fixture_progress.raw_gate_open=false; read_tick_cb(NULL); check_live();
      assert(strstr(lv_label_get_text(s_status), "Paused"));
      assert(!lv_obj_has_flag(s_gate_line, LV_OBJ_FLAG_HIDDEN));
      assert(s_area_count == SUBGHZ_RX_RSSI_SAMPLES);
      assert(!lv_color_eq(ui_theme_get_raw_signal_color(0), ui_theme_get_raw_signal_color(255)));
      fixture_result = (subghz_rx_result_t){.decoded=true, .freq=315000000, .pulse_count=8192, .is_limited=true};
      strcpy(fixture_result.name_buf, "Princeton"); strcpy(fixture_result.save_name, "capture");
      fixture_result.data.raw_value = 0xabcdef; fixture_result.data.bit_count = 24;
      strcpy(fixture_result.data.key_text, "00 00 00 00 00 AB CD EF");
      unsigned old_saves = saves;
      ready = true; read_tick_cb(NULL); assert(s_options && !running && saves == old_saves);
      lv_obj_update_layout(s_screen);
      assert(strcmp(s_card_sub, "Key: ABCDEF") == 0 && strstr(s_card_value, "315.00"));
      assert(strcmp(s_card_title, "Princeton / 24 bits") == 0);
      lv_obj_t *card = lv_obj_get_child(s_cr.root, 0);
      lv_obj_t *column = lv_obj_get_child(card, 0);
      assert(lv_obj_get_child_count(card) == 1);
      int previous_bottom = lv_obj_get_y(card);
      for (unsigned line = 0; line < 3; ++line) {
        lv_obj_t *label = lv_obj_get_child(column, line);
        lv_area_t area, bounds;
        lv_obj_get_coords(label, &area); lv_obj_get_coords(card, &bounds);
        assert(area.x1 >= bounds.x1 && area.x2 <= bounds.x2);
        assert(area.y1 > previous_bottom && area.y2 < bounds.y2);
        previous_bottom = area.y2;
      }
      s_result.data.bit_count = 176;
      strcpy(s_result.data.key_text, "12 34 56 78 9A BC DE F0 12 34 56 78 9A BC DE F0 12 34 56 78 9A BC");
      format_key();
      assert(strcmp(s_card_sub, "Key: 123456789ABCDEF0123456789ABCDEF0123456789ABC") == 0);
      lv_obj_t *key_label = lv_obj_get_child(column, 1);
      int key_height = lv_obj_get_height(key_label);
      lv_label_set_text(key_label, s_card_sub); lv_obj_update_layout(s_screen);
      assert(lv_obj_get_height(key_label) == key_height);
      assert(lv_label_get_long_mode(key_label) == LV_LABEL_LONG_SCROLL_CIRCULAR);
      lv_area_t key_area, value_area;
      lv_obj_get_coords(key_label, &key_area);
      lv_obj_get_coords(lv_obj_get_child(column, 2), &value_area);
      assert(key_area.y2 < value_area.y1);
      strcpy(s_result.data.key_text, "00 00 00 00 00 00 00 03");
      s_result.data.bit_count = 24; format_key();
      assert(strcmp(s_card_sub, "Key: 000003") == 0);
      for (int i = 0; i < CAP_ACT_MAX; ++i) {
        lv_obj_scroll_to_view(s_cr.rows[s_cr.sel], LV_ANIM_OFF); lv_obj_update_layout(s_screen);
        lv_area_t area; lv_obj_get_coords(s_cr.rows[s_cr.sel], &area);
        assert(area.y1 >= UI_CHROME_HEADER_H && area.y2 < ui_screen_h() - UI_CHROME_FOOTER_H);
        capture_result_next(&s_cr);
      }
      send_current(); assert(prepared > 0 && saves == old_saves);
      int old_keyboards = keyboards, old_notices = gone_notices;
      is_gone = true; save_name_submit("Late name", NULL); is_gone = false;
      assert(saves == old_saves && !s_saved && keyboards == old_keyboards && gone_notices == old_notices + 1);
      save_name_submit("Chosen name", NULL); assert(saves == old_saves + 1 && s_saved);
      ui_subghz_read_stop(); lv_screen_load(blank); lv_obj_delete(s_screen); assert(s_screen == NULL);
      ready = false; fail_load = true; ui_subghz_read_open(); assert(!running && s_has_rx_error);
      fixture_progress.rssi_count = 0; check_live();
      ui_subghz_read_stop(); lv_screen_load(blank); lv_obj_delete(s_screen); fail_load = false;
    }
  }
  expected_mode = SUBGHZ_MODE_RAW;
  ui_subghz_read_set_raw(true); ready = false;
  ui_subghz_read_open(); assert(running);
  assert(strstr(lv_label_get_text(lv_obj_get_child(s_hint,0)), "OK Record"));
  input_event_t finish = {.action=INPUT_ACTION_PRESS, .button=INPUT_BTN_OK};
  subghz_read_input(&finish, NULL); assert(s_recording && running);
  subghz_read_input(&finish, NULL); assert(finishes == 1 && running);
  fixture_result = (subghz_rx_result_t){.freq=315000000};
  strcpy(fixture_result.save_name, "RAW_capture"); ready = true;
  read_tick_cb(NULL); assert(s_options && !running);
  ui_subghz_read_stop(); lv_screen_load(blank); lv_obj_delete(s_screen);
  ui_subghz_read_set_raw(false);
  ready = false; ui_subghz_read_open(); assert(session_open && !running);
  ui_subghz_read_stop(); assert(!session_open);
  puts("PASS: RAW preview/config/record, threshold and locked radio, colored RSSI, result actions, cleanup and startup failure; both orientations/themes");
}

"""
test = WORK / "test.c"
test.write_text(NOTICE + code)
command = ["cc", "-std=gnu11", "-g", "-fsanitize=undefined,bounds", "-fno-sanitize-recover=all",
           "-DLV_CONF_INCLUDE_SIMPLE", "-DLV_KCONFIG_IGNORE", "-I" + str(WORK), "-I" + str(BASE)]
for folder in (UI / "include", UI / "components/file_icon/include", UI / "components/button/include", UI / "components/menu_component/include", UI / "components/toggle/include", UI / "components/intensity_bar/include", UI / "screens/subghz/include", UI / "components/capture_result/include", APPS / "include", APPS / "protocols/include",
               ROOT / "firmware_p4/components/Drivers/cc1101/include",
               ROOT / "firmware_p4/managed_components/lvgl__lvgl"):
    command += ["-I" + str(folder)]
command += [str(test), str(UI / "components/button/control_glyphs.c"), str(ROOT / "firmware_p4/components/Drivers/cc1101/cc1101_config.c"), str(BASE / "build/lvgl-build/lib/liblvgl.a"), "-lm", "-o", str(WORK / "test")]
subprocess.run(command, check=True, timeout=60)
subprocess.run([str(WORK / "test"), str(WORK)], check=True, timeout=30)
from PIL import Image
for ppm in WORK.glob("*.ppm"):
    Image.open(ppm).save(ppm.with_suffix(".png"))
    for artifact in (ppm, ppm.with_suffix(".png")):
        artifact.with_name(artifact.name + ".license").write_text(NOTICE)
