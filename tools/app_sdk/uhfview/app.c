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
#define DETAIL_WIDTH 128U
#define POLL_MS 30U
#define FORCE_REDRAW_TICKS 34U
#define THEME_POLL_TICKS 17U
#define NOTICE_TICKS 100U
#define UI_RETRY_LIMIT 8U
#define MENU_ROWS 5U
#define COMMAND_STATUS 1U
#define COMMAND_FRAME 2U
#define ABI_MINOR 29U
#define TAG_CAPACITY TOS_UHF_MAX_TAGS
#define ID_BYTES TOS_UHF_TAG_BYTES
#define DECIMAL_BASE 10U
#define MILLISECONDS 1000U
#define SECONDS_PER_MINUTE 60U
#define SECONDS_PER_HOUR 3600U
#define VIEW_MARGIN 8
#define CONTENT_MARGIN 16
#define FOOTER_HEIGHT 30
#define PORTRAIT_ROWS 4U
#define LANDSCAPE_ROWS 2U
#define LIST_TOP 102
#define LIST_ROW_HEIGHT 44
#define TAG_LINE_HEIGHT 17
#define ID_TOP 67
#define MENU_TOP 40
#define MENU_ROW_HEIGHT 46
#define MENU_LANDSCAPE_HEIGHT 39

typedef struct { int x, y, w, h; } uhfview_rect_t;
typedef enum {
  UHFVIEW_PAGE_LIST = 0,
  UHFVIEW_PAGE_TAG,
  UHFVIEW_PAGE_MENU,
  UHFVIEW_PAGE_USB,
  UHFVIEW_PAGE_CLEAR,
  UHFVIEW_PAGE_COUNT
} uhfview_page_t;
static const char *TAG = "UHFView";
static const char *const MENU_NAMES[] = {"Inventory", "Save CSV", "Clear list", "Display", "USB details"};
static const char HEX[] = "0123456789ABCDEF";
static const tos_api_t *s_api;
static uint16_t *s_frame, *s_previous;
static tos_ui_theme_t s_theme;
static tos_uhf_snapshot_t *s_status, *s_next, *s_save;
static uint32_t s_commands;
static uhfview_page_t s_page;
static bool s_previous_valid, s_landscape, s_exit, s_opened, s_stopping;
static bool s_dirty = true, s_save_requested, s_saved;
static unsigned s_selected, s_setting, s_ticks, s_notice_ticks, s_ui_retries;
static esp_err_t s_error, s_save_error;
static char s_save_path[192];
static const char *s_notice;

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
  char digits[DECIMAL_BASE];
  unsigned count = 0;
  do { digits[count++] = '0' + value % DECIMAL_BASE; value /= DECIMAL_BASE; } while (value);
  while (count) *out++ = digits[--count];
  *out = 0;
  return out;
}
static char *two_digits(char *out, uint32_t value) {
  *out++ = '0' + value / DECIMAL_BASE;
  *out++ = '0' + value % DECIMAL_BASE;
  *out = 0;
  return out;
}
static void time_text(char *out, uint32_t elapsed_ms) {
  uint32_t seconds = elapsed_ms / MILLISECONDS;
  out = seconds / SECONDS_PER_HOUR < 100U ? two_digits(out, seconds / SECONDS_PER_HOUR) : number_add(out, seconds / SECONDS_PER_HOUR);
  *out++ = ':'; out = two_digits(out, seconds / SECONDS_PER_MINUTE % SECONDS_PER_MINUTE);
  *out++ = ':'; two_digits(out, seconds % SECONDS_PER_MINUTE);
}
#include "drawing.h"

