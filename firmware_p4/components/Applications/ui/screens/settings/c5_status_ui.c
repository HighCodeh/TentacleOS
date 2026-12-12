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

#include "c5_status_ui.h"
#include "ui_scroll.h"

#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "st7789.h"
#include "sys_prio.h"

#include "c5_console_ui.h"
#include "c5_flasher.h"
#include "msgbox_ui.h"
#include "notify_ui.h"
#include "ota_version.h"
#include "spi_bridge.h"
#include "spi_protocol.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_semantic.h"
#include "ui_theme.h"
#include "ui_list.h"
#include "esp_attr.h"
#include "menu_component_ui.h"

static const char *TAG = "C5_STATUS_UI";

#define MX           8
#define CONTENT_W    (ui_screen_w() - 2 * MX)
#define INFO_Y       50
#define INFO_H       98
#define INFO_ROW_GAP 26
#define ACT_Y        158
#define ROW_H        36
#define ROW_GAP      6
#define ROW_STEP     (ROW_H + ROW_GAP)

#define HDR_ICON  "/assets/icons/developer_board.bin"
#define HDR_TITLE "C5 STATUS"

#define C5_VER_TIMEOUT_MS 500
#define C5_VER_BUF_LEN    24

#define C5_OP_TASK_STACK      4096
#define C5_COMPLETION_POLL_MS 100U

#define C5_REBOOT_LABEL    LV_SYMBOL_REFRESH "  Rebooting C5..."
#define C5_RELINK_ATTEMPTS 10
#define C5_RELINK_DELAY_MS 500

enum {
  ACT_CONSOLE = 0,
  ACT_SYNC,
  ACT_REBOOT,
  ACT_DOWNLOAD,
  ACT_COUNT,
};

typedef struct {
  const char *sym;
  const char *name;
} action_def_t;

static const action_def_t ACTIONS[ACT_COUNT] = {
    {LV_SYMBOL_LIST, "C5 Console"},
    {LV_SYMBOL_REFRESH, "Sync Link"},
    {LV_SYMBOL_REFRESH, "Reboot C5"},
    {LV_SYMBOL_DOWNLOAD, "ROM Bootloader"},
};

static lv_obj_t *s_screen = NULL;
static EXT_RAM_BSS_ATTR menu_component_t s_actions;
static lv_obj_t *s_act_row[ACT_COUNT];

static int s_sel = 0;
static bool s_is_busy = false;
static int s_pending = -1;
static lv_timer_t *s_completion_timer;
static atomic_bool s_worker_running;
static atomic_bool s_worker_done;
static atomic_bool s_cancel_worker;
static esp_err_t s_worker_result;

static esp_err_t start_operation(int operation);

