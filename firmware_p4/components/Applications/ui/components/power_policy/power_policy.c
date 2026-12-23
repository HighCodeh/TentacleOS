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

#include "power_policy.h"
#include "spi_bridge.h"

#include <stdio.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"

#include "audio_i2s.h"
#include "battery_service.h"
#include "bq25896.h"
#include "input_manager.h"
#include "home_ui.h"
#include "led_control.h"
#include "msgbox_ui.h"
#include "notify_ui.h"
#include "power_manager.h"
#include "power_sleep.h"
#include "rfid_service.h"
#include "st7789.h"
#include "storage_init.h"
#include "tos_config.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"

// Battery discharge policy, manual shutdown handling, and display inactivity.

#define SLEEP_REPORT_BYTES   64
#define SLEEP_US_PER_SECOND  1000000
#define SLEEP_US_PER_TENTH   100000
#define SLEEP_US_PER_MS      1000
#define POWER_POLL_MS        100
#define BATT_CHECK_MS        2000
#define LF_SHUTDOWN_RETRY_MS 1000U
#define SHUTDOWN_MARGIN_PX   16
#define SHUTDOWN_GAP_PX      12
#define DISPLAY_OFF_DELAY_MS 1600
#define DISPLAY_DIM_LEAD_MS  5000
#define DISPLAY_MIN_DIM_PCT  5
#define DISPLAY_DIM_DIVISOR  5

#define BATT_CRIT_MV          3200
#define BATT_SHUTDOWN_MV      3000
#define BATT_CRIT_PCT         5
#define BATT_SHUTDOWN_PCT     2
#define BATT_SHUTDOWN_SAMPLES 3

static const char *TAG = "POWER_POLICY";

static lv_timer_t *s_timer = NULL;
static bool s_low_last = false;
static bool s_crit_last = false;
static int s_shutdown_count = 0;
static uint32_t s_battery_sample_id;
static uint32_t s_batt_accum_ms = 0;

static bool s_back_tracking = false;
static bool s_back_fired = false;
static uint32_t s_back_pressed_at = 0;
static bool s_shutdown_started = false;
static esp_err_t s_lf_shutdown_status;
static uint32_t s_lf_last_attempt_ms;
static bool s_is_lf_unmount_pending;
static bool s_is_unmount_failed;
static lv_obj_t *s_usb_shutdown_detail;
static bool s_display_dimmed = false;
static bool s_display_asleep = false;
static bool s_manual_display_sleep;
static power_manager_sleep_stats_t s_sleep_stats_at_screen_off;
static bool s_wake_guard = false;
static uint32_t s_state_activity_ms = 0;
static const lv_obj_t *s_display_hold_owner = NULL;

static void display_hold_owner_deleted_cb(lv_event_t *event) {
  if (lv_event_get_target_obj(event) == s_display_hold_owner)
    s_display_hold_owner = NULL;
}

void power_policy_set_display_hold(const lv_obj_t *owner, bool enabled) {
  if (owner == NULL)
    return;
  if (!enabled) {
    if (s_display_hold_owner != owner)
      return;
    s_display_hold_owner = NULL;
    lv_obj_remove_event_cb((lv_obj_t *)owner, display_hold_owner_deleted_cb);
    return;
  }
  if (s_shutdown_started || s_display_hold_owner == owner || !lv_obj_is_valid(owner))
    return;
  if (s_display_hold_owner != NULL)
    lv_obj_remove_event_cb((lv_obj_t *)s_display_hold_owner, display_hold_owner_deleted_cb);
  s_display_hold_owner = NULL;
  if (lv_obj_add_event_cb(
          (lv_obj_t *)owner, display_hold_owner_deleted_cb, LV_EVENT_DELETE, NULL) != NULL)
    s_display_hold_owner = owner;
}

static uint32_t monotonic_ms(void) {
  return (uint32_t)(esp_timer_get_time() / 1000);
}

static bool any_button_down(void) {
  for (input_button_t button = 0; button < INPUT_BTN_COUNT; button++)
    if (input_is_down(button))
      return true;
  return false;
}

static uint8_t configured_brightness(void) {
  int brightness = g_config_screen.brightness;
  if (brightness < 20)
    brightness = 20;
  if (brightness > 100)
    brightness = 100;
  return (uint8_t)brightness;
}

