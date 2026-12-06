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

#include "usb_storage_ui.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "lvgl.h"
#include "st7789.h"

#include "assets_manager.h"
#include "sys_prio.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"
#include "ui_chrome.h"
#include "ui_semantic.h"
#include "control_skin_ui.h"
#include "notify_ui.h"
#include "usb_msc.h"

static const char *TAG = "USB_STORAGE_UI";

#define VIEW_W ui_screen_w()
#define VIEW_H ui_screen_h()

#define COL_READY     current_theme.border_accent
#define COL_CONNECTED lv_color_hex(UI_COL_SUCCESS)
#define COL_ERROR     lv_color_hex(UI_COL_DANGER)

#define CARD_MARGIN 6
#define CARD_PAD    8
#define CARD_GAP    6
#define ICON_SIZE   32

#define USB_MSC_TASK_STACK   8192
#define REFRESH_PERIOD_MS    200
#define HOST_EJECT_SETTLE_MS 400

static lv_obj_t *s_screen = NULL;
static lv_obj_t *s_status = NULL;
static lv_obj_t *s_hint = NULL;
static lv_timer_t *s_timer = NULL;
static bool s_exit_requested = false;
static bool s_task_failed = false;
static bool s_confirm_exit = false;
static uint32_t s_host_ejected_at;

static void request_exit(void);

static void enter_task(void *a) {
  (void)a;
  usb_msc_enter();
  vTaskDelete(NULL);
}
static void exit_task(void *a) {
  (void)a;
  usb_msc_exit();
  vTaskDelete(NULL);
}

static void set_texts(const char *status, lv_color_t col, const char *hint) {
  if (s_status) {
    lv_label_set_text(s_status, status);
    lv_obj_set_style_text_color(s_status, col, 0);
  }
  if (s_hint)
    lv_label_set_text(s_hint, hint);
}

static void refresh_cb(lv_timer_t *t) {
  if (lv_screen_active() != s_screen) {
    lv_timer_delete(t);
    s_timer = NULL;
    return;
  }
  if (s_task_failed) {
    set_texts("Not enough memory", COL_ERROR, "Press BACK to retry.");
    return;
  }
  if (!usb_msc_host_ejected())
    s_host_ejected_at = 0;
  switch (usb_msc_get_state()) {
    case USB_MSC_ACTIVE:
      if (usb_msc_host_ejected()) {
        if (s_host_ejected_at == 0)
          s_host_ejected_at = lv_tick_get();
        // Let the USB task complete the host's eject response before muxing away.
        if (!s_exit_requested && lv_tick_elaps(s_host_ejected_at) >= HOST_EJECT_SETTLE_MS)
          request_exit();
      } else if (s_confirm_exit)
        set_texts("Ejected on computer?", COL_READY, "OK: exit USB\nBACK: cancel");
      else if (usb_msc_host_connected())
        set_texts("Connected", COL_CONNECTED, "Eject on computer to finish.\nBACK: manual exit");
      else
        set_texts("Ready", COL_READY, "BACK returns to files.");
      break;
    case USB_MSC_SD_UNAVAILABLE:
      set_texts("USB stopped; SD unavailable",
                COL_ERROR,
                "BACK returns home.\nRestart to retry the SD card.");
      break;
    case USB_MSC_ERROR:
      s_exit_requested = false;
      set_texts("Storage unavailable", COL_ERROR, "Close open files. BACK to return.");
      break;
    case USB_MSC_EXITING:
      set_texts("Ejecting...", current_theme.text_secondary, "Restoring the card.");
      break;
    case USB_MSC_IDLE:
      if (s_exit_requested)
        ui_switch_screen(SCREEN_FILES);
      else
        set_texts("Starting...", current_theme.text_secondary, "Preparing the USB drive.");
      break;
    case USB_MSC_ENTERING:
    default:
      set_texts("Starting...", current_theme.text_secondary, "Preparing the USB drive.");
      break;
  }
}

static void request_exit(void) {
  s_confirm_exit = false;
  s_exit_requested = true;
  set_texts("Ejecting...", current_theme.text_secondary, "Restoring the card.");
  if (xTaskCreatePinnedToCore(exit_task,
                              "usb_msc_x",
                              USB_MSC_TASK_STACK,
                              NULL,
                              SYS_PRIO_SERVICE_HI,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    s_task_failed = true;
    s_exit_requested = false;
    ESP_LOGE(TAG, "Could not create USB exit worker");
  }
}

static void usb_storage_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  if (ev->action != INPUT_ACTION_PRESS)
    return;
  if (ev->button != INPUT_BTN_BACK && !(s_confirm_exit && ev->button == INPUT_BTN_OK))
    return;
  switch (usb_msc_get_state()) {
    case USB_MSC_SD_UNAVAILABLE:
      ui_switch_screen(SCREEN_HOME);
      break;
    case USB_MSC_ERROR:
    case USB_MSC_ACTIVE:
      if (s_exit_requested && !s_task_failed)
        return;
      s_task_failed = false;
      if (ev->button == INPUT_BTN_BACK && usb_msc_host_connected()) {
        s_confirm_exit = !s_confirm_exit;
        return;
      }
      ui_feedback(UI_FB_SELECT);
      request_exit();
      break;
    case USB_MSC_IDLE:
      ui_switch_screen(SCREEN_FILES);
      break;
    default:
      break;
  }
}