static lv_obj_t *info_row(lv_obj_t *card, int index, const char *tag_txt, const char *val_txt) {
  lv_obj_t *tag = lv_label_create(card);
  lv_label_set_text(tag, tag_txt);
  lv_obj_set_style_text_font(tag, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(tag, current_theme.text_main, 0);
  lv_obj_align(tag, LV_ALIGN_TOP_LEFT, 0, index * INFO_ROW_GAP);

  lv_obj_t *val = lv_label_create(card);
  lv_label_set_text(val, val_txt);
  lv_obj_set_style_text_font(val, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(val, current_theme.text_secondary, 0);
  lv_obj_align(val, LV_ALIGN_TOP_RIGHT, 0, index * INFO_ROW_GAP);
  return val;
}

static void build_info_card(void) {
  lv_obj_t *card = lv_obj_create(s_screen);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(card, CONTENT_W, INFO_H);
  lv_obj_align(card, LV_ALIGN_TOP_MID, 0, INFO_Y);
  lv_obj_set_style_radius(card, 12, 0);
  lv_obj_set_style_bg_color(card, current_theme.bg_item_top, 0);
  lv_obj_set_style_bg_grad_color(card, current_theme.bg_item_bot, 0);
  lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(card, current_theme.border_accent, 0);
  lv_obj_set_style_border_width(card, 1, 0);
  lv_obj_set_style_pad_hor(card, 14, 0);
  lv_obj_set_style_pad_ver(card, 8, 0);
  lv_obj_set_style_shadow_width(card, 16, 0);
  lv_obj_set_style_shadow_color(card, current_theme.border_accent, 0);
  lv_obj_set_style_shadow_opa(card, LV_OPA_30, 0);

  bool alive = spi_bridge_is_alive();
  char cver[C5_VER_BUF_LEN] = "?";
  if (alive) {
    spi_header_t hdr;
    char ver[C5_VER_BUF_LEN] = {0};
    if (spi_bridge_send_command(
            SPI_ID_SYSTEM_VERSION, NULL, 0, &hdr, (uint8_t *)ver, sizeof(ver), C5_VER_TIMEOUT_MS) ==
            ESP_OK &&
        ver[0] != '\0')
      strlcpy(cver, ver, sizeof(cver));
  }

  lv_obj_t *link_val = info_row(card, 0, "Link", alive ? "ALIVE" : "DOWN");
  if (alive)
    lv_obj_set_style_text_color(link_val, lv_color_hex(UI_COL_SUCCESS), 0);
  info_row(card, 1, "C5 FW", cver);
  info_row(card, 2, "Expected", FIRMWARE_VERSION);
}

static lv_obj_t *make_action_row(lv_obj_t *parent, int i) {
  ui_list_value_row_t row = ui_list_value_row_create(
      parent, CONTENT_W - 14, ROW_H, ACTIONS[i].sym, ACTIONS[i].name, NULL);
  if (row.root != NULL)
    lv_obj_align(row.root, LV_ALIGN_TOP_LEFT, 0, i * ROW_STEP);
  return row.root;
}

static void refresh_selection(void) {
  for (int i = 0; i < ACT_COUNT; i++)
    ui_list_value_row_focus(s_act_row[i], i == s_sel);
  menu_component_scroll_to_item(&s_actions, s_act_row[s_sel]);
}

static void c5_op_done(void *data) {
  esp_err_t r = (esp_err_t)(intptr_t)data;
  int operation = s_pending;
  s_pending = -1;
  s_is_busy = false;
  if (operation == ACT_DOWNLOAD && r == ESP_OK)
    spi_bridge_set_alive(false);
  if (ui_current_screen() != SCREEN_C5_STATUS)
    return;
  if (operation == ACT_REBOOT) {
    ui_switch_screen(SCREEN_C5_STATUS);
    notify(r == ESP_OK ? NOTIFY_SAVED : NOTIFY_WARNING,
           r == ESP_OK ? "C5 rebooted and linked" : "C5 reboot/link failed");
    return;
  }
  if (operation == ACT_SYNC) {
    ui_switch_screen(SCREEN_C5_STATUS);
    notify(r == ESP_OK ? NOTIFY_SAVED : NOTIFY_WARNING,
           r == ESP_OK ? "C5 link is alive" : "C5 did not answer");
    return;
  }
  if (r != ESP_OK) {
    notify(NOTIFY_WARNING, "C5 ROM boot failed");
    return;
  }
  msgbox_open_info(NULL,
                   "C5 ROM BOOT ACTIVE",
                   "Flash through the C5 USB serial port. After flashing, power-cycle the board "
                   "once to clear forced ROM boot.",
                   current_theme.border_accent);
}

static void c5_op_task(void *arg) {
  const int operation = (int)(intptr_t)arg;
  esp_err_t r = ESP_FAIL;
  if (operation == ACT_SYNC) {
    r = c5_flasher_sync();
  } else if (operation == ACT_REBOOT) {
    r = c5_flasher_reboot();
    if (r == ESP_OK) {
      spi_bridge_set_alive(false);
      for (int attempt = 0; attempt < C5_RELINK_ATTEMPTS && !atomic_load(&s_cancel_worker);
           attempt++) {
        vTaskDelay(pdMS_TO_TICKS(C5_RELINK_DELAY_MS));
        if (atomic_load(&s_cancel_worker)) {
          r = ESP_ERR_INVALID_STATE;
          break;
        }
        r = c5_flasher_sync();
        if (r == ESP_OK)
          break;
      }
    }
  } else if (operation == ACT_DOWNLOAD) {
    r = c5_flasher_enter_download();
  }
  s_worker_result = r;
  atomic_store(&s_worker_done, true);
  atomic_store(&s_worker_running, false);
  vTaskDelete(NULL);
}

static void c5_reboot_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  if (ev->button == INPUT_BTN_BACK && ev->action == INPUT_ACTION_PRESS)
    ui_switch_screen(SCREEN_SETTINGS);
}

static bool c5_reboot_overlay_show(void) {
  lv_obj_t *scr = lv_obj_create(NULL);
  if (scr == NULL)
    return false;
  lv_obj_set_style_bg_color(scr, current_theme.screen_base, 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *lbl = lv_label_create(scr);
  if (lbl == NULL) {
    lv_obj_delete(scr);
    return false;
  }
  lv_label_set_text(lbl, C5_REBOOT_LABEL);
  lv_obj_set_style_text_font(lbl, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(lbl, current_theme.text_main, 0);
  lv_obj_center(lbl);
  ui_chrome_footer(scr, "BACK settings");

  ui_input_set_screen_handler(c5_reboot_input, NULL);
  ui_screen_load(scr);
  return true;
}

static void on_op_confirm(bool confirm) {
  if (!confirm || s_is_busy || ui_current_screen() != SCREEN_C5_STATUS)
    return;
  c5_status_action_t action =
      s_pending == ACT_REBOOT ? C5_STATUS_ACTION_REBOOT : C5_STATUS_ACTION_DOWNLOAD;
  if (ui_c5_status_run_maintenance(action) != ESP_OK)
    notify(NOTIFY_WARNING, "C5 maintenance could not start");
}

static void completion_poll(lv_timer_t *timer) {
  (void)timer;
  if (!atomic_load(&s_worker_running) && atomic_exchange(&s_worker_done, false))
    c5_op_done((void *)(intptr_t)s_worker_result);
}

void ui_c5_status_close(void) {
  atomic_store(&s_cancel_worker, true);
  if (s_completion_timer != NULL) {
    lv_timer_delete(s_completion_timer);
    s_completion_timer = NULL;
  }
}

static esp_err_t start_operation(int operation) {
  if (s_is_busy || s_completion_timer == NULL)
    return ESP_ERR_INVALID_STATE;
  s_pending = operation;
  s_is_busy = true;
  atomic_store(&s_worker_done, false);
  atomic_store(&s_cancel_worker, false);
  atomic_store(&s_worker_running, true);
  if (xTaskCreatePinnedToCore(c5_op_task,
                              "c5_op",
                              C5_OP_TASK_STACK,
                              (void *)(intptr_t)s_pending,
                              SYS_PRIO_SERVICE_HI,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    atomic_store(&s_worker_running, false);
    s_is_busy = false;
    s_pending = -1;
    ESP_LOGE(TAG, "Cannot create C5 maintenance task");
    notify(NOTIFY_WARNING, "C5 busy, try again");
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}

esp_err_t ui_c5_status_run_maintenance(c5_status_action_t action) {
  if ((unsigned)action >= C5_STATUS_ACTION_COUNT)
    return ESP_ERR_INVALID_ARG;
  if (s_is_busy || s_screen == NULL || ui_current_screen() != SCREEN_C5_STATUS)
    return ESP_ERR_INVALID_STATE;
  int operation = action == C5_STATUS_ACTION_SYNC     ? ACT_SYNC
                  : action == C5_STATUS_ACTION_REBOOT ? ACT_REBOOT
                                                      : ACT_DOWNLOAD;
  if (operation == ACT_REBOOT && !c5_reboot_overlay_show())
    return ESP_ERR_NO_MEM;
  esp_err_t error = start_operation(operation);
  if (error != ESP_OK && operation == ACT_REBOOT)
    ui_switch_screen(SCREEN_C5_STATUS);
  return error;
}

static void c5_status_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  const bool nav = press || (ev->action == INPUT_ACTION_REPEAT);
  if (s_is_busy && ev->button != INPUT_BTN_BACK)
    return;

  switch (ev->button) {
    case INPUT_BTN_BACK:
      if (press)
        ui_switch_screen(SCREEN_SETTINGS);
      break;
    case INPUT_BTN_DOWN:
      if (nav) {
        s_sel = (s_sel + 1) % ACT_COUNT;
        refresh_selection();
        ui_feedback(UI_FB_NAV);
      }
      break;
    case INPUT_BTN_UP:
      if (nav) {
        s_sel = (s_sel - 1 + ACT_COUNT) % ACT_COUNT;
        refresh_selection();
        ui_feedback(UI_FB_NAV);
      }
      break;
    case INPUT_BTN_OK:
      if (press) {
        ui_feedback(UI_FB_SELECT);
        if (s_sel == ACT_CONSOLE) {
          ui_switch_screen(SCREEN_C5_CONSOLE);
        } else if (s_sel == ACT_SYNC) {
          notify(NOTIFY_INFO, "Synchronizing C5...");
          start_operation(ACT_SYNC);
        } else if (s_sel == ACT_REBOOT) {
          s_pending = ACT_REBOOT;
          msgbox_open(NULL, "Reboot C5 and verify its link?", "Reboot", "Cancel", on_op_confirm);
        } else {
          s_pending = ACT_DOWNLOAD;
          msgbox_open(NULL,
                      "Enter C5 ROM bootloader?\nThe radio and SPI link stop until rebooted.",
                      "ROM Boot",
                      "Cancel",
                      on_op_confirm);
        }
      }
      break;
    default:
      break;
  }
}

void ui_c5_status_open(void) {
  ui_c5_status_close();
  if (!atomic_load(&s_worker_running) && !atomic_load(&s_worker_done)) {
    s_is_busy = false;
    s_pending = -1;
  }
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }
  s_sel = 0;

  s_screen = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(s_screen, current_theme.screen_base, 0);
  lv_obj_set_style_bg_grad_color(s_screen, current_theme.bg_primary, 0);
  lv_obj_set_style_bg_grad_dir(s_screen, LV_GRAD_DIR_VER, 0);
  lv_obj_set_style_bg_opa(s_screen, LV_OPA_COVER, 0);
  lv_obj_remove_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);

  ui_chrome_header(s_screen, HDR_TITLE, HDR_ICON);

  build_info_card();
  lv_obj_t *list = lv_obj_create(s_screen);
  lv_obj_remove_style_all(list);
  lv_obj_set_size(list, CONTENT_W - 14, ui_screen_h() - ACT_Y - UI_CHROME_FOOTER_H - 4);
  lv_obj_align(list, LV_ALIGN_TOP_LEFT, MX, ACT_Y);
  ui_scroll_vertical(list);
  menu_component_attach_scroll(&s_actions, s_screen, list);
  for (int i = 0; i < ACT_COUNT; i++)
    s_act_row[i] = make_action_row(list, i);
  refresh_selection();

  ui_chrome_footer(s_screen, LV_SYMBOL_UP LV_SYMBOL_DOWN " Select  OK Run  BACK");

  ui_input_set_screen_handler(c5_status_input, NULL);

  ui_screen_load_owned(&s_screen, s_screen);
  s_completion_timer = lv_timer_create(completion_poll, C5_COMPLETION_POLL_MS, NULL);
  if (s_completion_timer == NULL) {
    ESP_LOGE(TAG, "Cannot allocate C5 completion timer");
    notify(NOTIFY_WARNING, "C5 controls unavailable; BACK to exit");
  }
}
