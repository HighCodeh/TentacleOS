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

#include "tos_api.h"

#define PANEL_WIDTH 240
#define PANEL_HEIGHT 320
#define FRAME_BYTES (PANEL_WIDTH * PANEL_HEIGHT * sizeof(uint16_t))
#define ASCII_FIRST 32U
#define ASCII_LAST 126U
#define FONT_SMALL 12U
#define FONT_BODY 15U
#define FONT_TITLE 24U
#define FONT_LARGE 36U
#define DETAIL_WIDTH 64U
#define FRAME_PIXELS 768U
#define STALE_MS 2000U
#define POLL_MS 30U
#define FORCE_REDRAW_TICKS 34U
#define THEME_POLL_TICKS 17U
#define NOTICE_TICKS 100U
#define UI_RETRY_LIMIT 8U
#define MENU_ROWS 6U
#define PALETTE_COUNT 4U
#define MAX_VISUAL_TEMP 1000000
#define MIN_RANGE_CENTI 100
#define STATE_IDLE 0U
#define STATE_UNPLUG 1U
#define STATE_WAIT 2U
#define STATE_SETUP 3U
#define STATE_LIVE 4U
#define STATE_STOPPING 5U
#define STATE_ERROR 6U
#define COMMAND_STATUS 1U
#define COMMAND_FRAME 2U

typedef struct { int x, y, w, h; } thermalview_rect_t;
static const char *TAG = "ThermalView";
static const char *const PALETTE_NAMES[] = {"Iron", "Purple", "White hot", "Black hot"};
static const char *const MENU_NAMES[] = {"Palette", "Temperature scale", "Markers", "Save frame", "Display", "USB details"};
static const char HEX[] = "0123456789ABCDEF";
static const tos_api_t *s_api;
static uint16_t *s_frame, *s_previous;
static tos_ui_theme_t s_theme;
static tos_thermal_snapshot_t s_status, s_display, s_next;
static uint32_t s_palette_colors[256], s_commands;
static bool s_previous_valid, s_landscape, s_menu, s_details, s_exit;
static bool s_opened, s_stopping, s_hold, s_auto_scale = true, s_markers = true;
static bool s_scale_valid, s_dirty = true, s_save_requested, s_saved;
static unsigned s_palette, s_setting, s_ticks, s_notice_ticks, s_ui_retries;
static int32_t s_scale_low, s_scale_high;
static esp_err_t s_error, s_save_error;
static char s_save_path[192];

void *memcpy(void *dst, const void *src, size_t count) {
  volatile uint8_t *out = dst;
  const volatile uint8_t *in = src;
  for (size_t i = 0; i < count; i++) out[i] = in[i];
  return dst;
}
void *memset(void *dst, int value, size_t count) {
  volatile uint8_t *out = dst;
  for (size_t i = 0; i < count; i++) out[i] = (uint8_t)value;
  return dst;
}
static bool equal(const char *first, const char *last) {
  while (*first && *first == *last) { first++; last++; }
  return *first == *last;
}
static char *text_add(char *out, const char *text) {
  while (*text) *out++ = *text++;
  *out = 0;
  return out;
}
static char *number_add(char *out, uint32_t value) {
  char digits[10];
  unsigned count = 0;
  do { digits[count++] = '0' + value % 10U; value /= 10U; } while (value);
  while (count) *out++ = digits[--count];
  *out = 0;
  return out;
}
static char *temperature(char *out, int32_t centi) {
  uint32_t magnitude = centi < 0 ? (uint32_t)(-(int64_t)centi) : (uint32_t)centi;
  uint32_t tenths = (magnitude + 5U) / 10U;
  if (centi < 0 && tenths) *out++ = '-';
  out = number_add(out, tenths / 10U);
  *out++ = '.';
  *out++ = '0' + tenths % 10U;
  *out = 0;
  return out;
}
#include "drawing.h"