static void screen_deleted(lv_event_t *event) {
  if (lv_event_get_target(event) != s_screen)
    return;
  ui_usb_storage_stop();
  s_screen = NULL;
}

void ui_usb_storage_open(void) {
  ui_usb_storage_stop();
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }
  s_exit_requested = false;
  s_task_failed = false;
  s_confirm_exit = false;
  s_host_ejected_at = 0;

  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL)
    goto unavailable;
  lv_obj_add_event_cb(s_screen, screen_deleted, LV_EVENT_DELETE, NULL);
  if (ui_chrome_header(s_screen, "USB STORAGE", "/assets/icons/usb.bin") == NULL ||
      ui_chrome_footer(s_screen, "BACK options") == NULL)
    goto unavailable;

  lv_obj_t *card =
      control_skin_card_create(s_screen,
                               VIEW_W - CARD_MARGIN * 2,
                               VIEW_H - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H - CARD_MARGIN * 2);
  if (card == NULL)
    goto unavailable;
  lv_obj_align(card, LV_ALIGN_TOP_MID, 0, UI_CHROME_HEADER_H + CARD_MARGIN);
  lv_obj_set_style_pad_all(card, CARD_PAD, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(card, CARD_GAP, 0);

  lv_image_dsc_t *ic = assets_get("/assets/icons/usb.bin");
  if (ic != NULL) {
    lv_obj_t *img = lv_image_create(card);
    if (img == NULL)
      goto unavailable;
    lv_image_set_src(img, ic);
    lv_obj_set_size(img, ICON_SIZE, ICON_SIZE);
    lv_image_set_inner_align(img, LV_IMAGE_ALIGN_CONTAIN);
    lv_obj_set_style_image_recolor(img, current_theme.text_main, 0);
    lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
  }

  s_status = lv_label_create(card);
  if (s_status == NULL)
    goto unavailable;
  lv_obj_set_width(s_status, lv_pct(100));
  lv_label_set_long_mode(s_status, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(s_status, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_font(s_status, &lv_font_montserrat_14, 0);
  lv_label_set_text(s_status, "Starting...");
  lv_obj_set_style_text_color(s_status, current_theme.text_secondary, 0);

  s_hint = lv_label_create(card);
  if (s_hint == NULL)
    goto unavailable;
  lv_obj_set_width(s_hint, lv_pct(100));
  lv_label_set_long_mode(s_hint, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(s_hint, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_font(s_hint, &lv_font_montserrat_12, 0);
  lv_label_set_text(s_hint, "Preparing the USB drive.");
  lv_obj_set_style_text_color(s_hint, current_theme.text_secondary, 0);

  ui_input_set_screen_handler(usb_storage_input, NULL);
  s_timer = lv_timer_create(refresh_cb, REFRESH_PERIOD_MS, NULL);
  if (s_timer == NULL)
    goto unavailable;
  ui_screen_load_owned(&s_screen, s_screen);

  if (xTaskCreatePinnedToCore(enter_task,
                              "usb_msc_e",
                              USB_MSC_TASK_STACK,
                              NULL,
                              SYS_PRIO_SERVICE_HI,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    s_task_failed = true;
    ESP_LOGE(TAG, "Could not create USB entry worker");
    notify(NOTIFY_WARNING, "USB storage unavailable");
  }
  return;

unavailable:
  s_task_failed = true;
  ESP_LOGE(TAG, "Cannot allocate USB storage screen");
  notify(NOTIFY_WARNING, "USB storage unavailable");
  set_texts("Screen unavailable", COL_ERROR, "BACK returns to files.");
  if (s_screen == NULL) {
    ui_switch_screen(SCREEN_FILES);
    return;
  }
  ui_input_set_screen_handler(usb_storage_input, NULL);
  ui_screen_load_owned(&s_screen, s_screen);
}

void ui_usb_storage_stop(void) {
  if (s_timer != NULL) {
    lv_timer_delete(s_timer);
    s_timer = NULL;
  }
  s_status = NULL;
  s_hint = NULL;
  if (usb_msc_get_state() == USB_MSC_ACTIVE)
    ESP_LOGW(TAG, "USB storage retains SD ownership");
}
