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
#include "screenview_codec.h"

#include <stdatomic.h>
#include "../nrfview/font.h"

#define PANEL_WIDTH 240
#define PANEL_HEIGHT 320
#define VIEW_WIDTH 320
#define VIEW_HEIGHT 240
#define IMAGE_TOP 24
#define IMAGE_HEIGHT 192
#define FOOTER_TOP 216
#define CANVAS_PIXELS (PANEL_WIDTH * PANEL_HEIGHT)
#define APP_DELAY_MS 20U
#define THEME_INTERVAL_TICKS 50U
#define CANVAS_REFRESH_TICKS 50U
#define PAN_STEP 125
#define PAN_LIMIT 1000
#define ZOOM_COUNT 3U
#define MENU_COUNT 3U
#define FONT_SMALL 12U
#define ASCII_FIRST 32U
#define ASCII_LAST 126U
#define MAX_UI_FAILURES 5U
#define APP_ERROR -1
#define REQUIRED_ABI_MAJOR 1U
#define REQUIRED_ABI_MINOR 30U

typedef uint8_t (*screenview_handler_cb_t)(uint16_t, const uint8_t *, uint16_t,
                                          uint8_t *, uint16_t, uint16_t *);
struct host_link_handler {
  uint8_t category, op_min, op_max;
  uint16_t out_cap;
  screenview_handler_cb_t handle;
  const char *name;
};
typedef struct { int32_t x, y, width, height; } screenview_rect_t;

static const char *TAG = "ScreenView";
static const tos_api_t *s_api;
static screenview_receiver_t s_receiver;
static atomic_uint s_lock;
static tos_ui_theme_t s_theme;
static uint16_t *s_canvas;
static uint8_t *s_snapshot;
static uint32_t s_snapshot_id, s_seen_activity, s_idle_ticks, s_ticks, s_ink;
static uint16_t s_snapshot_width, s_snapshot_height;
static uint8_t s_menu_row, s_ui_failures;
static bool s_is_menu, s_is_dirty, s_is_exit, s_is_stale, s_is_closing;
static bool s_is_paused;
static uint8_t s_zoom;
static int16_t s_pan_x, s_pan_y;

