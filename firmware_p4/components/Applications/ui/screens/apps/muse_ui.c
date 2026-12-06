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

/* Native LVGL interface, official upstream renderer (not recreated artwork).
 * Every connected/listening/reply state comes from the actual service. Idle
 * blinking is only a local animation. Checked SDK currently returns TEXT,
 * not spoken audio; SPEAKING is deliberately never displayed or simulated. */
#include "muse_ui.h"
#include "ui_scroll.h"
#include "ui_chrome.h"
#include "ui_metrics.h"
#include "ui_theme.h"
#include "control_skin_ui.h"
#include "msgbox_ui.h"
#include "notify_ui.h"
#include "esp_log.h"
#include "hb_muse_p4_service.h"
#include "hb_muse_app.h"
#include "muse_pixel.h"
#include "esp_heap_caps.h"
#include "lvgl.h"
#include "misc/cache/instance/lv_image_cache.h"
#include "power_policy.h"
#include "ui_manager.h"
#include <stdio.h>
#include <string.h>

#define AVATAR_PIXELS    64
#define AVATAR_MAX_H     200
#define REPLY_AVATAR_H   48
#define CONTENT_MARGIN   8
#define STATUS_BOTTOM    88
#define DETAIL_BOTTOM    68
#define AVATAR_BOTTOM    94
#define LABEL_LINE_H     16
#define RENDER_PERIOD_MS 80

static const char *TAG = "MUSE_UI";

static lv_obj_t *s_screen, *s_avatar, *s_status, *s_detail, *s_footer;
static lv_obj_t *s_reply_box, *s_reply;
static lv_timer_t *s_timer;
static uint16_t *s_pixels;
static lv_image_dsc_t s_image;
static uint32_t s_generation, s_mode_since;
static bool s_running, s_is_confirm_open, s_reply_shown;
static hb_muse_p4_operation_t s_confirm_operation, s_operation;
static muse_mode_t s_mode;
static hb_muse_p4_view_t s_view;
static char s_reply_copy[1024];