static bool frame_valid(const tos_thermal_snapshot_t *frame) {
  return frame->has_frame && frame->width > 0 && frame->height > 0 &&
         (uint32_t)frame->width * frame->height <= FRAME_PIXELS;
}
static bool is_live(void) {
  return !s_error && s_status.state == STATE_LIVE && s_status.connected &&
         frame_valid(&s_status) && s_status.frame_age_ms <= STALE_MS;
}
static int32_t visual_temperature(int32_t value) {
  return value < -MAX_VISUAL_TEMP ? -MAX_VISUAL_TEMP : value > MAX_VISUAL_TEMP ? MAX_VISUAL_TEMP : value;
}
static void palette_build(void) {
  static const uint32_t IRON[] = {0x03010B, 0x321054, 0x8B245A, 0xD84D3C, 0xF9A339, 0xFFF9C9};
  static const uint32_t PURPLE[] = {0x03010B, 0x241146, 0x542B98, 0x8F50D2, 0xD7A3ED, 0xFFF4FF};
  for (unsigned i = 0; i < 256U; i++) {
    if (s_palette >= 2U) {
      unsigned value = s_palette == 2U ? i : 255U - i;
      s_palette_colors[i] = value * 0x010101U;
    } else {
      const uint32_t *stops = s_palette ? PURPLE : IRON;
      unsigned pos = i * 5U, index = pos / 255U;
      s_palette_colors[i] = index == 5U ? stops[5] : blend(stops[index], stops[index + 1U], pos % 255U);
    }
  }
}
static void scale_update(void) {
  if (!frame_valid(&s_display) || (!s_auto_scale && s_scale_valid)) return;
  int32_t low = visual_temperature(s_display.min_centi_c);
  int32_t high = visual_temperature(s_display.max_centi_c);
  if (high < low) high = low;
  int32_t span = high - low;
  if (span < MIN_RANGE_CENTI) {
    low -= (MIN_RANGE_CENTI - span) / 2;
    high = low + MIN_RANGE_CENTI;
  }
  if (!s_scale_valid) { s_scale_low = low; s_scale_high = high; }
  else {
    s_scale_low = low < s_scale_low ? low : (s_scale_low * 3 + low) / 4;
    s_scale_high = high > s_scale_high ? high : (s_scale_high * 3 + high) / 4;
  }
  s_scale_valid = true;
}
static thermalview_rect_t image_rect(void) {
  int max_w = s_landscape ? 204 : view_width() - 16;
  int max_h = s_landscape ? 153 : 168;
  unsigned width = frame_valid(&s_display) ? s_display.width : 32U;
  unsigned height = frame_valid(&s_display) ? s_display.height : 24U;
  int draw_w = max_w, draw_h = max_w * (int)height / (int)width;
  if (draw_h > max_h) { draw_h = max_h; draw_w = max_h * (int)width / (int)height; }
  if (draw_w < 1) draw_w = 1;
  if (draw_h < 1) draw_h = 1;
  return (thermalview_rect_t){8 + (max_w - draw_w) / 2, 42 + (max_h - draw_h) / 2, draw_w, draw_h};
}
static void crosshair(int x, int y, uint32_t color, int size) {
  box((thermalview_rect_t){x - size - 1, y - 1, size * 2 + 3, 3}, 0, 0);
  box((thermalview_rect_t){x - 1, y - size - 1, 3, size * 2 + 3}, 0, 0);
  box((thermalview_rect_t){x - size, y, size * 2 + 1, 1}, color, 0);
  box((thermalview_rect_t){x, y - size, 1, size * 2 + 1}, color, 0);
}
static void frame_marker(thermalview_rect_t rect, unsigned index, uint32_t color) {
  if (index >= (unsigned)s_display.width * s_display.height) return;
  int x = rect.x + (int)((2U * (index % s_display.width) + 1U) * (unsigned)rect.w / (2U * s_display.width));
  int y = rect.y + (int)((2U * (index / s_display.width) + 1U) * (unsigned)rect.h / (2U * s_display.height));
  crosshair(x, y, color, 3);
}
static void heatmap(thermalview_rect_t rect) {
  unsigned width = s_display.width, height = s_display.height;
  int32_t span = s_scale_high - s_scale_low;
  if (span < 1) span = 1;
  for (int y = 0; y < rect.h; y++) {
    unsigned fy = rect.h > 1 ? (unsigned)y * (height - 1U) * 256U / (unsigned)(rect.h - 1) : 0;
    unsigned y0 = fy >> 8, y1 = y0 + 1U < height ? y0 + 1U : y0, wy = fy & 255U;
    for (int x = 0; x < rect.w; x++) {
      unsigned fx = rect.w > 1 ? (unsigned)x * (width - 1U) * 256U / (unsigned)(rect.w - 1) : 0;
      unsigned x0 = fx >> 8, x1 = x0 + 1U < width ? x0 + 1U : x0, wx = fx & 255U;
      int32_t top = (int32_t)(((int64_t)s_display.pixels_centi_c[y0 * width + x0] * (256U - wx) +
                              (int64_t)s_display.pixels_centi_c[y0 * width + x1] * wx) >> 8);
      int32_t bottom = (int32_t)(((int64_t)s_display.pixels_centi_c[y1 * width + x0] * (256U - wx) +
                                 (int64_t)s_display.pixels_centi_c[y1 * width + x1] * wx) >> 8);
      int32_t value = visual_temperature((int32_t)(((int64_t)top * (256U - wy) + (int64_t)bottom * wy) >> 8));
      unsigned level = value <= s_scale_low ? 0U : value >= s_scale_high ? 255U : (unsigned)((value - s_scale_low) * 255 / span);
      pixel(rect.x + x, rect.y + y, s_palette_colors[level]);
    }
  }
  if (s_markers) {
    frame_marker(rect, s_display.min_index, 0x5DD9FFU);
    frame_marker(rect, s_display.max_index, 0xFFDC65U);
    crosshair(rect.x + rect.w / 2, rect.y + rect.h / 2, 0xFFFFFFU, 5);
  }
}
static void footer(const char *left, const char *ok, const char *back) {
  const char *labels[] = {left, ok, back};
  int step = (view_width() - 12) / 3, y = view_height() - 30;
  for (int i = 0; i < 3; i++) {
    thermalview_rect_t rect = {6 + i * step, y, step - 4, 24};
    card(rect, i == 1); s_ink = i == 1 ? s_theme.text : s_theme.accent;
    label(rect.x + (rect.w - text_width(FONT_SMALL, labels[i])) / 2, y + 4, FONT_SMALL, labels[i]);
  }
}
static void heading(void) {
  for (int y = 0; y < 31; y++)
    box((thermalview_rect_t){0, y, view_width(), 1}, blend(s_theme.accent, s_theme.background, 160U + (unsigned)y * 95U / 30U), 0);
  s_ink = s_theme.text; label(9, 1, FONT_TITLE, "Thermal");
  const char *state = s_stopping ? "STOPPING" : s_error || s_status.state == STATE_ERROR ? "ERROR" : s_hold ? "HOLD" : is_live() ? "LIVE" : s_status.state == STATE_UNPLUG ? "USB" : "NO DATA";
  int width = text_width(FONT_SMALL, state) + 16;
  card((thermalview_rect_t){view_width() - width - 8, 5, width, 21}, false);
  s_ink = s_theme.text; label(view_width() - width, 8, FONT_SMALL, state);
}
static void scale_bar(thermalview_rect_t rect) {
  int y = s_landscape ? 198 : 218;
  int width = s_landscape ? rect.w : view_width() - 24, x = s_landscape ? rect.x : 12;
  for (int i = 0; i < width; i++) box((thermalview_rect_t){x + i, y, 1, 5}, s_palette_colors[(unsigned)i * 255U / (unsigned)(width - 1)], 0);
  if (s_landscape) return;
  char text[32]; temperature(text, s_scale_low); s_ink = s_theme.muted; label(x, y + 7, FONT_SMALL, text);
  temperature(text, s_scale_high); label(x + width - text_width(FONT_SMALL, text), y + 7, FONT_SMALL, text);
  const char *name = s_auto_scale ? "AUTO / C" : "LOCK / C";
  label((view_width() - text_width(FONT_SMALL, name)) / 2, y + 7, FONT_SMALL, name);
}
static void readouts(void) {
  bool can_show = frame_valid(&s_display) && (s_hold || is_live());
  char text[40], *end;
  int x = s_landscape ? 222 : 13, y = s_landscape ? 48 : 244;
  s_ink = s_theme.muted;
  if (s_landscape) label(x, y, FONT_SMALL, "CENTER / C");
  if (can_show) temperature(text, s_display.center_centi_c); else text_add(text, "--.-");
  s_ink = s_theme.text; label(x, y + (s_landscape ? 15 : -3), s_landscape ? FONT_TITLE : FONT_LARGE, text);
  if (!s_landscape) { s_ink = s_theme.muted; label(137, 253, FONT_BODY, "C"); }
  s_ink = s_theme.muted;
  if (s_landscape) {
    text_add(text, "MIN  "); if (can_show) temperature(text + 5, s_display.min_centi_c); else text_add(text + 5, "--.-"); label(x, 109, FONT_SMALL, text);
    text_add(text, "MAX  "); if (can_show) temperature(text + 5, s_display.max_centi_c); else text_add(text + 5, "--.-"); label(x, 132, FONT_SMALL, text);
    label(x, 157, FONT_SMALL, PALETTE_NAMES[s_palette]);
    if (is_live()) { end = number_add(text, s_status.fps_milli / 1000U); *end++ = '.'; *end++ = '0' + s_status.fps_milli % 1000U / 100U; text_add(end, " fps"); } else text_add(text, "-- fps"); label(x, 177, FONT_SMALL, text);
  } else {
    if (is_live()) { end = number_add(text, s_status.fps_milli / 1000U); *end++ = '.'; *end++ = '0' + s_status.fps_milli % 1000U / 100U; text_add(end, " fps"); } else text_add(text, "-- fps"); label(226 - text_width(FONT_SMALL, text), 248, FONT_SMALL, text);
    label(226 - text_width(FONT_SMALL, PALETTE_NAMES[s_palette]), 265, FONT_SMALL, PALETTE_NAMES[s_palette]);
  }
}
static void no_data(thermalview_rect_t rect) {
  card(rect, false);
  const char *title = s_stopping ? "Closing USB" : s_error || s_status.state == STATE_ERROR ? "Camera unavailable" : s_status.state == STATE_UNPLUG ? "Connect your camera" : s_status.has_frame && s_status.frame_age_ms > STALE_MS ? "No fresh image" : "Waiting for camera";
  s_ink = s_theme.text;
  int mid_x = rect.x + rect.w / 2;
  label(mid_x - text_width(FONT_BODY, title) / 2, rect.y + 32, FONT_BODY, title);
  s_ink = s_theme.muted;
  const char *line = s_status.state == STATE_UNPLUG ? "Unplug the Mac cable" : s_stopping ? "Releasing power and USB" : "LSM164X / USB-C";
  label(mid_x - text_width(FONT_SMALL, line) / 2, rect.y + 66, FONT_SMALL, line);
  if (s_status.state == STATE_UNPLUG) {
    line = "Plug camera into High Boy";
    label(mid_x - text_width(FONT_SMALL, line) / 2, rect.y + 86, FONT_SMALL, line);
  } else if (s_status.state == STATE_ERROR || s_error) {
    char text[32]; number_add(text_add(text, "Error "), (uint32_t)(s_error ? s_error : s_status.error));
    label(mid_x - text_width(FONT_SMALL, text) / 2, rect.y + 86, FONT_SMALL, text);
    line = "LEFT for USB details";
    label(mid_x - text_width(FONT_SMALL, line) / 2, rect.y + 110, FONT_SMALL, line);
  }
}
static void dashboard(void) {
  thermalview_rect_t rect = image_rect();
  if (frame_valid(&s_display) && (s_hold || is_live())) { heatmap(rect); scale_bar(rect); }
  else no_data(rect);
  readouts();
  if (s_notice_ticks) {
    thermalview_rect_t notice = {12, s_landscape ? 160 : 173, s_landscape ? 196 : view_width() - 24, 31};
    card(notice, true); s_ink = s_theme.text;
    const char *message = s_save_requested ? "Saving frame..." : s_saved ? "CSV saved on microSD" : "Save failed / open menu";
    label(notice.x + (notice.w - text_width(FONT_SMALL, message)) / 2, notice.y + 8, FONT_SMALL, message);
  }
  footer("< Menu", s_stopping ? "Wait" : s_hold ? "OK Live" : "OK Hold", "BACK Exit");
}
static void menu_value(unsigned index, char *out) {
  switch (index) {
  case 0: text_add(out, PALETTE_NAMES[s_palette]); break;
  case 1: text_add(out, s_auto_scale ? "Automatic" : "Locked to this range"); break;
  case 2: text_add(out, s_markers ? "Center + hot / cold" : "Hidden"); break;
  case 3: text_add(out, s_saved ? "Saved / press to save again" : s_save_error ? "Failed / press to retry" : "Radiometric CSV to microSD"); break;
  case 4: text_add(out, s_landscape ? "Landscape" : "Portrait"); break;
  default: text_add(out, "Connection and frame counters"); break;
  }
}
static void settings(void) {
  unsigned visible = s_landscape ? 4U : 5U, first = s_setting >= visible ? s_setting - visible + 1U : 0;
  int row_height = s_landscape ? 40 : 47;
  for (unsigned row = 0; row < visible && first + row < MENU_ROWS; row++) {
    unsigned index = first + row;
    int y = 38 + (int)row * row_height;
    card((thermalview_rect_t){8, y, view_width() - 24, row_height - 4}, index == s_setting);
    s_ink = s_theme.muted; label(17, y + 4, FONT_SMALL, MENU_NAMES[index]);
    char text[DETAIL_WIDTH]; menu_value(index, text); s_ink = s_theme.text;
    label(17, y + 21, FONT_SMALL, text);
  }
  box((thermalview_rect_t){view_width() - 10, 40, 2, (int)visible * row_height - 7}, s_theme.selection, 0);
  box((thermalview_rect_t){view_width() - 12, 40 + (int)s_setting * ((int)visible * row_height - 20) / (MENU_ROWS - 1), 5, 14}, s_theme.accent, 2);
  footer("< > Change", "OK Select", "BACK Done");
}
static void detail_pair(int y, const char *name, uint32_t value) {
  char text[24]; number_add(text, value); s_ink = s_theme.muted; label(13, y, FONT_SMALL, name);
  s_ink = s_theme.text; label(view_width() - 13 - text_width(FONT_SMALL, text), y, FONT_SMALL, text);
}
static void details(void) {
  int top = 40;
  card((thermalview_rect_t){8, top, view_width() - 16, 74}, false);
  s_ink = s_theme.text;
  wrapped(top + 10, s_status.detail[0] ? s_status.detail : s_error ? "Camera could not start" : "No USB device detected");
  unsigned row = s_landscape ? 17U : 22U;
  detail_pair(122, "Frames", s_status.frames);
  detail_pair(122 + (int)row, "USB bytes", s_status.bytes);
  detail_pair(122 + (int)row * 2, "Bad frames", s_status.bad_frames);
  detail_pair(122 + (int)row * 3, "Dropped bytes", s_status.dropped);
  if (!s_landscape) { detail_pair(210, "Frame age / ms", s_status.frame_age_ms); detail_pair(232, "USB VID", s_status.usb_vid); detail_pair(254, "USB PID", s_status.usb_pid); }
  footer("< Menu", "OK Done", "BACK Done");
}
static void render(void) {
  uint16_t background = rgb565(s_theme.background);
  for (unsigned i = 0; i < PANEL_WIDTH * PANEL_HEIGHT; i++) s_frame[i] = background;
  heading();
  if (s_details) details(); else if (s_menu) settings(); else dashboard();
}
static void request_stop(void) {
  if (s_stopping) return;
  if (!s_opened) { s_exit = true; return; }
  s_error = s_api->thermal->stop();
  if (s_error == ESP_OK) { s_stopping = true; s_hold = false; }
  else { s_details = true; }
  s_dirty = true;
}
static void change_setting(int direction) {
  switch (s_setting) {
  case 0: s_palette = (s_palette + PALETTE_COUNT + direction) % PALETTE_COUNT; palette_build(); break;
  case 1: s_auto_scale = !s_auto_scale; if (s_auto_scale) { s_scale_valid = false; scale_update(); } break;
  case 2: s_markers = !s_markers; break;
  case 3:
    if (frame_valid(&s_display) && (s_hold || is_live())) { s_save_requested = true; s_notice_ticks = NOTICE_TICKS; s_menu = false; }
    else { s_saved = false; s_save_error = ESP_ERR_INVALID_STATE; }
    break;
  case 4: s_landscape = !s_landscape; s_previous_valid = false; break;
  case 5: s_details = true; break;
  default: break;
  }
}
static void input(const tos_ui_event_t *event) {
  if (event->action != TOS_KEY_PRESS) return;
  unsigned key = event->key;
  if (s_landscape) {
    if (key == TOS_KEY_UP) key = TOS_KEY_LEFT;
    else if (key == TOS_KEY_DOWN) key = TOS_KEY_RIGHT;
    else if (key == TOS_KEY_LEFT) key = TOS_KEY_DOWN;
    else if (key == TOS_KEY_RIGHT) key = TOS_KEY_UP;
  }
  s_dirty = true;
  if (key == TOS_KEY_BACK) {
    if (s_details) s_details = false;
    else if (s_menu) s_menu = false;
    else request_stop();
    return;
  }
  if (s_stopping) return;
  if (s_details) { if (key == TOS_KEY_OK || key == TOS_KEY_LEFT) s_details = false; return; }
  if (s_menu) {
    if (key == TOS_KEY_UP) s_setting = (s_setting + MENU_ROWS - 1U) % MENU_ROWS;
    else if (key == TOS_KEY_DOWN) s_setting = (s_setting + 1U) % MENU_ROWS;
    else if (key == TOS_KEY_LEFT) change_setting(-1);
    else if (key == TOS_KEY_RIGHT || key == TOS_KEY_OK) change_setting(1);
    return;
  }
  if (key == TOS_KEY_LEFT || key == TOS_KEY_UP) { s_menu = true; if (s_error || s_status.state == STATE_ERROR) { s_setting = MENU_ROWS - 1U; s_details = true; } }
  else if (key == TOS_KEY_RIGHT) { s_palette = (s_palette + 1U) % PALETTE_COUNT; palette_build(); }
  else if (key == TOS_KEY_OK && (s_hold || is_live())) { s_hold = !s_hold; if (!s_hold) { s_display = s_status; scale_update(); } }
  else if (key == TOS_KEY_DOWN && (s_hold || is_live())) { s_save_requested = true; s_notice_ticks = NOTICE_TICKS; }
}
static void accept_snapshot(const tos_thermal_snapshot_t *next) {
  bool before_live = is_live();
  if (next->state != s_status.state || next->sequence != s_status.sequence ||
      next->error != s_status.error || next->running != s_status.running) s_dirty = true;
  s_status = *next;
  if (!s_hold && frame_valid(next) && (!frame_valid(&s_display) || next->sequence != s_display.sequence)) { s_display = *next; scale_update(); }
  if (before_live != is_live()) s_dirty = true;
  if (s_stopping && !next->running) { s_opened = false; s_exit = true; }
}
static void save_frame(void) {
  s_save_error = s_api->thermal->save(&s_display, s_save_path, sizeof(s_save_path));
  s_saved = s_save_error == ESP_OK;
  s_save_requested = false;
  s_notice_ticks = NOTICE_TICKS;
  s_dirty = true;
  s_api->log(s_saved ? TOS_LOG_INFO : TOS_LOG_ERROR, TAG,
             "THERMALVIEW save=%ld sequence=%lu path=%s\n", (long)s_save_error,
             (unsigned long)s_display.sequence, s_saved ? s_save_path : "");
}
static void export_frame(void) {
  s_api->log(TOS_LOG_INFO, TAG, "THERMALVIEW FRAME_BEGIN 240 320 RGB565_RLE_HEX\n");
  for (unsigned y = 0; y < PANEL_HEIGHT && !s_api->should_stop() && !s_api->resource_lost(); y++) {
    char row[PANEL_WIDTH * 6 + 1], *out = row;
    for (unsigned x = 0; x < PANEL_WIDTH;) {
      uint16_t color = s_frame[y * PANEL_WIDTH + x];
      unsigned count = 1;
      while (x + count < PANEL_WIDTH && count < 255U && s_frame[y * PANEL_WIDTH + x + count] == color) count++;
      *out++ = HEX[count >> 4]; *out++ = HEX[count & 15U];
      for (int shift = 12; shift >= 0; shift -= 4) *out++ = HEX[(color >> shift) & 15U];
      x += count;
    }
    *out = 0; s_api->log(TOS_LOG_INFO, TAG, "ROW %u %s\n", y, row); s_api->yield();
  }
  s_api->log(TOS_LOG_INFO, TAG, "THERMALVIEW FRAME_END\n");
}
static int console(int argc, char **argv) {
  unsigned command = argc == 2 && equal(argv[1], "frame") ? COMMAND_FRAME :
                     argc == 1 || (argc == 2 && equal(argv[1], "status")) ? COMMAND_STATUS : 0;
  if (!command) return 1;
  __atomic_fetch_or(&s_commands, command, __ATOMIC_RELAXED);
  return 0;
}
int app_main(const tos_api_t *api, int argc, char **argv) {
  (void)argc; (void)argv;
  if (api == NULL || api->abi_major != 1U || api->abi_minor < 28U || api->thermal == NULL ||
      api->ui == NULL || api->ui->get_theme == NULL) return 1;
  s_api = api;
  int result = 1;
  bool canvas = false, registered = false;
  s_frame = api->mem_alloc(FRAME_BYTES); s_previous = api->mem_alloc(FRAME_BYTES);
  if (s_frame == NULL || s_previous == NULL) { api->log(TOS_LOG_ERROR, TAG, "Frame allocation failed\n"); goto cleanup; }
  if (api->ui->get_theme(&s_theme) != ESP_OK) { api->log(TOS_LOG_ERROR, TAG, "Theme unavailable\n"); goto cleanup; }
  int32_t width = 0, height = 0;
  if (api->ui->canvas_begin(&width, &height) != ESP_OK) goto cleanup;
  canvas = true;
  if (width != PANEL_WIDTH || height != PANEL_HEIGHT) goto cleanup;
  if (api->console_register("thermalview", "ThermalView status | frame", console) != ESP_OK) goto cleanup;
  registered = true;
  palette_build();
  s_error = api->thermal->start(); s_opened = s_error == ESP_OK;
  if (!s_opened) { s_status.state = STATE_ERROR; s_status.error = s_error; text_add(s_status.detail, "USB camera could not start"); }
  while (!s_exit && !api->should_stop() && !api->resource_lost()) {
    tos_ui_event_t event;
    while (api->ui->poll_event(&event)) input(&event);
    if (s_exit || api->should_stop() || api->resource_lost()) break;
    if (s_opened && api->thermal->get(&s_next) == ESP_OK) accept_snapshot(&s_next);
    if (s_ticks % THEME_POLL_TICKS == 0) {
      tos_ui_theme_t theme;
      if (api->ui->get_theme(&theme) == ESP_OK) {
        if (theme.background != s_theme.background || theme.text != s_theme.text || theme.muted != s_theme.muted ||
            theme.accent != s_theme.accent || theme.border != s_theme.border || theme.selection != s_theme.selection) {
          s_theme = theme; s_dirty = true; s_previous_valid = false;
        }
      }
    }
    if (s_notice_ticks && --s_notice_ticks == 0) s_dirty = true;
    if (++s_ticks % FORCE_REDRAW_TICKS == 0) { s_dirty = true; s_previous_valid = false; }
    if (s_dirty) {
      render(); esp_err_t error = present();
      if (error == ESP_ERR_TIMEOUT) { if (++s_ui_retries >= UI_RETRY_LIMIT) goto cleanup; }
      else if (error != ESP_OK) goto cleanup;
      else { s_dirty = false; s_ui_retries = 0; }
    }
    if (s_save_requested) save_frame();
    unsigned commands = __atomic_exchange_n(&s_commands, 0, __ATOMIC_RELAXED);
    if (commands & COMMAND_STATUS) api->log(TOS_LOG_INFO, TAG,
      "THERMALVIEW state=%lu error=%ld sequence=%lu frames=%lu bytes=%lu age=%lu fps_milli=%lu hold=%u landscape=%u\n",
      (unsigned long)s_status.state, (long)(s_error ? s_error : s_status.error), (unsigned long)s_status.sequence,
      (unsigned long)s_status.frames, (unsigned long)s_status.bytes, (unsigned long)s_status.frame_age_ms,
      (unsigned long)s_status.fps_milli, s_hold, s_landscape);
    if (commands & COMMAND_FRAME) export_frame();
    api->delay_ms(POLL_MS);
  }
  result = 0;
cleanup:
  if (registered) api->console_unregister("thermalview");
  if (s_opened) api->thermal->stop();
  if (canvas) api->ui->canvas_end();
  if (s_previous != NULL) api->mem_free(s_previous);
  if (s_frame != NULL) api->mem_free(s_frame);
  return result;
}
