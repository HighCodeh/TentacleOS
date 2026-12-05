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
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define UI_SESSIONS 4
#define UI_MAX_OBJS 48
#define UI_SCREEN_W 240
#define UI_SCREEN_H 320
#define CANVAS_STRIP_ROWS 20
#define SPI3_CANVAS_FLUSH_MS 50
#define SCREEN_APP_RUNNING 1
#define SCREEN_NATIVE 2
#define SCREEN_RETURN 3
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 1
#define ESP_ERR_INVALID_ARG 2
#define ESP_ERR_TIMEOUT 3
#define ESP_ERR_NO_MEM 4
#define ESP_ERR_NOT_SUPPORTED 5
#define RES_HANDLE_NONE 0
#define OLD_DISPLAY 11
#define NEW_DISPLAY 12
#define TOS_CAP_UI 0x20
#define MALLOC_CAP_DMA 1
#define MALLOC_CAP_INTERNAL 2
#define NEED(cap) do { if (!s_has_capability) return ESP_ERR_NOT_SUPPORTED; } while (0)

typedef int esp_err_t;
typedef int res_handle_t;
typedef struct { bool is_valid; } lv_obj_t;
typedef struct {
  lv_obj_t *obj;
  uint16_t gen;
  bool used;
} ui_wentry_t;
typedef struct {
  int32_t return_screen;
  void *task;
  lv_obj_t *screen;
  ui_wentry_t w[UI_MAX_OBJS];
  void *evq;
  res_handle_t display;
  bool used;
  bool canvas;
} ui_session_t;

static ui_session_t s_sessions[UI_SESSIONS];
static lv_obj_t s_app_screen, s_other_screen;
static lv_obj_t *s_active_screen;
static uint16_t s_dma[UI_SCREEN_W * CANVAS_STRIP_ROWS];
static uint16_t *s_canvas_strip;
static int s_canvas_strip_rows;
static int s_task, s_queue, s_app_input, s_native_input;
static void *s_input_handler;
static bool s_is_locked, s_can_lock, s_has_capability, s_can_allocate;
static res_handle_t s_valid_display;
static int s_current_screen, s_draw_result;
static unsigned s_locks, s_unlocks, s_draws, s_begins, s_ends, s_waits;
static unsigned s_allocs, s_input_clears, s_switches, s_deletes, s_queue_deletes;
static void (*s_before_lock)(void);
static void *panel_handle = &s_task;