void *memcpy(void *destination, const void *source, size_t count) {
  volatile uint8_t *out = destination;
  const volatile uint8_t *in = source;
  for (size_t i = 0; i < count; i++) out[i] = in[i];
  return destination;
}
void *memset(void *destination, int value, size_t count) {
  volatile uint8_t *out = destination;
  for (size_t i = 0; i < count; i++) out[i] = (uint8_t)value;
  return destination;
}
static bool try_lock(void) {
  return atomic_exchange_explicit(&s_lock, 1, memory_order_acquire) == 0;
}
static void unlock(void) { atomic_store_explicit(&s_lock, 0, memory_order_release); }
static uint16_t rgb565(uint32_t color) {
  return (uint16_t)(((color >> 8) & 0xF800U) | ((color >> 5) & 0x7E0U) | ((color >> 3) & 0x1FU));
}
static uint16_t rgb332(uint8_t color) {
  uint16_t red = color >> 5, green = (color >> 2) & 7U, blue = color & 3U;
  red = (red << 2) | (red >> 1);
  green = (green << 3) | green;
  blue = (blue << 3) | (blue << 1) | (blue >> 1);
  return (uint16_t)((red << 11) | (green << 5) | blue);
}
static uint32_t unpack(uint16_t color) {
  return (((color >> 11) * 255U / 31U) << 16) |
         ((((color >> 5) & 63U) * 255U / 63U) << 8) | ((color & 31U) * 255U / 31U);
}
static uint32_t blend(uint32_t first, uint32_t last, unsigned weight) {
  unsigned red = (((first >> 16) & 255U) * (255U - weight) + ((last >> 16) & 255U) * weight) / 255U;
  unsigned green = (((first >> 8) & 255U) * (255U - weight) + ((last >> 8) & 255U) * weight) / 255U;
  unsigned blue = ((first & 255U) * (255U - weight) + (last & 255U) * weight) / 255U;
  return (red << 16) | (green << 8) | blue;
}
static size_t index_at(int32_t x, int32_t y) {
  return (size_t)x * PANEL_WIDTH + PANEL_WIDTH - 1U - (size_t)y;
}
static void pixel(int32_t x, int32_t y, uint32_t color) {
  if (x >= 0 && x < VIEW_WIDTH && y >= 0 && y < VIEW_HEIGHT)
    s_canvas[index_at(x, y)] = rgb565(color);
}
static void box(screenview_rect_t rect, uint32_t color, int32_t radius) {
  if (rect.width <= 0 || rect.height <= 0) return;
  if (radius > rect.width / 2) radius = rect.width / 2;
  if (radius > rect.height / 2) radius = rect.height / 2;
  for (int32_t y = 0; y < rect.height; y++) {
    for (int32_t x = 0; x < rect.width; x++) {
      int32_t dx = x < radius ? radius - x - 1 :
                   x >= rect.width - radius ? x - (rect.width - radius) : 0;
      int32_t dy = y < radius ? radius - y - 1 :
                   y >= rect.height - radius ? y - (rect.height - radius) : 0;
      if (dx * dx + dy * dy <= radius * radius) pixel(rect.x + x, rect.y + y, color);
    }
  }
}
static int32_t text_width(unsigned size, const char *text) {
  const glyph_t *font = size == FONT_SMALL ? FONT_12 : FONT_15;
  int32_t width = 0;
  while (*text) {
    uint8_t character = (uint8_t)*text++;
    if (character >= ASCII_FIRST && character <= ASCII_LAST) width += font[character - ASCII_FIRST].advance;
  }
  return width;
}
static void label(int32_t x, int32_t y, unsigned size, const char *text) {
  const glyph_t *font = size == FONT_SMALL ? FONT_12 : FONT_15;
  const uint8_t *data = size == FONT_SMALL ? FONT_12_DATA : FONT_15_DATA;
  while (*text) {
    uint8_t character = (uint8_t)*text++;
    if (character < ASCII_FIRST || character > ASCII_LAST) character = '?';
    const glyph_t *glyph = &font[character - ASCII_FIRST];
    for (uint32_t row = 0; row < glyph->h; row++) {
      for (uint32_t column = 0; column < glyph->w; column++) {
        int32_t px = x + glyph->x + (int32_t)column, py = y + glyph->y + (int32_t)row;
        unsigned alpha = data[glyph->offset + row * glyph->w + column];
        if (alpha && px >= 0 && px < VIEW_WIDTH && py >= 0 && py < VIEW_HEIGHT)
          pixel(px, py, blend(unpack(s_canvas[index_at(px, py)]), s_ink, alpha));
      }
    }
    x += glyph->advance;
  }
}
static void center(int32_t y, unsigned size, const char *text) {
  label((VIEW_WIDTH - text_width(size, text)) / 2, y, size, text);
}
static void keycap(int32_t x, const char *key, const char *action) {
  int32_t width = text_width(FONT_SMALL, key) + 10;
  box((screenview_rect_t){x, FOOTER_TOP + 4, width, 16}, s_theme.selection, 4);
  s_ink = s_theme.accent;
  label(x + 5, FOOTER_TOP + 4, FONT_SMALL, key);
  s_ink = s_theme.muted;
  label(x + width + 5, FOOTER_TOP + 4, FONT_SMALL, action);
}
static void waiting(void) {
  box((screenview_rect_t){114, 55, 92, 63}, s_theme.border, 8);
  box((screenview_rect_t){117, 58, 86, 57}, s_theme.selection, 6);
  box((screenview_rect_t){157, 118, 6, 12}, s_theme.border, 0);
  box((screenview_rect_t){144, 130, 32, 3}, s_theme.border, 1);
  s_ink = s_theme.accent;
  center(77, 15, "BLE");
  s_ink = s_theme.text;
  center(144, 15, "Your Mac, here");
  s_ink = s_theme.muted;
  center(168, FONT_SMALL, "Connect with ScreenView on your Mac");
  center(185, FONT_SMALL, "One window. Direct to High Boy.");
}
static void draw_menu(void) {
  for (int32_t y = IMAGE_TOP; y < FOOTER_TOP; y++)
    for (int32_t x = 0; x < VIEW_WIDTH; x++)
      pixel(x, y, blend(unpack(s_canvas[index_at(x, y)]), s_theme.background, 170U));
  box((screenview_rect_t){68, 49, 184, 142}, s_theme.border, 12);
  box((screenview_rect_t){69, 50, 182, 140}, s_theme.background, 11);
  s_ink = s_theme.muted;
  label(83, 60, FONT_SMALL, "VIEW");
  const char *rows[MENU_COUNT] = {s_is_paused ? "Resume" : "Pause",
                                 s_zoom == 0 ? "Zoom                 1x" :
                                 s_zoom == 1 ? "Zoom                 2x" : "Zoom                 4x",
                                 "Fit / reset"};
  for (uint8_t row = 0; row < MENU_COUNT; row++) {
    int32_t y = 83 + row * 32;
    if (row == s_menu_row)
      box((screenview_rect_t){77, y - 3, 166, 29}, s_theme.selection, 6);
    s_ink = row == s_menu_row ? s_theme.accent : s_theme.text;
    label(88, y, 15, rows[row]);
  }
}
static void render(void) {
  uint16_t background = rgb565(s_theme.background);
  for (size_t i = 0; i < CANVAS_PIXELS; i++) s_canvas[i] = background;
  if (s_snapshot_id != 0) {
    for (int32_t y = 0; y < IMAGE_HEIGHT; y++) {
      size_t source_y = (size_t)y * s_snapshot_height / IMAGE_HEIGHT;
      for (int32_t x = 0; x < VIEW_WIDTH; x++) {
        size_t source_x = (size_t)x * s_snapshot_width / VIEW_WIDTH;
        s_canvas[index_at(x, IMAGE_TOP + y)] = rgb332(s_snapshot[source_y * s_snapshot_width + source_x]);
      }
    }
  } else waiting();
  box((screenview_rect_t){0, 0, VIEW_WIDTH, IMAGE_TOP}, s_theme.background, 0);
  box((screenview_rect_t){0, IMAGE_TOP - 1, VIEW_WIDTH, 1}, s_theme.border, 0);
  box((screenview_rect_t){0, FOOTER_TOP, VIEW_WIDTH, VIEW_HEIGHT - FOOTER_TOP}, s_theme.background, 0);
  box((screenview_rect_t){0, FOOTER_TOP, VIEW_WIDTH, 1}, s_theme.border, 0);
  s_ink = s_theme.text;
  label(9, 3, 15, "ScreenView");
  const char *status = s_is_paused ? (s_is_stale ? "PAUSED / WAIT" : "PAUSED") :
                       s_is_stale ? (s_snapshot_id ? "STALE" : "WAIT") :
                       s_snapshot_id ? "LIVE" : "WAIT";
  int32_t status_x = VIEW_WIDTH - text_width(FONT_SMALL, status) - 10;
  s_ink = s_is_stale ? s_theme.muted : s_theme.accent;
  label(status_x, 5, FONT_SMALL, status);
  box((screenview_rect_t){status_x - 12, 9, 5, 5}, s_ink, 2);
  keycap(8, "BACK", s_is_menu ? "Close" : "Exit");
  keycap(116, "OK", s_is_menu ? "Select" : "Menu");
  s_ink = s_theme.muted;
  const char *zoom = s_zoom == 0 ? "Fit" : s_zoom == 1 ? "2x  + Pan" : "4x  + Pan";
  label(VIEW_WIDTH - text_width(FONT_SMALL, zoom) - 9, FOOTER_TOP + 4, FONT_SMALL, zoom);
  if (s_is_menu) draw_menu();
}
static uint8_t receive(uint16_t command, const uint8_t *payload, uint16_t length,
                       uint8_t *out, uint16_t capacity, uint16_t *out_length) {
  if (out_length == NULL) return SCREENVIEW_INVALID_ARG;
  *out_length = 0;
  if ((command >> 8) != SCREENVIEW_CATEGORY || capacity < SCREENVIEW_REPLY_BYTES || out == NULL)
    return SCREENVIEW_INVALID_ARG;
  if (!try_lock()) return SCREENVIEW_BUSY;
  uint8_t status = s_is_closing ? SCREENVIEW_BUSY :
                   screenview_receive(&s_receiver, (uint8_t)command, payload, length, out);
  if (status == SCREENVIEW_OK) *out_length = SCREENVIEW_REPLY_BYTES;
  unlock();
  return status;
}
static void changed_controls(void) {
  s_receiver.revision++;
  s_receiver.assembling_id = 0;
  s_is_dirty = true;
}
static int16_t clamp_pan(int32_t value) {
  if (value > PAN_LIMIT) return PAN_LIMIT;
  if (value < -PAN_LIMIT) return -PAN_LIMIT;
  return (int16_t)value;
}
static void key(tos_ui_key_t input) {
  if (input == TOS_KEY_BACK) {
    if (s_is_menu) { s_is_menu = false; s_is_dirty = true; }
    else s_is_exit = true;
    return;
  }
  if (input == TOS_KEY_OK && !s_is_menu) {
    s_is_menu = true;
    s_menu_row = 0;
    s_is_dirty = true;
    return;
  }
  if (s_is_menu) {
    if (input == TOS_KEY_UP || input == TOS_KEY_DOWN) {
      s_menu_row = (uint8_t)((s_menu_row + (input == TOS_KEY_UP ? MENU_COUNT - 1 : 1)) % MENU_COUNT);
      s_is_dirty = true;
    } else if (input == TOS_KEY_OK || (s_menu_row == 1 &&
               (input == TOS_KEY_LEFT || input == TOS_KEY_RIGHT))) {
      if (s_menu_row == 0) s_receiver.is_paused = !s_receiver.is_paused;
      else if (s_menu_row == 1) {
        s_receiver.zoom_index = (uint8_t)((s_receiver.zoom_index +
            (input == TOS_KEY_LEFT ? ZOOM_COUNT - 1 : 1)) % ZOOM_COUNT);
        if (s_receiver.zoom_index == 0) s_receiver.pan_x = s_receiver.pan_y = 0;
      } else {
        s_receiver.zoom_index = 0;
        s_receiver.pan_x = s_receiver.pan_y = 0;
      }
      changed_controls();
      if (s_menu_row != 1) s_is_menu = false;
    }
    return;
  }
  if (s_receiver.zoom_index == 0) return;
  int16_t old_x = s_receiver.pan_x, old_y = s_receiver.pan_y;
  if (input == TOS_KEY_LEFT) s_receiver.pan_x = clamp_pan(old_x - PAN_STEP);
  if (input == TOS_KEY_RIGHT) s_receiver.pan_x = clamp_pan(old_x + PAN_STEP);
  if (input == TOS_KEY_UP) s_receiver.pan_y = clamp_pan(old_y - PAN_STEP);
  if (input == TOS_KEY_DOWN) s_receiver.pan_y = clamp_pan(old_y + PAN_STEP);
  if (old_x != s_receiver.pan_x || old_y != s_receiver.pan_y) changed_controls();
}
static void snapshot(void) {
  if (s_receiver.activity != s_seen_activity) {
    s_seen_activity = s_receiver.activity;
    s_idle_ticks = 0;
  } else if (s_idle_ticks < SCREENVIEW_FRAME_EXPIRY_TICKS) s_idle_ticks++;
  bool is_stale = s_idle_ticks >= SCREENVIEW_FRAME_EXPIRY_TICKS;
  if (is_stale) s_receiver.assembling_id = 0;
  if (is_stale != s_is_stale || s_receiver.is_paused != s_is_paused ||
      s_receiver.zoom_index != s_zoom || s_receiver.pan_x != s_pan_x || s_receiver.pan_y != s_pan_y)
    s_is_dirty = true;
  s_is_stale = is_stale;
  s_is_paused = s_receiver.is_paused;
  s_zoom = s_receiver.zoom_index;
  s_pan_x = s_receiver.pan_x;
  s_pan_y = s_receiver.pan_y;
  if (s_receiver.committed_id != s_snapshot_id) {
    s_snapshot_width = s_receiver.width;
    s_snapshot_height = s_receiver.height;
    screenview_copy(s_snapshot, s_receiver.committed, (size_t)s_snapshot_width * s_snapshot_height);
    s_snapshot_id = s_receiver.committed_id;
    s_is_dirty = true;
  }
}