static void display_wake(void) {
  s_manual_display_sleep = false;
  if (s_display_asleep) {
    power_manager_sleep_stats_t stats = power_manager_get_sleep_stats();
    uint64_t slept_us = stats.slept_us - s_sleep_stats_at_screen_off.slept_us;
    uint32_t completed = stats.completed - s_sleep_stats_at_screen_off.completed;
    uint32_t rejected = stats.rejected - s_sleep_stats_at_screen_off.rejected;
    uint32_t skipped = stats.skipped - s_sleep_stats_at_screen_off.skipped;
    char message[SLEEP_REPORT_BYTES];
    if (completed != 0) {
      if (slept_us < SLEEP_US_PER_TENTH)
        snprintf(message,
                 sizeof(message),
                 "Light sleep: %llu ms",
                 (unsigned long long)(slept_us / SLEEP_US_PER_MS));
      else
        snprintf(message,
                 sizeof(message),
                 "Light sleep: %llu.%llu s",
                 (unsigned long long)(slept_us / SLEEP_US_PER_SECOND),
                 (unsigned long long)((slept_us % SLEEP_US_PER_SECOND) / SLEEP_US_PER_TENTH));
      ESP_LOGI(TAG,
               "%s (%lu wakes, %lu rejected, %lu short gaps)",
               message,
               (unsigned long)completed,
               (unsigned long)rejected,
               (unsigned long)skipped);
      notify(NOTIFY_INFO, message);
      led_signal_info();
    } else {
      if (rejected != 0 && stats.last_error == POWER_MANAGER_SLEEP_RESULT_UNAVAILABLE)
        snprintf(message, sizeof(message), "Sleep failed before entry");
      else if (rejected != 0)
        snprintf(message, sizeof(message), "Sleep rejected: %s", esp_err_to_name(stats.last_error));
      else if (skipped != 0)
        snprintf(message, sizeof(message), "No sleep: timer gaps too short");
      else if (stats.blocked_samples != s_sleep_stats_at_screen_off.blocked_samples)
        snprintf(message, sizeof(message), "Sleep lock observed: %.15s", stats.last_lock);
      else if (stats.lock_samples != s_sleep_stats_at_screen_off.lock_samples)
        snprintf(message, sizeof(message), "No sleep: no PM lock observed");
      else
        snprintf(message, sizeof(message), "No sleep: busy or blocked");
      ESP_LOGW(TAG,
               "%s (%lu rejected, %lu short gaps, %lu/%lu samples blocked)",
               message,
               (unsigned long)rejected,
               (unsigned long)skipped,
               (unsigned long)(stats.blocked_samples - s_sleep_stats_at_screen_off.blocked_samples),
               (unsigned long)(stats.lock_samples - s_sleep_stats_at_screen_off.lock_samples));
      notify(NOTIFY_WARNING, message);
      led_signal_warning();
    }
  }
  ui_home_set_idle(false);
  power_manager_set_display_asleep(false);
  if (s_display_asleep)
    lcd_display_sleep(false);
  lcd_apply_brightness(configured_brightness());
  s_display_asleep = false;
  s_display_dimmed = false;
  s_wake_guard = true;
  ESP_LOGI(TAG, "display awake");
}

static void display_dim(uint32_t activity_ms) {
  ui_home_set_idle(true);
  uint8_t dim = configured_brightness() / DISPLAY_DIM_DIVISOR;
  if (dim < DISPLAY_MIN_DIM_PCT)
    dim = DISPLAY_MIN_DIM_PCT;
  lcd_apply_brightness(dim);
  s_display_dimmed = true;
  s_state_activity_ms = activity_ms;
  ESP_LOGI(TAG, "display dimmed to %u%%", dim);
}

static void display_sleep(uint32_t activity_ms) {
  ui_home_set_idle(true);
  lcd_apply_brightness(0);
  lcd_display_sleep(true);
  s_sleep_stats_at_screen_off = power_manager_get_sleep_stats();
  s_display_asleep = true;
  power_manager_set_display_asleep(true);
  s_display_dimmed = false;
  s_state_activity_ms = activity_ms;
  ESP_LOGI(TAG, "display asleep");
}

