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

#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef memcpy
#undef memset
#define memcpy thermal_test_memcpy
#define memset thermal_test_memset
#include "app.c"
#undef memcpy
#undef memset

static uint16_t panel[PANEL_WIDTH * PANEL_HEIGHT];
static unsigned saves, stops, blits;
static uint32_t saved_sequence;
static bool fail_blit;
static esp_err_t blit(const void *pixels, int32_t x, int32_t y, int32_t width, int32_t height) {
  assert(x >= 0 && y >= 0 && width > 0 && height > 0 && x + width <= PANEL_WIDTH && y + height <= PANEL_HEIGHT);
  if (fail_blit) { fail_blit = false; return ESP_ERR_TIMEOUT; }
  for (int row = 0; row < height; row++) memcpy(panel + (y + row) * PANEL_WIDTH + x, (const uint16_t *)pixels + row * width, (size_t)width * 2U);
  blits++;
  return ESP_OK;
}
static esp_err_t stop_test(void) { stops++; return ESP_OK; }
static esp_err_t save_test(const tos_thermal_snapshot_t *frame, char *path, size_t capacity) {
  assert(capacity >= 160U); assert(frame_valid(frame));
  saved_sequence = frame->sequence; saves++;
  snprintf(path, capacity, "/sdcard/thermal/test-frame.csv");
  return ESP_OK;
}
static void log_test(tos_log_level_t level, const char *tag, const char *fmt, ...) { (void)level; (void)tag; (void)fmt; }
static void key(unsigned key) { tos_ui_event_t event = {.key = key, .action = TOS_KEY_PRESS}; input(&event); }
static void write_preview(const char *dir, const char *name) {
  render(); assert(present() == ESP_OK); assert(memcmp(panel, s_frame, FRAME_BYTES) == 0);
  char path[1024]; snprintf(path, sizeof(path), "%s/%s.ppm", dir, name);
  FILE *file = fopen(path, "wb"); assert(file); fprintf(file, "P6\n%d %d\n255\n", view_width(), view_height());
  for (int y = 0; y < view_height(); y++) for (int x = 0; x < view_width(); x++) {
    uint32_t color = unpack(s_frame[frame_index(x, y)]);
    uint8_t rgb[] = {color >> 16, color >> 8, color}; assert(fwrite(rgb, 1, 3, file) == 3);
  }
  assert(fclose(file) == 0);
}
static void fixture(const char *path) {
  tos_thermal_snapshot_t frame = {.state = STATE_LIVE, .has_frame = 1, .connected = 1, .running = 1,
    .width = 32, .height = 24, .sequence = 10, .frames = 10, .bytes = 15440, .fps_milli = 6500,
    .frame_age_ms = 25, .usb_vid = 0x1A86, .usb_pid = 0x7523};
  if (path) {
    FILE *file = fopen(path, "r"); assert(file); unsigned width, height;
    assert(fscanf(file, "%u %u", &width, &height) == 2 && width * height <= FRAME_PIXELS);
    frame.width = width; frame.height = height;
    for (unsigned i = 0; i < width * height; i++) assert(fscanf(file, "%d", &frame.pixels_centi_c[i]) == 1);
    assert(fclose(file) == 0);
  } else {
    for (unsigned y = 0; y < frame.height; y++) for (unsigned x = 0; x < frame.width; x++) {
      int dx = (int)x - 17, dy = (int)y - 11, distance = dx * dx + dy * dy;
      frame.pixels_centi_c[y * frame.width + x] = 2200 + (distance < 70 ? (70 - distance) * 18 : (int)(x + y));
    }
  }
  frame.min_centi_c = frame.max_centi_c = frame.pixels_centi_c[0];
  for (unsigned i = 0; i < (unsigned)frame.width * frame.height; i++) {
    if (frame.pixels_centi_c[i] < frame.min_centi_c) { frame.min_centi_c = frame.pixels_centi_c[i]; frame.min_index = i; }
    if (frame.pixels_centi_c[i] > frame.max_centi_c) { frame.max_centi_c = frame.pixels_centi_c[i]; frame.max_index = i; }
  }
  frame.center_centi_c = frame.pixels_centi_c[(frame.height / 2U) * frame.width + frame.width / 2U];
  snprintf(frame.detail, sizeof(frame.detail), "LSM164X / received radiometric frames");
  accept_snapshot(&frame); assert(is_live());
}
int main(int argc, char **argv) {
  assert(argc == 2 || argc == 3);
  tos_ui_api_t ui = {.canvas_blit = blit};
  tos_thermal_api_t thermal = {.stop = stop_test, .save = save_test};
  tos_api_t api = {.ui = &ui, .thermal = &thermal, .log = log_test};
  s_api = &api;
  s_frame = calloc(PANEL_WIDTH * PANEL_HEIGHT, sizeof(*s_frame));
  s_previous = calloc(PANEL_WIDTH * PANEL_HEIGHT, sizeof(*s_previous));
  assert(s_frame && s_previous);
  s_theme = (tos_ui_theme_t){.background = 0, .text = 0xF5EFFF, .muted = 0xAAA1BA,
    .accent = 0xBD98FF, .border = 0x58317E, .selection = 0x110B1D};
  palette_build(); s_status.state = STATE_UNPLUG;
  write_preview(argv[1], "portrait-connect");
  fixture(argc == 3 ? argv[2] : NULL);
  write_preview(argv[1], argc == 3 ? "portrait-real-frame" : "portrait-synthetic-fixture");
  unsigned saved_blits = blits; assert(present() == ESP_OK && blits == saved_blits);
  key(TOS_KEY_OK); assert(s_hold); uint32_t held_sequence = s_display.sequence;
  s_next = s_status; s_next.sequence++; s_next.center_centi_c += 300; accept_snapshot(&s_next);
  assert(s_display.sequence == held_sequence);
  key(TOS_KEY_DOWN); assert(s_save_requested); save_frame(); assert(saves == 1 && saved_sequence == held_sequence);
  write_preview(argv[1], "portrait-held-saved");
  key(TOS_KEY_OK); assert(!s_hold && s_display.sequence == s_status.sequence);
  key(TOS_KEY_LEFT); assert(s_menu);
  for (s_setting = 0; s_setting < MENU_ROWS; s_setting++) { render(); assert(present() == ESP_OK); assert(memcmp(panel, s_frame, FRAME_BYTES) == 0); }
  s_setting = 1; key(TOS_KEY_OK); assert(!s_auto_scale); key(TOS_KEY_OK); assert(s_auto_scale);
  s_setting = 3; write_preview(argv[1], "portrait-menu");
  s_setting = 5; key(TOS_KEY_OK); assert(s_details); write_preview(argv[1], "portrait-usb-details");
  key(TOS_KEY_BACK); assert(!s_details && s_menu); key(TOS_KEY_BACK); assert(!s_menu);
  s_notice_ticks = 0; s_next = s_status; s_next.frame_age_ms = STALE_MS + 1U; accept_snapshot(&s_next);
  assert(!is_live()); write_preview(argv[1], "portrait-stale");
  fixture(argc == 3 ? argv[2] : NULL);
  for (s_palette = 0; s_palette < PALETTE_COUNT; s_palette++) { palette_build(); render(); assert(present() == ESP_OK); assert(memcmp(panel, s_frame, FRAME_BYTES) == 0); }
  s_palette = 0; palette_build(); s_landscape = true; s_previous_valid = false;
  write_preview(argv[1], "landscape-fixture"); s_menu = true; s_setting = 4; write_preview(argv[1], "landscape-settings");
  s_menu = false; s_details = true; write_preview(argv[1], "landscape-details"); s_details = false;
  s_status.state = STATE_ERROR; s_status.error = 259; snprintf(s_status.detail, sizeof(s_status.detail), "USB connection failed: ESP_ERR_INVALID_STATE");
  write_preview(argv[1], "landscape-error"); s_landscape = false; s_previous_valid = false; write_preview(argv[1], "portrait-error");
  fixture(argc == 3 ? argv[2] : NULL);
  s_theme = (tos_ui_theme_t){.background = 0, .text = 0xFFFFFF, .muted = 0xAAFFFF,
    .accent = 0x00E8CD, .border = 0x248A94, .selection = 0x002323};
  write_preview(argv[1], "portrait-alternate-theme");
  s_status.width = 0; assert(!frame_valid(&s_status)); s_status.width = 65535; s_status.height = 65535; assert(!frame_valid(&s_status));
  s_status.width = 1; s_status.height = 1; assert(frame_valid(&s_status)); s_hold = false; s_status.sequence++;
  s_status.min_centi_c = s_status.max_centi_c = s_status.center_centi_c = -305; s_status.pixels_centi_c[0] = -305; s_display = s_status;
  scale_update(); render(); fail_blit = true; s_previous_valid = false; assert(present() == ESP_ERR_TIMEOUT && !s_previous_valid); assert(present() == ESP_OK && s_previous_valid); assert(memcmp(panel, s_frame, FRAME_BYTES) == 0);
  char temp[32]; temperature(temp, -305); assert(strcmp(temp, "-3.1") == 0); temperature(temp, -2147483647 - 1); assert(strcmp(temp, "-21474836.5") == 0);
  s_opened = true; key(TOS_KEY_BACK); assert(stops == 1 && s_stopping); key(TOS_KEY_BACK); assert(stops == 1);
  s_next = s_status; s_next.running = 0; s_next.state = STATE_IDLE; accept_snapshot(&s_next); assert(s_exit && !s_opened);
  free(s_previous); free(s_frame);
  puts("PASS: bounds, portrait/landscape, themes, dirty blit/retry, freeze/save identity, stale handling, navigation and async stop. UI fixtures only.");
  return 0;
}