static void *xTaskGetCurrentTaskHandle(void) { return &s_task; }
static bool ui_acquire(void) {
  assert(!s_is_locked);
  s_locks++;
  if (!s_can_lock) return false;
  if (s_before_lock != NULL) { s_before_lock(); s_before_lock = NULL; }
  s_is_locked = true;
  return true;
}
static void ui_release(void) { assert(s_is_locked); s_is_locked = false; s_unlocks++; }
static bool resource_handle_valid(res_handle_t handle) {
  assert(s_is_locked);
  return handle != RES_HANDLE_NONE && handle == s_valid_display;
}
static void resource_release(res_handle_t handle) {
  assert(s_is_locked);
  if (handle == s_valid_display) s_valid_display = RES_HANDLE_NONE;
}
static int ui_current_screen(void) { assert(s_is_locked); return s_current_screen; }
static lv_obj_t *lv_screen_active(void) { assert(s_is_locked); return s_active_screen; }
static bool lv_obj_is_valid(lv_obj_t *screen) { assert(s_is_locked); return screen->is_valid; }
static void ui_input_set_screen_handler(void *handler, void *ctx) {
  assert(s_is_locked && handler == NULL && ctx == NULL);
  s_input_handler = handler;
  s_input_clears++;
}
static void ui_switch_screen(int screen) {
  assert(s_is_locked && screen == SCREEN_RETURN);
  s_current_screen = screen;
  s_active_screen = &s_other_screen;
  s_switches++;
}
static void lv_obj_del_async(lv_obj_t *screen) {
  assert(s_is_locked && screen == &s_app_screen);
  s_deletes++;
}
static void vQueueDelete(void *queue) {
  assert(s_is_locked && queue == &s_queue);
  s_queue_deletes++;
}
static size_t heap_caps_get_largest_free_block(int caps) {
  assert(s_is_locked && caps == (MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
  return sizeof(s_dma);
}
static void *heap_caps_malloc(size_t bytes, int caps) {
  assert(s_is_locked && bytes <= sizeof(s_dma));
  assert(caps == (MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
  s_allocs++;
  return s_can_allocate ? s_dma : NULL;
}
static void lvgl_glue_direct_begin(void) { assert(s_is_locked); s_begins++; }
static void lvgl_glue_direct_end(void) { assert(s_is_locked); s_ends++; }
static void lvgl_glue_wait_flush(int timeout) {
  assert(s_is_locked && timeout == SPI3_CANVAS_FLUSH_MS);
  s_waits++;
}
static esp_err_t esp_lcd_panel_draw_bitmap(void *panel, int32_t x, int32_t y,
                                         int32_t x_end, int32_t y_end, void *pixels) {
  assert(s_is_locked && panel == panel_handle && s_valid_display == OLD_DISPLAY);
  assert(s_current_screen == SCREEN_APP_RUNNING && s_active_screen == &s_app_screen);
  assert(x == 0 && y == 0 && x_end == 2 && y_end == 2);
  const uint16_t *data = pixels;
  assert(data[0] == 0x3412 && data[1] == 0xCDAB && data[2] == 0x00FF && data[3] == 0xFF00);
  s_draws++;
  return s_draw_result;
}

#include "ui_lifetime_production.inc"

static void setup(void) {
  memset(s_sessions, 0, sizeof(s_sessions));
  s_app_screen.is_valid = s_other_screen.is_valid = true;
  s_active_screen = &s_app_screen;
  s_canvas_strip = NULL;
  s_canvas_strip_rows = 0;
  s_input_handler = &s_app_input;
  s_is_locked = false;
  s_can_lock = s_has_capability = s_can_allocate = true;
  s_valid_display = OLD_DISPLAY;
  s_current_screen = SCREEN_APP_RUNNING;
  s_draw_result = ESP_OK;
  s_locks = s_unlocks = s_draws = s_begins = s_ends = s_waits = 0;
  s_allocs = s_input_clears = s_switches = s_deletes = s_queue_deletes = 0;
  s_before_lock = NULL;
  s_sessions[0] = (ui_session_t){
      .return_screen = SCREEN_RETURN, .task = &s_task, .screen = &s_app_screen,
      .evq = &s_queue, .display = OLD_DISPLAY, .used = true, .canvas = true,
  };
  s_sessions[0].w[0] = (ui_wentry_t){.obj = &s_app_screen, .gen = 7, .used = true};
}

static void preempt_native(void) {
  assert(!s_is_locked);
  s_valid_display = NEW_DISPLAY;
  s_current_screen = SCREEN_NATIVE;
  s_active_screen = &s_other_screen;
  s_input_handler = &s_native_input;
}

static void delete_session_while_waiting(void) {
  assert(!s_is_locked);
  s_sessions[0].used = false;
  s_sessions[0].task = NULL;
  preempt_native();
}

static void test_canvas(void) {
  const uint16_t pixels[] = {0x1234, 0xABCD, 0xFF00, 0x00FF};
  setup();
  assert(u_canvas_blit(NULL, 0, 0, 2, 2) == ESP_ERR_INVALID_ARG && s_locks == 0);
  assert(u_canvas_blit(pixels, 239, 0, 2, 2) == ESP_ERR_INVALID_ARG && s_locks == 0);
  assert(u_canvas_blit(pixels, 0, 0, 2, 2) == ESP_OK);
  assert(s_draws == 1 && s_begins == 1 && s_ends == 1 && s_waits == 1);
  assert(s_locks == s_unlocks && !s_is_locked);

  setup();
  s_before_lock = preempt_native;
  assert(u_canvas_blit(pixels, 0, 0, 2, 2) == ESP_ERR_INVALID_STATE);
  assert(s_draws == 0 && s_allocs == 0 && s_begins == 0 && s_locks == s_unlocks);
  assert(s_input_handler == &s_native_input && s_valid_display == NEW_DISPLAY);

  setup();
  s_before_lock = delete_session_while_waiting;
  assert(u_canvas_blit(pixels, 0, 0, 2, 2) == ESP_ERR_INVALID_STATE);
  assert(s_draws == 0 && s_allocs == 0 && s_locks == s_unlocks);

  setup();
  s_active_screen = &s_other_screen;
  assert(u_canvas_blit(pixels, 0, 0, 2, 2) == ESP_ERR_INVALID_STATE && s_draws == 0);
  setup();
  s_valid_display = NEW_DISPLAY;
  assert(u_canvas_blit(pixels, 0, 0, 2, 2) == ESP_ERR_INVALID_STATE && s_draws == 0);
  setup();
  s_can_lock = false;
  assert(u_canvas_blit(pixels, 0, 0, 2, 2) == ESP_ERR_TIMEOUT && s_draws == 0);
  setup();
  s_can_allocate = false;
  assert(u_canvas_blit(pixels, 0, 0, 2, 2) == ESP_ERR_NO_MEM);
  assert(s_draws == 0 && s_begins == 0 && s_locks == s_unlocks);
  setup();
  s_draw_result = ESP_ERR_TIMEOUT;
  assert(u_canvas_blit(pixels, 0, 0, 2, 2) == ESP_ERR_TIMEOUT);
  assert(s_begins == 1 && s_ends == 1 && s_locks == s_unlocks);
}

static void test_teardown(void) {
  setup();
  tos_ui_app_teardown(&s_task);
  assert(s_input_clears == 1 && s_input_handler == NULL && s_switches == 1);
  assert(s_queue_deletes == 1 && !s_sessions[0].used && s_sessions[0].screen == NULL);
  assert(!s_sessions[0].w[0].used && s_sessions[0].w[0].gen == 8);
  assert(s_valid_display == RES_HANDLE_NONE && s_locks == s_unlocks);
  tos_ui_app_teardown(&s_task);
  assert(s_queue_deletes == 1 && s_switches == 1);

  setup();
  s_before_lock = preempt_native;
  tos_ui_app_teardown(&s_task);
  assert(s_input_handler == &s_native_input && s_input_clears == 0 && s_switches == 0);
  assert(s_current_screen == SCREEN_NATIVE && s_active_screen == &s_other_screen);
  assert(s_valid_display == NEW_DISPLAY && s_queue_deletes == 1 && s_deletes == 0);
  assert(s_locks == s_unlocks);

  setup();
  preempt_native();
  s_current_screen = SCREEN_APP_RUNNING;
  tos_ui_app_teardown(&s_task);
  assert(s_input_handler == &s_native_input && s_input_clears == 0 && s_switches == 0);
  assert(s_active_screen == &s_other_screen && s_valid_display == NEW_DISPLAY);

  setup();
  preempt_native();
  s_sessions[0].screen = NULL;
  tos_ui_app_teardown(&s_task);
  assert(s_input_clears == 0 && s_switches == 0 && s_queue_deletes == 1);
}

int main(void) {
  test_canvas();
  test_teardown();
  puts("PASS: canvas lease and foreground checks occur under UI lock; teardown preserves replacement input");
  return 0;
}