int app_main(const tos_api_t *api, int argc, char **argv) {
  (void)argc;
  (void)argv;
  s_api = api;
  bool has_canvas = false, has_handler = false, can_free = true;
  int result = APP_ERROR;
  int32_t width = 0, height = 0;
  if (api == NULL || api->abi_major != REQUIRED_ABI_MAJOR || api->abi_minor < REQUIRED_ABI_MINOR || api->ui == NULL ||
      api->ui->get_theme == NULL || api->host_link_register == NULL ||
      api->host_link_unregister == NULL) return APP_ERROR;
  screenview_zero(&s_receiver, sizeof(s_receiver));
  atomic_init(&s_lock, 0);
  s_snapshot_id = s_seen_activity = s_ticks = 0;
  s_idle_ticks = SCREENVIEW_FRAME_EXPIRY_TICKS;
  s_is_menu = s_is_exit = s_is_closing = s_is_paused = false;
  s_is_dirty = s_is_stale = true;
  s_zoom = s_menu_row = s_ui_failures = 0;
  s_pan_x = s_pan_y = 0;
  s_receiver.committed = api->mem_alloc(SCREENVIEW_MAX_PIXELS);
  s_receiver.candidate = api->mem_alloc(SCREENVIEW_MAX_PIXELS);
  s_snapshot = api->mem_alloc(SCREENVIEW_MAX_PIXELS);
  s_canvas = api->mem_alloc(CANVAS_PIXELS * sizeof(uint16_t));
  if (s_receiver.committed == NULL || s_receiver.candidate == NULL || s_snapshot == NULL || s_canvas == NULL) {
    api->log(TOS_LOG_ERROR, TAG, "Cannot allocate bounded display buffers");
    goto cleanup;
  }
  if (api->ui->get_theme(&s_theme) != 0 || api->ui->canvas_begin(&width, &height) != 0) {
    api->log(TOS_LOG_ERROR, TAG, "Cannot open display");
    goto cleanup;
  }
  has_canvas = true;
  if (width != PANEL_WIDTH || height != PANEL_HEIGHT) {
    api->log(TOS_LOG_ERROR, TAG, "Unexpected panel dimensions");
    goto cleanup;
  }
  const host_link_handler_t handler = {.category = SCREENVIEW_CATEGORY, .op_min = SCREENVIEW_OP_INFO,
      .op_max = SCREENVIEW_OP_ABORT, .out_cap = SCREENVIEW_REPLY_BYTES,
      .handle = receive, .name = "ScreenView"};
  if (api->host_link_register(&handler) != 0) {
    api->log(TOS_LOG_ERROR, TAG, "Cannot register screen receiver");
    goto cleanup;
  }
  has_handler = true;
  api->log(TOS_LOG_INFO, TAG, "Window viewer ready");
  while (!s_is_exit && !api->should_stop() &&
         (api->resource_lost == NULL || !api->resource_lost())) {
    if (try_lock()) {
      tos_ui_event_t event;
      while (api->ui->poll_event(&event) > 0) {
        if (event.action == TOS_KEY_PRESS || (event.action == TOS_KEY_REPEAT &&
            event.key != TOS_KEY_OK && event.key != TOS_KEY_BACK))
          key((tos_ui_key_t)event.key);
      }
      snapshot();
      unlock();
    }
    if (++s_ticks % THEME_INTERVAL_TICKS == 0) {
      tos_ui_theme_t next;
      if (api->ui->get_theme(&next) == 0) {
        bool is_changed = next.background != s_theme.background || next.text != s_theme.text ||
          next.muted != s_theme.muted || next.accent != s_theme.accent ||
          next.border != s_theme.border || next.selection != s_theme.selection;
        if (is_changed) { s_theme = next; s_is_dirty = true; }
      }
    }
    if (s_ticks % CANVAS_REFRESH_TICKS == 0) s_is_dirty = true;
    if (s_is_dirty && !s_is_exit) {
      render();
      if (api->ui->canvas_blit(s_canvas, 0, 0, PANEL_WIDTH, PANEL_HEIGHT) == 0) {
        s_ui_failures = 0;
        s_is_dirty = false;
        if (try_lock()) { s_receiver.rendered_id = s_snapshot_id; unlock(); }
      } else if (++s_ui_failures >= MAX_UI_FAILURES) {
        api->log(TOS_LOG_ERROR, TAG, "Display unavailable");
        goto cleanup;
      }
    }
    api->delay_ms(APP_DELAY_MS);
  }
  result = 0;
cleanup:
  if (has_handler) {
    while (!try_lock()) api->delay_ms(1);
    s_is_closing = true;
    unlock();
    if (api->host_link_unregister(SCREENVIEW_CATEGORY, SCREENVIEW_OP_INFO) != 0) {
      api->log(TOS_LOG_ERROR, TAG, "Receiver cleanup deferred to app manager");
      can_free = false;
      result = APP_ERROR;
    }
  }
  if (has_canvas) api->ui->canvas_end();
  if (can_free) {
    api->mem_free(s_canvas);
    api->mem_free(s_snapshot);
    api->mem_free(s_receiver.candidate);
    api->mem_free(s_receiver.committed);
    s_canvas = NULL;
    s_snapshot = NULL;
    s_receiver.candidate = s_receiver.committed = NULL;
  }
  return result;
}