static void check_display_inactivity(void) {
  uint32_t activity_ms = input_last_activity_ms();

  if ((s_display_asleep || s_display_dimmed) && activity_ms != s_state_activity_ms) {
    display_wake();
    return;
  }

  if (s_wake_guard) {
    if (!any_button_down())
      s_wake_guard = false;
    return;
  }

  // A running visible animation can hold just the display. Inactive screens,
  // pause and deletion immediately restore the configured inactivity policy.
  // Keep the wake guard above this branch: waking must not swallow input for
  // the lifetime of a hold. Battery and manual OFF checks remain in tick_cb.
  if (s_display_hold_owner != NULL && s_display_hold_owner == lv_screen_active()) {
    if (s_display_asleep || s_display_dimmed)
      display_wake();
    return;
  }

  if (s_manual_display_sleep && s_display_asleep)
    return;

  int timeout_seconds = g_config_screen.auto_lock_seconds;
  if (timeout_seconds <= 0) {
    if (s_display_asleep || s_display_dimmed)
      display_wake();
    return;
  }

  uint32_t timeout_ms = (uint32_t)timeout_seconds * 1000U;
  uint32_t idle_ms = monotonic_ms() - activity_ms;
  if (!s_display_asleep && idle_ms >= timeout_ms) {
    display_sleep(activity_ms);
    return;
  }

  if (!s_display_asleep && g_config_screen.auto_dim && !s_display_dimmed) {
    uint32_t dim_at_ms =
        timeout_ms > DISPLAY_DIM_LEAD_MS ? timeout_ms - DISPLAY_DIM_LEAD_MS : timeout_ms / 2U;
    if (idle_ms >= dim_at_ms)
      display_dim(activity_ms);
  }
}

static void shutdown_display_off_cb(lv_timer_t *timer) {
  if (timer)
    lv_timer_delete(timer);
  lcd_apply_brightness(0);
  lcd_display_sleep(true);
}