static unsigned tag_count(void) {
  return s_status->stored_tags > TAG_CAPACITY ? TAG_CAPACITY : s_status->stored_tags;
}
static bool has_reader_error(void) {
  return s_error || s_status->state == TOS_UHF_STATE_ERROR;
}
static void notice(const char *text) {
  s_notice = text; s_notice_ticks = NOTICE_TICKS; s_dirty = true;
}
static void footer(const char *left, const char *ok, const char *back) {
  const char *labels[] = {left, ok, back};
  int step = (view_width() - 12) / 3, y = view_height() - FOOTER_HEIGHT;
  for (int i = 0; i < 3; i++) {
    uhfview_rect_t rect = {6 + i * step, y, step - 4, 24};
    if (!labels[i][0]) continue;
    card(rect, i == 1); s_ink = i == 1 ? s_theme.text : s_theme.accent;
    label(rect.x + (rect.w - text_width(FONT_SMALL, labels[i])) / 2, y + 4, FONT_SMALL, labels[i]);
  }
}
static const char *state_text(void) {
  if (s_stopping) return "CLOSING";
  if (has_reader_error()) return "ERROR";
  if (s_status->paused) return "PAUSED";
  if (s_status->connected) return "READY";
  return "NO USB";
}
static void heading(void) {
  for (int y = 0; y < 31; y++)
    box((uhfview_rect_t){0, y, view_width(), 1}, blend(s_theme.accent, s_theme.background, 160U + (unsigned)y * 95U / 30U), 0);
  s_ink = s_theme.text; label(9, 1, FONT_TITLE, "UHF");
  const char *state = state_text();
  int width = text_width(FONT_SMALL, state) + 16;
  card((uhfview_rect_t){view_width() - width - VIEW_MARGIN, 5, width, 21}, false);
  s_ink = s_theme.text; label(view_width() - width, 8, FONT_SMALL, state);
}
static void pair(int y, const char *name, const char *value) {
  s_ink = s_theme.muted; label(CONTENT_MARGIN, y, FONT_SMALL, name);
  s_ink = s_theme.text; label(view_width() - CONTENT_MARGIN - text_width(FONT_SMALL, value), y, FONT_SMALL, value);
}
static void number_pair(int y, const char *name, uint32_t value) {
  char text[DECIMAL_BASE + 1U]; number_add(text, value); pair(y, name, text);
}
static void id_excerpt(char *out, const char *id, int width) {
  unsigned length = 0;
  while (length < ID_BYTES - 1U && id[length]) { out[length] = id[length]; length++; }
  out[length] = 0;
  if (text_width(FONT_BODY, out) <= width) return;
  unsigned tail = length > 4U ? 4U : 0U;
  unsigned head = length - tail;
  do {
    head--;
    for (unsigned i = 0; i < head; i++) out[i] = id[i];
    char *end = text_add(out + head, "..");
    for (unsigned i = 0; i < tail; i++) *end++ = id[length - tail + i];
    *end = 0;
  } while (head && text_width(FONT_BODY, out) > width);
}
static void list_row(unsigned index, int y) {
  char text[ID_BYTES + 3U], count[DECIMAL_BASE + 1U];
  number_add(count, s_status->tags[index].reads);
  int count_width = text_width(FONT_BODY, count);
  bool is_selected = index == s_selected;
  card((uhfview_rect_t){VIEW_MARGIN, y, view_width() - CONTENT_MARGIN, LIST_ROW_HEIGHT - 4}, is_selected);
  s_ink = is_selected ? s_theme.text : s_theme.muted;
  id_excerpt(text, s_status->tags[index].text, view_width() - 52 - count_width);
  label(CONTENT_MARGIN, y + 3, FONT_BODY, text);
  s_ink = s_theme.accent;
  label(view_width() - CONTENT_MARGIN - count_width, y + 3, FONT_BODY, count);
  char *out = text_add(text, "Last "); time_text(out, s_status->tags[index].last_seen_ms);
  s_ink = s_theme.muted; label(CONTENT_MARGIN, y + 23, FONT_SMALL, text);
  out = text_add(text, "#"); number_add(out, index + 1U);
  label(view_width() - CONTENT_MARGIN - text_width(FONT_SMALL, text), y + 23, FONT_SMALL, text);
}
static void dashboard(void) {
  char text[32];
  number_add(text, tag_count()); s_ink = s_theme.text; label(12, 34, FONT_LARGE, text);
  s_ink = s_theme.muted; label(13, 75, FONT_SMALL, "UNIQUE TAGS");
  number_add(text, s_status->total_reads);
  s_ink = s_theme.text; label(view_width() - 13 - text_width(FONT_TITLE, text), 43, FONT_TITLE, text);
  s_ink = s_theme.muted; const char *reads = "TOTAL READS";
  label(view_width() - 13 - text_width(FONT_SMALL, reads), 75, FONT_SMALL, reads);
  if (tag_count()) {
    unsigned visible = s_landscape ? LANDSCAPE_ROWS : PORTRAIT_ROWS;
    unsigned first = s_selected >= visible ? s_selected - visible + 1U : 0;
    for (unsigned row = 0; row < visible && first + row < tag_count(); row++)
      list_row(first + row, LIST_TOP + (int)row * LIST_ROW_HEIGHT);
  } else {
    int top = s_landscape ? 102 : 127;
    card((uhfview_rect_t){VIEW_MARGIN, top, view_width() - CONTENT_MARGIN, s_landscape ? 82 : 123}, false);
    s_ink = s_theme.text;
    centered(top + 12, FONT_BODY, has_reader_error() ? "Reader unavailable" : s_status->paused ? "Inventory paused" : s_status->connected ? "Ready for a tag" : "Connect the UHF reader");
    s_ink = s_theme.muted;
    wrapped(top + 38, has_reader_error() ? "LEFT opens USB details." : s_status->paused ? "RIGHT resumes inventory." : s_status->connected ? "Bring a tag near the reader. IDs appear here." : "USB-C / Zhenyi A7");
  }
  int hint_y = view_height() - 46;
  if (has_reader_error()) {
    s_ink = s_theme.accent; centered(hint_y, FONT_SMALL, "Reader error / < for details");
  } else if (s_notice_ticks && s_notice) {
    box((uhfview_rect_t){VIEW_MARGIN, hint_y - 2, view_width() - CONTENT_MARGIN, 17}, s_theme.background, 0);
    s_ink = s_theme.accent; centered(hint_y, FONT_SMALL, s_notice);
  } else {
    const char *hint = s_status->dropped_tags ? "List full / new IDs not stored" :
                       s_status->paused ? "> Resume inventory" :
                       tag_count() ? "^ v Select    > Pause" : "> Pause inventory";
    s_ink = s_status->dropped_tags ? s_theme.accent : s_theme.muted;
    centered(hint_y, FONT_SMALL, hint);
  }
  footer(has_reader_error() ? "< USB" : "< Menu", "OK Tag", "BACK Exit");
}
static void tag_details(void) {
  if (!tag_count()) { s_page = UHFVIEW_PAGE_LIST; dashboard(); return; }
  char text[ID_BYTES];
  s_ink = s_theme.muted; label(CONTENT_MARGIN, 42, FONT_SMALL, "FULL TAG ID");
  char *out = text_add(text, "#"); number_add(out, s_selected + 1U);
  label(view_width() - CONTENT_MARGIN - text_width(FONT_SMALL, text), 42, FONT_SMALL, text);
  const char *id = s_status->tags[s_selected].text;
  unsigned remaining = ID_BYTES - 1U, row = 0;
  while (*id && remaining) {
    unsigned count = 0;
    while (count < remaining && id[count]) {
      text[count] = id[count]; text[count + 1U] = 0;
      if (text_width(FONT_SMALL, text) > view_width() - CONTENT_MARGIN * 2) break;
      count++;
    }
    if (!count) break;
    text[count] = 0; s_ink = s_theme.text;
    label(CONTENT_MARGIN, (s_landscape ? 58 : ID_TOP) + (int)row * (s_landscape ? 14 : TAG_LINE_HEIGHT), FONT_SMALL, text);
    id += count; remaining -= count; row++;
  }
  int bottom = s_landscape ? 145 : view_height() - 112;
  number_pair(bottom, "Reads", s_status->tags[s_selected].reads);
  time_text(text, s_status->tags[s_selected].first_seen_ms); pair(bottom + 22, "First seen", text);
  time_text(text, s_status->tags[s_selected].last_seen_ms); pair(bottom + 44, "Last seen", text);
  if (!s_landscape) { s_ink = s_theme.muted; centered(bottom + 66, FONT_SMALL, "Time since session start"); }
  footer("^ v Tags", "OK List", "BACK List");
}
static void menu_value(unsigned index, char *out) {
  switch (index) {
  case 0: text_add(out, s_status->paused ? "Paused / select to resume" : "Scanning / select to pause"); break;
  case 1: text_add(out, s_saved ? "Saved / select to save again" : s_save_error ? "Failed / select to retry" : "Tag list to microSD"); break;
  case 2: text_add(out, "Reset local IDs and counts"); break;
  case 3: text_add(out, s_landscape ? "Landscape" : "Portrait"); break;
  default: text_add(out, "Connection and input counters"); break;
  }
}
static void settings(void) {
  unsigned visible = s_landscape ? 4U : MENU_ROWS;
  unsigned first = s_setting >= visible ? s_setting - visible + 1U : 0;
  int row_height = s_landscape ? MENU_LANDSCAPE_HEIGHT : MENU_ROW_HEIGHT;
  for (unsigned row = 0; row < visible && first + row < MENU_ROWS; row++) {
    unsigned index = first + row;
    int y = MENU_TOP + (int)row * row_height;
    card((uhfview_rect_t){VIEW_MARGIN, y, view_width() - CONTENT_MARGIN, row_height - 4}, index == s_setting);
    s_ink = s_theme.muted; label(CONTENT_MARGIN, y + 3, FONT_SMALL, MENU_NAMES[index]);
    char text[DETAIL_WIDTH]; menu_value(index, text); s_ink = s_theme.text;
    label(CONTENT_MARGIN, y + 20, FONT_SMALL, text);
  }
  footer("^ v Move", "OK Select", "BACK Done");
}
static void usb_details(void) {
  card((uhfview_rect_t){VIEW_MARGIN, 41, view_width() - CONTENT_MARGIN, 66}, false);
  s_ink = s_theme.text;
  wrapped(49, s_status->detail[0] ? s_status->detail : s_error ? "Reader could not start" : "Waiting for USB reader");
  char text[32], *out = text;
  for (int shift = 12; shift >= 0; shift -= 4) *out++ = HEX[(s_status->usb_vid >> shift) & 15U];
  *out++ = ':';
  for (int shift = 12; shift >= 0; shift -= 4) *out++ = HEX[(s_status->usb_pid >> shift) & 15U];
  *out = 0;
  pair(116, "USB VID:PID", text);
  number_pair(138, "Input reports", s_status->report_count);
  number_pair(160, "Rejected reports", s_status->malformed_reports);
  number_pair(182, "Unstored new tags", s_status->dropped_tags);
  if (!s_landscape) {
    time_text(text, s_status->elapsed_ms); pair(204, "Session time", text);
    number_pair(226, "Error code", s_error ? (uint32_t)s_error : (uint32_t)s_status->error);
    number_pair(248, "Vendor HID reports", s_status->vendor_report_count);
  }
  footer("< Menu", "OK Done", "BACK Done");
}
static void clear_dialog(void) {
  int top = s_landscape ? 57 : 90;
  card((uhfview_rect_t){VIEW_MARGIN, top, view_width() - CONTENT_MARGIN, 112}, true);
  s_ink = s_theme.text; centered(top + 15, FONT_TITLE, "Clear this list?");
  s_ink = s_theme.muted; wrapped(top + 51, "IDs and read counts will reset. Saved CSV files stay on microSD.");
  footer("", "OK Clear", "BACK Keep");
}
static void render(void) {
  uint16_t background = rgb565(s_theme.background);
  for (unsigned i = 0; i < PANEL_WIDTH * PANEL_HEIGHT; i++) s_frame[i] = background;
  heading();
  switch (s_page) {
  case UHFVIEW_PAGE_TAG: tag_details(); break;
  case UHFVIEW_PAGE_MENU: settings(); break;
  case UHFVIEW_PAGE_USB: usb_details(); break;
  case UHFVIEW_PAGE_CLEAR: clear_dialog(); break;
  default: dashboard(); break;
  }
}
static void request_stop(void) {
  if (s_stopping) return;
  if (!s_opened) { s_exit = true; return; }
  s_error = s_api->uhf->stop();
  if (s_error == ESP_OK) s_stopping = true;
  else s_page = UHFVIEW_PAGE_USB;
  s_dirty = true;
}
static void toggle_pause(void) {
  s_error = s_api->uhf->pause(!s_status->paused);
  if (s_error == ESP_OK) {
    s_status->paused = !s_status->paused;
    notice(s_status->paused ? "Inventory paused" : "Inventory resumed");
  } else notice("Inventory change failed");
}
static void request_save(void) {
  if (!tag_count()) { s_saved = false; s_save_error = ESP_ERR_INVALID_STATE; notice("No tags to save"); s_page = UHFVIEW_PAGE_LIST; return; }
  *s_save = *s_status;
  s_save_requested = true;
  s_page = UHFVIEW_PAGE_LIST;
  notice("Saving CSV...");
}
static void select_setting(void) {
  switch (s_setting) {
  case 0: toggle_pause(); break;
  case 1: request_save(); break;
  case 2: s_page = UHFVIEW_PAGE_CLEAR; break;
  case 3: s_landscape = !s_landscape; s_previous_valid = false; break;
  default: s_page = UHFVIEW_PAGE_USB; break;
  }
}
static void input(const tos_ui_event_t *event) {
  if (event->action != TOS_KEY_PRESS && event->action != TOS_KEY_REPEAT) return;
  unsigned key = event->key;
  if (s_landscape) {
    if (key == TOS_KEY_UP) key = TOS_KEY_LEFT;
    else if (key == TOS_KEY_DOWN) key = TOS_KEY_RIGHT;
    else if (key == TOS_KEY_LEFT) key = TOS_KEY_DOWN;
    else if (key == TOS_KEY_RIGHT) key = TOS_KEY_UP;
  }
  if (event->action == TOS_KEY_REPEAT && key != TOS_KEY_UP && key != TOS_KEY_DOWN) return;
  s_dirty = true;
  if (key == TOS_KEY_BACK) {
    if (s_page == UHFVIEW_PAGE_USB || s_page == UHFVIEW_PAGE_CLEAR) s_page = UHFVIEW_PAGE_MENU;
    else if (s_page != UHFVIEW_PAGE_LIST) s_page = UHFVIEW_PAGE_LIST;
    else request_stop();
    return;
  }
  if (s_stopping) return;
  if (s_page == UHFVIEW_PAGE_CLEAR) {
    if (key == TOS_KEY_OK) {
      s_error = s_api->uhf->clear();
      if (s_error == ESP_OK) { s_status->stored_tags = 0; s_status->total_reads = 0; s_status->dropped_tags = 0; s_selected = 0; s_page = UHFVIEW_PAGE_LIST; notice("List cleared"); }
      else { s_page = UHFVIEW_PAGE_LIST; notice("Could not clear list"); }
    }
    return;
  }
  if (s_page == UHFVIEW_PAGE_USB) { if (key == TOS_KEY_OK || key == TOS_KEY_LEFT) s_page = UHFVIEW_PAGE_MENU; return; }
  if (s_page == UHFVIEW_PAGE_MENU) {
    if (key == TOS_KEY_UP) s_setting = (s_setting + MENU_ROWS - 1U) % MENU_ROWS;
    else if (key == TOS_KEY_DOWN) s_setting = (s_setting + 1U) % MENU_ROWS;
    else if (key == TOS_KEY_OK || key == TOS_KEY_LEFT || key == TOS_KEY_RIGHT) select_setting();
    return;
  }
  if (key == TOS_KEY_UP && tag_count()) s_selected = (s_selected + tag_count() - 1U) % tag_count();
  else if (key == TOS_KEY_DOWN && tag_count()) s_selected = (s_selected + 1U) % tag_count();
  else if (key == TOS_KEY_OK && tag_count()) s_page = s_page == UHFVIEW_PAGE_TAG ? UHFVIEW_PAGE_LIST : UHFVIEW_PAGE_TAG;
  else if (key == TOS_KEY_LEFT) {
    s_page = has_reader_error() ? UHFVIEW_PAGE_USB : UHFVIEW_PAGE_MENU;
    if (has_reader_error()) s_setting = MENU_ROWS - 1U;
  }
  else if (key == TOS_KEY_RIGHT) toggle_pause();
}
static void accept_snapshot(const tos_uhf_snapshot_t *next) {
  if (next->state != s_status->state || next->sequence != s_status->sequence ||
      next->error != s_status->error || next->running != s_status->running ||
      next->paused != s_status->paused || next->connected != s_status->connected) s_dirty = true;
  *s_status = *next;
  s_status->detail[sizeof(s_status->detail) - 1U] = 0;
  for (unsigned i = 0; i < tag_count(); i++) s_status->tags[i].text[ID_BYTES - 1U] = 0;
  if (s_selected >= tag_count()) s_selected = tag_count() ? tag_count() - 1U : 0;
  if (s_stopping && !next->running) { s_opened = false; s_exit = true; }
}
static void save_list(void) {
  s_save_error = s_api->uhf->save(s_save, s_save_path, sizeof(s_save_path));
  s_saved = s_save_error == ESP_OK;
  s_save_requested = false;
  notice(s_saved ? "CSV saved to /sdcard/uhf" : "CSV save failed / check SD");
  s_api->log(s_saved ? TOS_LOG_INFO : TOS_LOG_ERROR, TAG,
             "UHFVIEW save=%ld tags=%lu path=%s\n", (long)s_save_error,
             (unsigned long)s_save->stored_tags, s_saved ? s_save_path : "");
}
static void export_frame(void) {
  s_api->log(TOS_LOG_INFO, TAG, "UHFVIEW FRAME_BEGIN 240 320 RGB565_RLE_HEX\n");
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
  s_api->log(TOS_LOG_INFO, TAG, "UHFVIEW FRAME_END\n");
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
  if (api == NULL || api->abi_major != 1U || api->abi_minor < ABI_MINOR || api->uhf == NULL ||
      api->ui == NULL || api->ui->get_theme == NULL || api->uhf->start == NULL ||
      api->uhf->get == NULL || api->uhf->stop == NULL || api->uhf->pause == NULL ||
      api->uhf->clear == NULL || api->uhf->save == NULL) return 1;
  s_api = api;
  int result = 1;
  bool has_canvas = false, is_registered = false;
  s_frame = api->mem_alloc(FRAME_BYTES); s_previous = api->mem_alloc(FRAME_BYTES);
  s_status = api->mem_alloc(sizeof(*s_status)); s_next = api->mem_alloc(sizeof(*s_next));
  s_save = api->mem_alloc(sizeof(*s_save));
  if (s_frame == NULL || s_previous == NULL || s_status == NULL || s_next == NULL || s_save == NULL) {
    api->log(TOS_LOG_ERROR, TAG, "UI allocation failed\n"); goto cleanup;
  }
  memset(s_status, 0, sizeof(*s_status));
  if (api->ui->get_theme(&s_theme) != ESP_OK) { api->log(TOS_LOG_ERROR, TAG, "Theme unavailable\n"); goto cleanup; }
  int32_t width = 0, height = 0;
  if (api->ui->canvas_begin(&width, &height) != ESP_OK) goto cleanup;
  has_canvas = true;
  if (width != PANEL_WIDTH || height != PANEL_HEIGHT) goto cleanup;
  if (api->console_register("uhfview", "UHFView status | frame", console) != ESP_OK) goto cleanup;
  is_registered = true;
  s_error = api->uhf->start(); s_opened = s_error == ESP_OK;
  if (!s_opened) { s_status->state = TOS_UHF_STATE_ERROR; s_status->error = s_error; text_add(s_status->detail, "USB reader could not start"); }
  while (!s_exit && !api->should_stop() && !api->resource_lost()) {
    tos_ui_event_t event;
    while (api->ui->poll_event(&event)) input(&event);
    if (s_exit || api->should_stop() || api->resource_lost()) break;
    if (s_opened && api->uhf->get(s_next) == ESP_OK) accept_snapshot(s_next);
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
    if (s_save_requested) save_list();
    unsigned commands = __atomic_exchange_n(&s_commands, 0, __ATOMIC_RELAXED);
    if (commands & COMMAND_STATUS) api->log(TOS_LOG_INFO, TAG,
      "UHFVIEW state=%lu error=%ld tags=%lu reads=%lu reports=%lu paused=%u landscape=%u\n",
      (unsigned long)s_status->state, (long)(s_error ? s_error : s_status->error),
      (unsigned long)s_status->stored_tags, (unsigned long)s_status->total_reads,
      (unsigned long)s_status->report_count, s_status->paused, s_landscape);
    if (commands & COMMAND_FRAME) export_frame();
    api->delay_ms(POLL_MS);
  }
  result = 0;
cleanup:
  if (is_registered) api->console_unregister("uhfview");
  if (s_opened) api->uhf->stop();
  if (has_canvas) api->ui->canvas_end();
  if (s_save != NULL) api->mem_free(s_save);
  if (s_next != NULL) api->mem_free(s_next);
  if (s_status != NULL) api->mem_free(s_status);
  if (s_previous != NULL) api->mem_free(s_previous);
  if (s_frame != NULL) api->mem_free(s_frame);
  return result;
}