static void place_avatar(bool reply) {
  if (s_avatar == NULL)
    return;
  int size = ui_screen_h() - UI_CHROME_HEADER_H - AVATAR_BOTTOM;
  int width = ui_screen_w() - CONTENT_MARGIN * 2;
  if (size > width)
    size = width;
  if (size > AVATAR_MAX_H)
    size = AVATAR_MAX_H;
  if (reply)
    size = REPLY_AVATAR_H;
  lv_image_set_scale(s_avatar, (uint32_t)size * LV_SCALE_NONE / AVATAR_PIXELS);
  lv_obj_align(s_avatar, LV_ALIGN_TOP_MID, 0, UI_CHROME_HEADER_H);
}
static lv_obj_t *label(lv_obj_t *parent, int y, const char *text, lv_color_t color) {
  lv_obj_t *obj = lv_label_create(parent);
  if (!obj)
    return NULL;
  lv_obj_set_width(obj, lv_display_get_horizontal_resolution(NULL) - 20);
  lv_label_set_long_mode(obj, LV_LABEL_LONG_WRAP);
  lv_label_set_text(obj, text);
  lv_obj_set_style_text_font(obj, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(obj, color, 0);
  lv_obj_set_style_text_align(obj, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(obj, LV_ALIGN_TOP_MID, 0, y);
  return obj;
}
static void render(void) {
  if (!s_pixels || !s_avatar)
    return;
  muse_mode_t mode = s_view.error ? MUSE_MODE_ERROR
                     : s_view.mic ? MUSE_MODE_LISTENING
                     : (s_view.phase == HB_MUSE_APP_WAITING || s_view.phase == HB_MUSE_APP_SENDING)
                         ? MUSE_MODE_THINKING
                         : MUSE_MODE_IDLE;
  if (mode != s_mode) {
    s_mode = mode;
    s_mode_since = lv_tick_get();
  }
  muse_pose_t pose = {.mode = mode,
                      .t = (float)lv_tick_get() / 1000,
                      .mode_t = (float)lv_tick_elaps(s_mode_since) / 1000,
                      .level = s_view.mic ? (float)s_view.level / 100 : 0,
                      .happy = 0};
  muse_pixel_render(&pose);
  muse_pixel_set_size(64);
  muse_pixel_scale(s_pixels, 64, 0, 63, 0, 63);
  lv_image_cache_drop(&s_image);
  lv_obj_invalidate(s_avatar);
}
static void tick(lv_timer_t *timer) {
  if (!s_running || timer != s_timer ||
      (uint32_t)(uintptr_t)lv_timer_get_user_data(timer) != s_generation)
    return;
  hb_muse_p4_view(&s_view);
  if (s_status)
    lv_label_set_text(s_status, s_view.status[0] ? s_view.status : "Offline");
  if (s_detail)
    lv_label_set_text(s_detail,
                      s_view.detail[0] ? s_view.detail : "Local animation / microphone off");
  bool reply = s_view.reply[0] != 0;
  if (reply != s_reply_shown) {
    s_reply_shown = reply;
    if (s_reply_box) {
      if (reply)
        lv_obj_remove_flag(s_reply_box, LV_OBJ_FLAG_HIDDEN);
      else
        lv_obj_add_flag(s_reply_box, LV_OBJ_FLAG_HIDDEN);
    }
    place_avatar(reply);
  }
  if (s_reply && strcmp(s_reply_copy, s_view.reply)) {
    memcpy(s_reply_copy, s_view.reply, sizeof s_reply_copy);
    s_reply_copy[sizeof s_reply_copy - 1] = 0;
    lv_label_set_text(s_reply, s_reply_copy);
    lv_obj_scroll_to_y(s_reply_box, 0, LV_ANIM_OFF);
  }
  if (s_footer)
    ui_chrome_footer_set_text(
        s_footer,
        s_view.confirming ? "OK: press, release, press to approve"
        : s_view.active   ? (s_operation != HB_MUSE_P4_CHAT ? "Setup only / mic off / BACK: cancel"
                             : s_view.phase == HB_MUSE_APP_WAITING ? "Waiting / microphone off"
                             : s_view.phase == HB_MUSE_APP_SENDING ? "Sending / microphone off"
                             : s_view.ready                        ? "Hold OK to talk / BACK to stop"
                                                                   : "Connecting / microphone off")
                          : "RIGHT: connect / LEFT: setup");
  render();
}
void ui_muse_stop(void) {
  s_running = false;
  if (s_is_confirm_open) {
    s_is_confirm_open = false;
    msgbox_close();
  }
  hb_muse_p4_stop();
  if (s_screen)
    power_policy_set_display_hold(s_screen, false);
  if (s_timer) {
    lv_timer_delete(s_timer);
    s_timer = NULL;
  }
}
static void deleted(lv_event_t *event) {
  if (lv_event_get_target(event) != s_screen ||
      (uint32_t)(uintptr_t)lv_event_get_user_data(event) != s_generation)
    return;
  ui_muse_stop();
  if (s_pixels) {
    lv_image_cache_drop(&s_image);
    heap_caps_free(s_pixels);
    s_pixels = NULL;
  }
  s_screen = s_avatar = s_status = s_detail = s_footer = s_reply_box = s_reply = NULL;
}
static void confirmed(bool approved) {
  s_is_confirm_open = false;
  if (!approved || !s_running || s_timer == NULL)
    return;
  s_operation = s_confirm_operation;
  if (hb_muse_p4_start(s_operation) != ESP_OK)
    lv_label_set_text_static(s_detail, "Could not start / previous task may be stopping");
}

static void confirm(hb_muse_p4_operation_t operation) {
  if (s_is_confirm_open || hb_muse_p4_is_active() || s_timer == NULL)
    return;
  s_confirm_operation = operation;
  const char *message =
      operation == HB_MUSE_P4_CHAT
          ? "Connect to Muse? Uses your paired account. Voice notes go to the service. "
            "Hold OK to record; release to send. Text replies, no speaker output. "
            "Session limit: 2 minutes."
      : operation == HB_MUSE_P4_SETUP
          ? "Pair with Muse app? Enables nearby Bluetooth pairing for at most 2 minutes. "
            "Confirm the real phone request on this device. No microphone or cloud chat is started."
          : "Load SDK token from Mac? Opens a local C5 USB input window. Use the reviewed Mac "
            "loader. The token stays on C5, never P4. Do not paste it into chat. No microphone "
            "or cloud chat.";
  msgbox_open_ex(LV_SYMBOL_WARNING, message, "Continue", "Cancel", confirmed, false);
  s_is_confirm_open = msgbox_is_open();
}
static void input(const input_event_t *event, void *ctx) {
  if (!s_running || (uint32_t)(uintptr_t)ctx != s_generation)
    return;
  bool press = event->action == INPUT_ACTION_PRESS;
  if (event->button == INPUT_BTN_OK && event->action == INPUT_ACTION_RELEASE)
    hb_muse_p4_key(false);
  if (press && event->button == INPUT_BTN_BACK) {
    hb_muse_p4_stop();
    ui_switch_screen(SCREEN_GAMES_MENU);
    return;
  }
  if (s_timer == NULL)
    return;
  if (event->button == INPUT_BTN_OK && press) {
    hb_muse_p4_key(true);
    return;
  }
  if (s_reply_shown && press &&
      (event->button == INPUT_BTN_UP || event->button == INPUT_BTN_DOWN)) {
    ui_scroll_move(s_reply_box, event->button == INPUT_BTN_UP ? -UI_SCROLL_STEP : UI_SCROLL_STEP);
    return;
  }
  if (!hb_muse_p4_is_active() && press) {
    if (event->button == INPUT_BTN_LEFT)
      confirm(HB_MUSE_P4_SETUP);
    if (event->button == INPUT_BTN_RIGHT)
      confirm(HB_MUSE_P4_CHAT);
    if (event->button == INPUT_BTN_DOWN)
      confirm(HB_MUSE_P4_TOKEN);
  }
}
void ui_muse_open(void) {
  lv_obj_t *next = ui_chrome_screen_create();
  if (!next)
    return;
  ui_muse_stop();
  lv_obj_t *old = s_screen;
  if (old && lv_obj_is_valid(old)) { /* detach old image before releasing its owned buffer */
    if (s_avatar)
      lv_image_set_src(s_avatar, NULL);
    if (s_pixels) {
      lv_image_cache_drop(&s_image);
      heap_caps_free(s_pixels);
      s_pixels = NULL;
    }
  }
  ++s_generation;
  s_screen = next;
  s_avatar = s_status = s_detail = s_footer = s_reply_box = s_reply = NULL;
  s_is_confirm_open = false;
  s_reply_copy[0] = 0;
  s_reply_shown = false;
  memset(&s_view, 0, sizeof s_view);
  s_mode = MUSE_MODE_IDLE;
  s_mode_since = lv_tick_get();
  lv_obj_remove_style_all(next);
  lv_obj_set_style_bg_color(next, current_theme.screen_base, 0);
  lv_obj_set_style_bg_opa(next, LV_OPA_COVER, 0);
  lv_obj_remove_flag(next, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(next, deleted, LV_EVENT_DELETE, (void *)(uintptr_t)s_generation);
  int h = ui_screen_h(), w = ui_screen_w();
  if (ui_chrome_header(next, "MUSE", NULL) == NULL)
    goto unavailable;
  s_pixels = heap_caps_calloc(64 * 64, sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  s_avatar = NULL;
  if (s_pixels) {
    memset(&s_image, 0, sizeof s_image);
    s_image.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_image.header.cf = LV_COLOR_FORMAT_RGB565;
    s_image.header.w = 64;
    s_image.header.h = 64;
    s_image.header.stride = 128;
    s_image.data_size = 8192;
    s_image.data = (uint8_t *)s_pixels;
    s_avatar = lv_image_create(next);
    if (s_avatar == NULL)
      goto unavailable;
    lv_image_set_src(s_avatar, &s_image);
    lv_image_set_antialias(s_avatar, false);
    place_avatar(false);
  }
  int reply_top = UI_CHROME_HEADER_H + REPLY_AVATAR_H + CONTENT_MARGIN;
  s_reply_box =
      control_skin_card_create(next, w - CONTENT_MARGIN * 2, h - AVATAR_BOTTOM - reply_top);
  if (s_reply_box == NULL)
    goto unavailable;

  lv_obj_align(s_reply_box, LV_ALIGN_TOP_MID, 0, reply_top);
  lv_obj_set_style_bg_color(s_reply_box, current_theme.bg_primary, 0);
  lv_obj_set_style_bg_opa(s_reply_box, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(s_reply_box, 10, 0);
  lv_obj_set_style_border_width(s_reply_box, 0, 0);
  lv_obj_set_style_pad_all(s_reply_box, 8, 0);
  ui_scroll_vertical(s_reply_box);
  s_reply = lv_label_create(s_reply_box);
  if (s_reply == NULL)
    goto unavailable;
  lv_obj_set_width(s_reply, LV_PCT(100));
  lv_label_set_long_mode(s_reply, LV_LABEL_LONG_WRAP);
  lv_label_set_text_static(s_reply, "");
  lv_obj_set_style_text_color(s_reply, current_theme.text_main, 0);
  lv_obj_set_style_text_font(s_reply, &lv_font_montserrat_12, 0);
  lv_obj_add_flag(s_reply_box, LV_OBJ_FLAG_HIDDEN);
  s_status = label(next, h - STATUS_BOTTOM, "Offline", current_theme.text_main);
  s_detail = label(next,
                   h - DETAIL_BOTTOM,
                   s_pixels ? "Local animation / microphone off" : "Avatar memory unavailable",
                   current_theme.text_secondary);
  s_footer = ui_chrome_footer(next, "RIGHT connect  LEFT setup  BACK exit");
  if (s_status == NULL || s_detail == NULL || s_footer == NULL)
    goto unavailable;
  if (s_pixels == NULL)
    goto unavailable;
  lv_obj_set_height(s_status, LABEL_LINE_H);
  lv_label_set_long_mode(s_status, LV_LABEL_LONG_DOT);
  lv_obj_set_height(s_detail, DETAIL_BOTTOM - UI_CHROME_FOOTER_H - CONTENT_MARGIN);
  s_timer = lv_timer_create(tick, RENDER_PERIOD_MS, (void *)(uintptr_t)s_generation);
  if (s_timer == NULL)
    goto unavailable;
  s_running = true;
  power_policy_set_display_hold(next, true);
  ui_input_set_screen_handler(input, (void *)(uintptr_t)s_generation);
  ui_screen_load(next);
  if (old && old != next && lv_obj_is_valid(old))
    lv_obj_delete(old);
  render();
  return;

unavailable:
  ESP_LOGE(TAG, "Cannot allocate Muse screen");
  notify(NOTIFY_WARNING, "Muse unavailable");
  ui_muse_stop();
  if (s_detail != NULL)
    lv_label_set_text_static(s_detail, "Muse unavailable. BACK to exit");
  s_running = true;
  ui_input_set_screen_handler(input, (void *)(uintptr_t)s_generation);
  ui_screen_load(next);
  if (old != NULL && old != next && lv_obj_is_valid(old))
    lv_obj_delete(old);
}
