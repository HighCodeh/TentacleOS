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
#define memcpy uhf_test_memcpy
#define memset uhf_test_memset
#include "app.c"
#undef memcpy
#undef memset

static uint16_t s_panel[PANEL_WIDTH * PANEL_HEIGHT];
static unsigned s_test_saves, s_test_stops, s_test_blits, s_test_clears, s_test_pauses;
static uint32_t s_test_saved_reads;
static bool s_test_fail_blit, s_test_fail_save, s_test_fail_pause;
static esp_err_t blit_test(const void *pixels, int32_t x, int32_t y, int32_t width, int32_t height) {
  assert(x >= 0 && y >= 0 && width > 0 && height > 0 && x + width <= PANEL_WIDTH && y + height <= PANEL_HEIGHT);
  if (s_test_fail_blit) { s_test_fail_blit = false; return ESP_ERR_TIMEOUT; }
  for (int row = 0; row < height; row++) memcpy(s_panel + (y + row) * PANEL_WIDTH + x, (const uint16_t *)pixels + row * width, (size_t)width * 2U);
  s_test_blits++;
  return ESP_OK;
}
static esp_err_t stop_test(void) { s_test_stops++; return ESP_OK; }
static esp_err_t clear_test(void) { s_test_clears++; return ESP_OK; }
static esp_err_t pause_test(bool is_paused) { (void)is_paused; s_test_pauses++; return s_test_fail_pause ? ESP_FAIL : ESP_OK; }
static esp_err_t save_test(const tos_uhf_snapshot_t *snapshot, char *out_path, size_t capacity) {
  assert(capacity >= 160U); assert(snapshot->stored_tags > 0);
  s_test_saved_reads = snapshot->total_reads; s_test_saves++;
  snprintf(out_path, capacity, "/sdcard/uhf/test-tags.csv");
  return s_test_fail_save ? ESP_FAIL : ESP_OK;
}
static void log_test(tos_log_level_t level, const char *tag, const char *fmt, ...) { (void)level; (void)tag; (void)fmt; }
static void key(unsigned key) { tos_ui_event_t event = {.key = key, .action = TOS_KEY_PRESS}; input(&event); }
static void write_preview(const char *dir, const char *name) {
  render(); assert(present() == ESP_OK); assert(memcmp(s_panel, s_frame, FRAME_BYTES) == 0);
  char path[1024]; snprintf(path, sizeof(path), "%s/%s.ppm", dir, name);
  FILE *file = fopen(path, "wb"); assert(file); fprintf(file, "P6\n%d %d\n255\n", view_width(), view_height());
  for (int y = 0; y < view_height(); y++) for (int x = 0; x < view_width(); x++) {
    uint32_t color = unpack(s_frame[frame_index(x, y)]);
    uint8_t rgb[] = {color >> 16, color >> 8, color}; assert(fwrite(rgb, 1, 3, file) == 3);
  }
  assert(fclose(file) == 0);
}
static void fixture(void) {
  memset(s_next, 0, sizeof(*s_next));
  s_next->state = TOS_UHF_STATE_LIVE; s_next->connected = 1; s_next->running = 1;
  s_next->sequence = 10; s_next->stored_tags = 7;
  s_next->report_count = 492; s_next->elapsed_ms = 35421; s_next->last_read_age_ms = 103;
  s_next->usb_vid = 0x03EB; s_next->usb_pid = 0x2421;
  for (unsigned i = 0; i < s_next->stored_tags; i++) {
    snprintf(s_next->tags[i].text, ID_BYTES, "E2806894000050123456%04u", i + 1U);
    s_next->tags[i].reads = i == 0 ? 53U : 12U + i;
    s_next->total_reads += s_next->tags[i].reads;
    s_next->tags[i].first_seen_ms = 1000U + i * 150U;
    s_next->tags[i].last_seen_ms = 35318U - i * 800U;
  }
  snprintf(s_next->detail, sizeof(s_next->detail), "USB UHF reader / inventory");
  accept_snapshot(s_next);
}
static void mac_fixture(void) {
  // Third inventory event in the Mac capture on 2026-12-03, before its stop command.
  memset(s_next, 0, sizeof(*s_next));
  s_next->state = TOS_UHF_STATE_LIVE; s_next->connected = 1; s_next->running = 1;
  s_next->sequence = 3; s_next->stored_tags = 1; s_next->total_reads = 3;
  s_next->report_count = 9; s_next->vendor_report_count = 9; s_next->vendor_ready = 1;
  s_next->elapsed_ms = 3756; s_next->usb_vid = 0x03EB; s_next->usb_pid = 0x2421;
  snprintf(s_next->tags[0].text, ID_BYTES, "E2806A960000501F15191A78");
  s_next->tags[0].reads = 3; s_next->tags[0].first_seen_ms = 748; s_next->tags[0].last_seen_ms = 3756;
  snprintf(s_next->detail, sizeof(s_next->detail), "USB UHF reader / inventory");
  accept_snapshot(s_next);
}
static void verify_id_layout(void) {
  unsigned max_advance = 0;
  for (unsigned i = 0; i <= ASCII_LAST - ASCII_FIRST; i++) if (FONT_12[i].advance > max_advance) max_advance = FONT_12[i].advance;
  unsigned chars_per_line = (view_width() - CONTENT_MARGIN * 2U) / max_advance;
  unsigned max_lines = (ID_BYTES - 1U + chars_per_line - 1U) / chars_per_line;
  int end = (s_landscape ? 58 : ID_TOP) + ((int)max_lines - 1) * (s_landscape ? 14 : TAG_LINE_HEIGHT) + 15;
  assert(end <= (s_landscape ? 145 : view_height() - 112));
}
int main(int argc, char **argv) {
  assert(argc == 2);
  tos_ui_api_t ui = {.canvas_blit = blit_test};
  tos_uhf_api_t uhf = {.stop = stop_test, .save = save_test, .clear = clear_test, .pause = pause_test};
  tos_api_t api = {.ui = &ui, .uhf = &uhf, .log = log_test};
  s_api = &api;
  s_frame = calloc(PANEL_WIDTH * PANEL_HEIGHT, sizeof(*s_frame));
  s_previous = calloc(PANEL_WIDTH * PANEL_HEIGHT, sizeof(*s_previous));
  s_status = calloc(1, sizeof(*s_status)); s_next = calloc(1, sizeof(*s_next)); s_save = calloc(1, sizeof(*s_save));
  assert(s_frame && s_previous && s_status && s_next && s_save);
  s_theme = (tos_ui_theme_t){.background = 0, .text = 0xF5EFFF, .muted = 0xAAA1BA,
    .accent = 0xBD98FF, .border = 0x58317E, .selection = 0x110B1D};
  s_status->state = TOS_UHF_STATE_UNPLUG;
  write_preview(argv[1], "portrait-connect");
  mac_fixture(); write_preview(argv[1], "portrait-mac-capture-ui-preview");
  s_page = UHFVIEW_PAGE_TAG; write_preview(argv[1], "portrait-mac-capture-tag-ui-preview");
  s_page = UHFVIEW_PAGE_LIST;
  fixture(); write_preview(argv[1], "portrait-list-fixture");
  unsigned previous_blits = s_test_blits; assert(present() == ESP_OK && s_test_blits == previous_blits);
  key(TOS_KEY_DOWN); assert(s_selected == 1); key(TOS_KEY_OK); assert(s_page == UHFVIEW_PAGE_TAG);
  write_preview(argv[1], "portrait-tag-fixture"); key(TOS_KEY_BACK); assert(s_page == UHFVIEW_PAGE_LIST);
  key(TOS_KEY_RIGHT); assert(s_status->paused && s_test_pauses == 1);
  write_preview(argv[1], "portrait-paused-fixture"); key(TOS_KEY_RIGHT); assert(!s_status->paused);
  s_test_fail_pause = true; key(TOS_KEY_RIGHT); assert(!s_status->paused && s_error == ESP_FAIL);
  s_test_fail_pause = false; key(TOS_KEY_RIGHT); assert(s_status->paused && !s_error);
  key(TOS_KEY_LEFT); assert(s_page == UHFVIEW_PAGE_MENU); s_setting = 1; key(TOS_KEY_OK);
  assert(s_save_requested && s_page == UHFVIEW_PAGE_LIST);
  uint32_t copied_reads = s_save->total_reads; s_status->total_reads++;
  save_list(); assert(s_test_saves == 1 && s_test_saved_reads == copied_reads && s_saved);
  write_preview(argv[1], "portrait-saved-fixture");
  s_test_fail_save = true; request_save(); save_list(); assert(!s_saved && s_save_error == ESP_FAIL);
  write_preview(argv[1], "portrait-save-error-fixture"); s_test_fail_save = false;
  key(TOS_KEY_LEFT); s_setting = 2; key(TOS_KEY_OK); assert(s_page == UHFVIEW_PAGE_CLEAR);
  write_preview(argv[1], "portrait-clear-confirmation");
  assert(s_frame[frame_index(6, view_height() - FOOTER_HEIGHT + 12)] == rgb565(s_theme.background));
  key(TOS_KEY_BACK); assert(!s_test_clears && s_page == UHFVIEW_PAGE_MENU);
  key(TOS_KEY_OK); key(TOS_KEY_OK); assert(s_test_clears == 1 && !tag_count() && !s_status->total_reads);
  request_save(); assert(!s_save_requested && s_save_error == ESP_ERR_INVALID_STATE);
  fixture(); s_notice_ticks = 0; s_page = UHFVIEW_PAGE_MENU;
  for (s_setting = 0; s_setting < MENU_ROWS; s_setting++) { render(); assert(present() == ESP_OK); assert(memcmp(s_panel, s_frame, FRAME_BYTES) == 0); }
  s_setting = 3; write_preview(argv[1], "portrait-menu");
  s_page = UHFVIEW_PAGE_USB; write_preview(argv[1], "portrait-usb-fixture");
  s_page = UHFVIEW_PAGE_TAG; s_selected = 0;
  memset(s_status->tags[0].text, 'W', ID_BYTES - 1U); s_status->tags[0].text[ID_BYTES - 1U] = 0;
  verify_id_layout(); write_preview(argv[1], "portrait-long-id-fixture");
  s_landscape = true; s_previous_valid = false; verify_id_layout();
  write_preview(argv[1], "landscape-long-id-fixture");
  fixture(); s_page = UHFVIEW_PAGE_LIST; write_preview(argv[1], "landscape-list-fixture");
  key(TOS_KEY_LEFT); assert(s_selected == 1); key(TOS_KEY_OK); assert(s_page == UHFVIEW_PAGE_TAG);
  write_preview(argv[1], "landscape-tag-fixture");
  s_page = UHFVIEW_PAGE_MENU; s_setting = 4; write_preview(argv[1], "landscape-menu");
  s_page = UHFVIEW_PAGE_USB; write_preview(argv[1], "landscape-usb-fixture");
  s_page = UHFVIEW_PAGE_CLEAR; write_preview(argv[1], "landscape-clear-confirmation");
  s_landscape = false; s_page = UHFVIEW_PAGE_LIST; s_status->state = TOS_UHF_STATE_ERROR; s_status->error = ESP_ERR_INVALID_STATE;
  write_preview(argv[1], "portrait-error-with-retained-tags");
  key(TOS_KEY_LEFT); assert(s_page == UHFVIEW_PAGE_USB && s_setting == MENU_ROWS - 1U);
  key(TOS_KEY_BACK); assert(s_page == UHFVIEW_PAGE_MENU); key(TOS_KEY_BACK); assert(s_page == UHFVIEW_PAGE_LIST);
  s_next->stored_tags = TAG_CAPACITY + 1U; accept_snapshot(s_next); assert(tag_count() == TAG_CAPACITY);
  s_next->dropped_tags = 7; accept_snapshot(s_next);
  write_preview(argv[1], "portrait-list-full-fixture");
  s_selected = TAG_CAPACITY - 1U; s_next->stored_tags = 1; accept_snapshot(s_next); assert(s_selected == 0);
  s_theme = (tos_ui_theme_t){.background = 0, .text = 0xFFFFFF, .muted = 0xAAFFFF,
    .accent = 0x00E8CD, .border = 0x248A94, .selection = 0x002323};
  fixture(); write_preview(argv[1], "portrait-alternate-theme");
  s_theme = (tos_ui_theme_t){.background = 0xFFFFFF, .text = 0x110B1D, .muted = 0x4C3A6B,
    .accent = 0x6B21A8, .border = 0xA889B8, .selection = 0xEDE5F5};
  write_preview(argv[1], "portrait-light-theme");
  render(); s_test_fail_blit = true; s_previous_valid = false;
  assert(present() == ESP_ERR_TIMEOUT && !s_previous_valid); assert(present() == ESP_OK && s_previous_valid);
  assert(memcmp(s_panel, s_frame, FRAME_BYTES) == 0);
  char time[32]; time_text(time, UINT32_MAX); assert(strcmp(time, "1193:02:47") == 0);
  s_opened = true; key(TOS_KEY_BACK); assert(s_test_stops == 1 && s_stopping); key(TOS_KEY_BACK); assert(s_test_stops == 1);
  s_next->running = 0; s_next->state = TOS_UHF_STATE_IDLE; accept_snapshot(s_next); assert(s_exit && !s_opened);
  free(s_save); free(s_next); free(s_status); free(s_previous); free(s_frame);
  puts("PASS: rendering bounds, full ID layout, portrait/landscape, themes, dirty blit/retry, exact snapshot save, failures, pause, clear confirmation, navigation and async stop. UI fixtures only.");
  return 0;
}