static void show_shutdown_screen(bool usb_present, const char *reason) {
  lv_obj_t *outgoing = lv_screen_active();
  lv_obj_t *screen = lv_obj_create(NULL);
  if (!screen) {
    ESP_LOGE(TAG, "Shutdown screen unavailable");
    led_signal_error();
    if (!usb_present)
      shutdown_display_off_cb(NULL);
    return;
  }
  lv_obj_set_style_bg_color(screen, current_theme.screen_base, 0);
  lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
  lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(screen, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(screen, SHUTDOWN_GAP_PX, 0);

  lv_obj_t *title = lv_label_create(screen);
  lv_obj_t *detail = lv_label_create(screen);
  if (!title || !detail) {
    ESP_LOGE(TAG, "Incomplete shutdown screen");
    led_signal_error();
  }
  if (title) {
    lv_label_set_text_static(title, LV_SYMBOL_POWER "  Desligando...");
    lv_obj_set_style_text_color(title, current_theme.text_main, 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
  }
  if (detail) {
    if (usb_present) {
      s_usb_shutdown_detail = detail;
      lv_obj_null_on_delete(&s_usb_shutdown_detail);
      lv_label_set_text_static(detail, "Finalizando...");
    } else if (reason != NULL) {
      lv_label_set_text_fmt(detail, "%s\nCortando a alimentacao...", reason);
    } else {
      lv_label_set_text_static(detail, "Cortando a alimentacao...");
    }
    lv_obj_set_width(detail, ui_screen_w() - 2 * SHUTDOWN_MARGIN_PX);
    lv_label_set_long_mode(detail, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(detail, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(detail, current_theme.text_secondary, 0);
    lv_obj_set_style_text_font(detail, &lv_font_montserrat_12, 0);
  }

  ui_screen_load(screen);
  if (outgoing != NULL && outgoing != screen && lv_obj_is_valid(outgoing))
    lv_obj_del_async(outgoing);

  if (!usb_present) {
    lv_timer_t *timer = lv_timer_create(shutdown_display_off_cb, DISPLAY_OFF_DELAY_MS, NULL);
    if (timer) {
      lv_timer_set_repeat_count(timer, 1);
    } else {
      ESP_LOGE(TAG, "Shutdown display timer unavailable");
      led_signal_error();
      shutdown_display_off_cb(NULL);
    }
  }
}

static bool external_power_present(void) {
  battery_snapshot_t snapshot;
  if (battery_service_get(&snapshot))
    return snapshot.vbus_present;

  bq25896_telem_t telemetry;
  if (bq25896_read_telemetry(&telemetry) == ESP_OK)
    return telemetry.vbus_good || telemetry.power_good;
  return false;
}

static void unmount_shutdown_storage(bool can_defer) {
  bool was_pending = s_is_lf_unmount_pending;
  s_is_lf_unmount_pending = false;
  if (!storage_is_mounted()) {
    if (was_pending) {
      ESP_LOGE(TAG, "Card unavailable after RFID release, unmount unconfirmed");
      led_signal_error();
    }
    return;
  }
  esp_err_t error = storage_deinit();
  s_is_unmount_failed = error != ESP_OK;
  if (error == ESP_ERR_INVALID_STATE && can_defer) {
    // The RFID worker may still hold the card. Retry once after it has exited.
    s_is_lf_unmount_pending = true;
  } else if (error != ESP_OK) {
    ESP_LOGE(TAG, "Storage flush/unmount failed: %s", esp_err_to_name(error));
    led_signal_error();
  }
}

static void update_shutdown_detail(void) {
  if (!s_usb_shutdown_detail || !lv_obj_is_valid(s_usb_shutdown_detail))
    return;
  const char *message = "Desconecte o USB para concluir.";
  if (s_lf_shutdown_status != ESP_OK && !s_timer) {
    message = "RFID pendente.\nFalha no temporizador.";
  } else if (s_lf_shutdown_status != ESP_OK && s_lf_shutdown_status != ESP_ERR_NOT_FINISHED) {
    message = "Falha ao desligar RFID.\nTentando novamente...";
  } else if (s_lf_shutdown_status == ESP_ERR_NOT_FINISHED || s_is_lf_unmount_pending) {
    message = "Encerrando RFID...\nMantenha o USB conectado.";
  } else if (s_is_unmount_failed) {
    message = "Falha ao desmontar o microSD.\nVerifique os arquivos.";
  }
  lv_label_set_text_static(s_usb_shutdown_detail, message);
}

static void poll_lf_shutdown(bool is_first) {
  uint32_t now = monotonic_ms();
  if (!is_first && (s_lf_shutdown_status == ESP_OK ||
                    (uint32_t)(now - s_lf_last_attempt_ms) < LF_SHUTDOWN_RETRY_MS)) {
    return;
  }
  s_lf_last_attempt_ms = now;
  esp_err_t error = rfid_service_shutdown();
  if (error != ESP_OK && error != ESP_ERR_NOT_FINISHED &&
      (is_first || error != s_lf_shutdown_status)) {
    ESP_LOGE(TAG, "LF shutdown pending: %s", esp_err_to_name(error));
    led_signal_error();
    notify(NOTIFY_WARNING, "Falha ao desligar RFID");
  }
  bool has_changed = error != s_lf_shutdown_status;
  s_lf_shutdown_status = error;
  if (s_is_lf_unmount_pending && !rfid_service_is_active()) {
    unmount_shutdown_storage(false);
    has_changed = true;
  }
  if (!is_first && has_changed)
    update_shutdown_detail();
}

static void begin_shutdown(const char *reason) {
  if (s_shutdown_started)
    return;

  if (spi_bridge_maintenance_begin() != ESP_OK) {
    ESP_LOGW(TAG, "Shutdown deferred: bridge recovery in progress");
    led_signal_warning();
    notify(NOTIFY_WARNING, "C5 em recuperação; tente novamente");
    return;
  }
  bool usb_present = external_power_present();

  // Arm the delayed BATFET cut before unmounting. If the I2C command fails,
  // leave the running system and its storage untouched.
  esp_err_t power_err = bq25896_power_off();
  if (power_err != ESP_OK) {
    spi_bridge_maintenance_end();
    ESP_LOGE(TAG, "ship-mode request failed: %s", esp_err_to_name(power_err));
    led_signal_error();
    notify(NOTIFY_WARNING,
           power_err == ESP_ERR_TIMEOUT ? "Carregador ocupado; tente novamente"
                                        : "Falha ao desligar");
    return;
  }

  s_shutdown_started = true;
  ESP_LOGW(TAG,
           "shutdown armed (%s, VBUS=%s)",
           reason ? reason : "manual",
           usb_present ? "present" : "absent");

  // Close LF admission before screen cleanup can yield to a remote or console request.
  led_clear();
  poll_lf_shutdown(true);
  if (s_lf_shutdown_status != ESP_OK && !s_timer)
    power_policy_init();
  ui_prepare_shutdown();
  show_shutdown_screen(usb_present, reason);

  // USB can keep the final screen alive while the worker releases the card.
  audio_i2s_set_volume(0);
  audio_i2s_stream_stop();
  audio_i2s_mic_stream_stop();
  unmount_shutdown_storage(rfid_service_is_active());
  update_shutdown_detail();
}

static void shutdown_confirm_cb(bool confirm) {
  if (confirm)
    begin_shutdown("Desligamento manual");
}

void power_policy_shutdown_confirmed(void) {
  begin_shutdown("Companion power off");
}

void power_policy_show_shutdown_dialog(void) {
  if (s_shutdown_started || msgbox_is_open())
    return;

  // Destructive action: Cancel is deliberately selected first.
  msgbox_open_ex(LV_SYMBOL_POWER,
                 "Desligar o High Boy?\nOs dados serao salvos com seguranca.",
                 "Desligar",
                 "Cancelar",
                 shutdown_confirm_cb,
                 false);
}

static void check_battery(void) {
  battery_snapshot_t snapshot;
  if (!battery_service_get(&snapshot)) {
    s_shutdown_count = 0;
    return;
  }
  if (snapshot.sample_id == s_battery_sample_id)
    return;
  s_battery_sample_id = snapshot.sample_id;

  power_manager_set_external_power(snapshot.vbus_present);
  bool on_battery = snapshot.present && !snapshot.charging && !snapshot.vbus_present;

  if (snapshot.low && !s_low_last) {
    notify(NOTIFY_WARNING, "Battery low");
    led_signal_warning();
  }
  s_low_last = snapshot.low;

  bool has_soc = snapshot.soc >= 0;
#ifdef CONFIG_HIGHBOY_BOARD_V203
  has_soc = has_soc && !snapshot.is_soc_estimated;
#endif
  bool critical = on_battery &&
                  (snapshot.vbat_mv <= BATT_CRIT_MV || (has_soc && snapshot.soc <= BATT_CRIT_PCT));
  if (critical && !s_crit_last)
    notify(NOTIFY_WARNING, "Battery critical - charge now");
  s_crit_last = critical;

  if (on_battery &&
      (snapshot.vbat_mv <= BATT_SHUTDOWN_MV || (has_soc && snapshot.soc <= BATT_SHUTDOWN_PCT))) {
    if (++s_shutdown_count >= BATT_SHUTDOWN_SAMPLES) {
      s_shutdown_count = 0;
      begin_shutdown("Bateria esgotada");
    }
  } else {
    s_shutdown_count = 0;
  }
}

static void check_manual_shutdown_gestures(void) {
  const uint32_t now = lv_tick_get();
  const bool back_down = input_is_down(INPUT_BTN_BACK) && !input_is_down(INPUT_BTN_OK) &&
                         !input_is_down(INPUT_BTN_DOWN);

  if (!back_down) {
    s_back_tracking = false;
    s_back_fired = false;
  } else if (!s_back_tracking) {
    s_back_tracking = true;
    s_back_pressed_at = now;
  } else if (!s_back_fired && (uint32_t)(now - s_back_pressed_at) >= POWER_POLICY_BACK_HOLD_MS &&
             !msgbox_is_open()) {
    s_back_fired = true;
    power_policy_show_shutdown_dialog();
  }

  // OK+DOWN belongs to TPS3421; no software shutdown chord shares these keys.
}

static void tick_cb(lv_timer_t *timer) {
  (void)timer;
  if (s_shutdown_started) {
    poll_lf_shutdown(false);
    return;
  }

  check_manual_shutdown_gestures();
  check_display_inactivity();
  screen_id_t screen = ui_current_screen();
  if (power_sleep_take_light_request()) {
    if ((screen == SCREEN_HOME || screen == SCREEN_MENU) && !msgbox_is_open() &&
        s_display_hold_owner == NULL && !any_button_down()) {
      s_wake_guard = false;
      s_manual_display_sleep = true;
      if (!s_display_asleep)
        display_sleep(input_last_activity_ms());
      ESP_LOGI(TAG, "Light sleep requested; display off, normal power guards remain active");
    } else {
      ESP_LOGW(TAG, "Light sleep request refused: return Home/main menu and release buttons");
      led_signal_warning();
      notify(NOTIFY_WARNING, "Return Home and retry light sleep");
    }
  }
  power_sleep_update_ui((screen == SCREEN_HOME || screen == SCREEN_MENU) && !msgbox_is_open() &&
                            s_display_hold_owner == NULL && !any_button_down(),
                        s_display_asleep,
                        input_last_activity_ms(),
                        screen == SCREEN_DEEP_SLEEP && !msgbox_is_open() &&
                            s_display_hold_owner == NULL);

  s_batt_accum_ms += POWER_POLL_MS;
  if (s_batt_accum_ms >= BATT_CHECK_MS) {
    s_batt_accum_ms = 0;
    check_battery();
  }
}

bool power_policy_is_asleep(void) {
  return s_display_asleep || s_display_dimmed || s_wake_guard;
}

void power_policy_init(void) {
  if (s_timer != NULL)
    return;
  s_state_activity_ms = input_last_activity_ms();
  s_timer = lv_timer_create(tick_cb, POWER_POLL_MS, NULL);
  if (!s_timer) {
    ESP_LOGE(TAG, "Power policy timer unavailable");
    led_signal_error();
  }
}
