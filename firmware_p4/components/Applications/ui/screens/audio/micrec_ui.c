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

#include "micrec_ui.h"
#include "control_skin_ui.h"
#include "esp_attr.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "audio_i2s.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sys_prio.h"

#include "menu_component_ui.h"
#include "notify_ui.h"
#include "ui_semantic.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"

static const char *TAG = "MICREC_UI";

#define STATUS_HEIGHT      20
#define STATUS_MARGIN      4
#define STATUS_TICK_MS     50
#define REC_RATE           16000
#define REC_MAX_SECONDS    5
#define BUF_HEADROOM       (24 * 1024)
#define NORM_MAX_GAIN_Q8   (64 * 256)
#define VU_FULLSCALE_PEAK  7000
#define SCOPE_W            80
#define SCOPE_FULL         9000.0f
#define OV_BOX_W           210
#define OV_BOX_H           132
#define WF_X0              12
#define WF_X1              198
#define WF_CY              60
#define WF_AMP             22
#define OVERLAY_TICK_MS    60
#define OVERLAY_HIDE_MS    700
#define MIC_TASK_STACK     8192
#define REC_TARGET_DEFAULT 26000
#define REC_TARGET_MIN     16000
#define REC_TARGET_STEP    3400

#define REC_DIR       "/sdcard/recordings"
#define WAV_HDR_LEN   44
#define WAV_FMT_CHUNK 16
#define WAV_FMT_PCM   1
#define WAV_CH_MONO   1
#define WAV_BITS      16
#define SAVE_MAX_IDX  999
#define SAVE_OV_MS    1500

enum { ROW_LEVEL, ROW_REC, ROW_PLAY, ROW_LOOP, ROW_SAVE, ROW_COUNT };
enum { OV_TIME, OV_VU };
enum { ST_IDLE, ST_RECORDING, ST_PLAYING };

static lv_obj_t *s_screen = NULL;
EXT_RAM_BSS_ATTR static menu_component_t s_menu;
static lv_timer_t *s_status_timer = NULL;
static lv_obj_t *s_status_lbl = NULL;

static lv_obj_t *s_ov = NULL;
static lv_obj_t *s_ov_dot = NULL;
static lv_obj_t *s_ov_state = NULL;
static lv_obj_t *s_ov_time = NULL;
static lv_obj_t *s_ov_db = NULL;
static lv_obj_t *s_ov_bar = NULL;
static lv_obj_t *s_scope_line = NULL;
static lv_obj_t *s_scope_line2 = NULL;
static lv_timer_t *s_ov_timer = NULL;
static lv_timer_t *s_hide_timer = NULL;
static int s_ov_mode = OV_TIME;
static uint32_t s_ov_start = 0;
static uint32_t s_ov_total = 1;
static volatile bool s_op_done = false;
static char s_done_text[24] = "";
static volatile int s_live_peak = 0;
static volatile int s_live_rms = 0;
static int s_vu_display = 0;

static volatile int16_t s_scope[SCOPE_W];
static volatile int s_scope_head = 0;
static lv_point_precise_t s_scope_pts[SCOPE_W];
static lv_point_precise_t s_scope_pts2[SCOPE_W];

static int16_t *s_rec_buf = NULL;
static size_t s_rec_capacity = 0;
static volatile size_t s_rec_samples = 0;
static volatile bool s_busy = false;
static volatile bool s_stop_req = false;
static volatile int s_state = ST_IDLE;
static bool s_loop = false;
static uint32_t s_last_ms = 0;
static int s_rec_target = REC_TARGET_DEFAULT;

static bool ensure_buffer(void) {
  if (s_rec_buf != NULL)
    return true;
  size_t want = (size_t)REC_RATE * REC_MAX_SECONDS;
  size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
  size_t avail = (largest > BUF_HEADROOM) ? (largest - BUF_HEADROOM) : 0;
  size_t cap_samples = avail / sizeof(int16_t);
  size_t n = (want < cap_samples) ? want : cap_samples;
  if (n < REC_RATE) {
    ESP_LOGE(TAG, "no RAM for mic buffer (largest free %u B)", (unsigned)largest);
    return false;
  }
  s_rec_buf = heap_caps_malloc(n * sizeof(int16_t), MALLOC_CAP_8BIT);
  if (s_rec_buf == NULL)
    return false;
  s_rec_capacity = n;
  ESP_LOGI(TAG, "mic buffer: %u samples (~%u s)", (unsigned)n, (unsigned)(n / REC_RATE));
  return true;
}

static void normalize_pcm(int16_t *buf, size_t n, int target) {
  if (n == 0)
    return;
  int32_t peak = 1;
  for (size_t i = 0; i < n; i++) {
    int32_t a = buf[i] < 0 ? -(int32_t)buf[i] : buf[i];
    if (a > peak)
      peak = a;
  }
  int32_t gain_q8 = (target * 256) / peak;
  if (gain_q8 < 256)
    gain_q8 = 256;
  if (gain_q8 > NORM_MAX_GAIN_Q8)
    gain_q8 = NORM_MAX_GAIN_Q8;
  for (size_t i = 0; i < n; i++) {
    int32_t v = ((int32_t)buf[i] * gain_q8) >> 8;
    if (v > 32767)
      v = 32767;
    else if (v < -32768)
      v = -32768;
    buf[i] = (int16_t)v;
  }
}

static void scope_reset(void) {
  for (int i = 0; i < SCOPE_W; i++)
    s_scope[i] = 0;
  s_scope_head = 0;
}

static void scope_push(int peak) {
  int h = s_scope_head;
  s_scope[h] = (int16_t)(peak > 32767 ? 32767 : peak);
  s_scope_head = (h + 1) % SCOPE_W;
}

static void scope_redraw(void) {
  if (s_scope_line == NULL)
    return;
  int head = s_scope_head;
  for (int j = 0; j < SCOPE_W; j++) {
    int idx = (head + j) % SCOPE_W;
    float v = (float)s_scope[idx] / SCOPE_FULL;
    if (v > 1.0f)
      v = 1.0f;
    int x = WF_X0 + j * (WF_X1 - WF_X0) / (SCOPE_W - 1);
    int dy = (int)(v * (float)WF_AMP);
    s_scope_pts[j].x = x;
    s_scope_pts[j].y = WF_CY - dy;
    s_scope_pts2[j].x = x;
    s_scope_pts2[j].y = WF_CY + dy;
  }
  lv_obj_invalidate(s_scope_line);
  if (s_scope_line2)
    lv_obj_invalidate(s_scope_line2);
}

static void fmt_mmss(char *buf, size_t sz, uint32_t ms) {
  uint32_t s = ms / 1000;
  snprintf(buf, sz, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
}

static void overlay_hide_cb(lv_timer_t *t) {
  if (t != NULL)
    lv_timer_delete(t);
  s_hide_timer = NULL;
  if (s_ov) {
    lv_obj_del(s_ov);
    s_ov = NULL;
    s_ov_dot = NULL;
    s_ov_state = NULL;
    s_ov_time = NULL;
    s_ov_db = NULL;
    s_ov_bar = NULL;
    s_scope_line = NULL;
    s_scope_line2 = NULL;
  }
}

static void overlay_tick(lv_timer_t *t) {
  if (s_ov_bar == NULL) {
    lv_timer_delete(t);
    s_ov_timer = NULL;
    return;
  }
  if (s_op_done) {
    lv_bar_set_value(s_ov_bar, 100, LV_ANIM_OFF);
    if (s_ov_state)
      lv_label_set_text(s_ov_state, s_done_text);
    if (s_ov_dot)
      lv_obj_set_style_bg_opa(s_ov_dot, LV_OPA_COVER, 0);
    if (s_scope_line)
      lv_obj_add_flag(s_scope_line, LV_OBJ_FLAG_HIDDEN);
    if (s_scope_line2)
      lv_obj_add_flag(s_scope_line2, LV_OBJ_FLAG_HIDDEN);
    if (s_ov_db)
      lv_obj_add_flag(s_ov_db, LV_OBJ_FLAG_HIDDEN);
    lv_timer_delete(t);
    s_ov_timer = NULL;
    s_hide_timer = lv_timer_create(overlay_hide_cb, OVERLAY_HIDE_MS, NULL);
    if (s_hide_timer != NULL)
      lv_timer_set_repeat_count(s_hide_timer, 1);
    else
      overlay_hide_cb(NULL);
    return;
  }
  uint32_t elapsed = lv_tick_get() - s_ov_start;
  char tbuf[12];
  fmt_mmss(tbuf, sizeof(tbuf), elapsed);
  if (s_ov_time)
    lv_label_set_text(s_ov_time, tbuf);

  if (s_ov_mode == OV_VU) {
    if (s_ov_dot) {
      uint32_t ph = elapsed % 1000;
      uint32_t tri = ph < 500 ? ph : 1000 - ph;
      lv_obj_set_style_bg_opa(s_ov_dot, (lv_opa_t)(90 + tri * 165 / 500), 0);
    }
    int pct = (int)((int64_t)s_live_peak * 100 / VU_FULLSCALE_PEAK);
    if (pct > 100)
      pct = 100;
    if (pct > s_vu_display)
      s_vu_display = pct;
    else
      s_vu_display = (s_vu_display * 7) / 10;
    lv_bar_set_value(s_ov_bar, s_vu_display, LV_ANIM_OFF);
    scope_redraw();
    if (s_ov_db) {
      int rms = s_live_rms < 1 ? 1 : s_live_rms;
      int db = (int)(20.0f * log10f((float)rms / 32768.0f));
      char dbuf[16];
      snprintf(dbuf, sizeof(dbuf), "%d dBFS", db);
      lv_label_set_text(s_ov_db, dbuf);
    }
  } else {
    int pct = (int)((uint64_t)elapsed * 100 / s_ov_total);
    if (pct > 99)
      pct = 99;
    lv_bar_set_value(s_ov_bar, pct, LV_ANIM_OFF);
  }
}

static bool overlay_show(const char *title, uint32_t total_ms, int mode) {
  if (s_hide_timer != NULL) {
    lv_timer_delete(s_hide_timer);
    s_hide_timer = NULL;
  }
  uint32_t accent = (mode == OV_VU) ? UI_COL_DANGER : UI_COL_SUCCESS;
  if (s_ov == NULL) {
    s_ov = lv_obj_create(s_screen);
    if (s_ov == NULL)
      goto cleanup;
    lv_obj_set_size(s_ov, LV_PCT(100), LV_PCT(100));
    lv_obj_center(s_ov);
    lv_obj_remove_flag(s_ov, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(s_ov, current_theme.screen_base, 0);
    lv_obj_set_style_bg_opa(s_ov, LV_OPA_80, 0);
    lv_obj_set_style_border_width(s_ov, 0, 0);
    lv_obj_set_style_pad_all(s_ov, 0, 0);

    lv_obj_t *box = control_skin_card_create(s_ov, OV_BOX_W, OV_BOX_H);
    if (box == NULL)
      goto cleanup;
    lv_obj_center(box);

    s_ov_dot = lv_obj_create(box);
    if (s_ov_dot == NULL)
      goto cleanup;
    lv_obj_set_size(s_ov_dot, 11, 11);
    lv_obj_set_pos(s_ov_dot, 14, 13);
    lv_obj_remove_flag(s_ov_dot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(s_ov_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(s_ov_dot, 0, 0);
    lv_obj_set_style_pad_all(s_ov_dot, 0, 0);

    s_ov_state = lv_label_create(box);
    if (s_ov_state == NULL)
      goto cleanup;
    lv_obj_set_style_text_font(s_ov_state, &lv_font_montserrat_12, 0);
    lv_obj_set_pos(s_ov_state, 32, 13);
    lv_obj_set_width(s_ov_state, OV_BOX_W - 96);
    lv_label_set_long_mode(s_ov_state, LV_LABEL_LONG_DOT);

    s_ov_time = lv_label_create(box);
    if (s_ov_time == NULL)
      goto cleanup;
    lv_obj_set_style_text_font(s_ov_time, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_ov_time, current_theme.text_main, 0);
    lv_obj_align(s_ov_time, LV_ALIGN_TOP_RIGHT, -14, 9);

    s_scope_line = lv_line_create(box);
    if (s_scope_line == NULL)
      goto cleanup;
    lv_obj_set_style_line_width(s_scope_line, 2, 0);
    lv_obj_set_pos(s_scope_line, 0, 0);
    s_scope_line2 = lv_line_create(box);
    if (s_scope_line2 == NULL)
      goto cleanup;
    lv_obj_set_style_line_width(s_scope_line2, 2, 0);
    lv_obj_set_pos(s_scope_line2, 0, 0);
    for (int j = 0; j < SCOPE_W; j++) {
      int x = WF_X0 + j * (WF_X1 - WF_X0) / (SCOPE_W - 1);
      s_scope_pts[j].x = x;
      s_scope_pts[j].y = WF_CY;
      s_scope_pts2[j].x = x;
      s_scope_pts2[j].y = WF_CY;
    }
    lv_line_set_points_mutable(s_scope_line, s_scope_pts, SCOPE_W);
    lv_line_set_points_mutable(s_scope_line2, s_scope_pts2, SCOPE_W);

    s_ov_db = lv_label_create(box);
    if (s_ov_db == NULL)
      goto cleanup;
    lv_obj_set_style_text_font(s_ov_db, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(s_ov_db, current_theme.text_main, 0);
    lv_obj_set_style_text_opa(s_ov_db, LV_OPA_70, 0);
    lv_obj_align(s_ov_db, LV_ALIGN_BOTTOM_LEFT, 14, -26);

    s_ov_bar = control_skin_progress_create(box);
    if (s_ov_bar == NULL)
      goto cleanup;
    lv_obj_set_size(s_ov_bar, OV_BOX_W - 28, 9);
    lv_obj_align(s_ov_bar, LV_ALIGN_BOTTOM_MID, 0, -12);
    lv_bar_set_range(s_ov_bar, 0, 100);
    lv_obj_set_style_bg_color(s_ov_bar, current_theme.bg_primary, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_ov_bar, LV_OPA_COVER, LV_PART_MAIN);
  }

  lv_obj_set_style_bg_color(s_ov_dot, lv_color_hex(accent), 0);
  lv_obj_set_style_bg_opa(s_ov_dot, LV_OPA_COVER, 0);
  lv_obj_set_style_text_color(s_ov_state, lv_color_hex(accent), 0);
  lv_label_set_text(s_ov_state, title);
  lv_obj_set_style_line_color(s_scope_line, lv_color_hex(accent), 0);
  lv_obj_set_style_line_color(s_scope_line2, lv_color_hex(accent), 0);
  lv_obj_set_style_bg_color(s_ov_bar, lv_color_hex(accent), LV_PART_INDICATOR);
  lv_bar_set_value(s_ov_bar, 0, LV_ANIM_OFF);
  lv_label_set_text(s_ov_time, "0:00");

  bool wave = (mode == OV_VU);
  if (s_scope_line) {
    if (wave) {
      lv_obj_remove_flag(s_scope_line, LV_OBJ_FLAG_HIDDEN);
      lv_obj_remove_flag(s_scope_line2, LV_OBJ_FLAG_HIDDEN);
      lv_obj_remove_flag(s_ov_db, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(s_scope_line, LV_OBJ_FLAG_HIDDEN);
      lv_obj_add_flag(s_scope_line2, LV_OBJ_FLAG_HIDDEN);
      lv_obj_add_flag(s_ov_db, LV_OBJ_FLAG_HIDDEN);
    }
  }
  s_ov_mode = mode;
  s_ov_start = lv_tick_get();
  s_ov_total = total_ms ? total_ms : 1;
  s_op_done = false;
  s_vu_display = 0;
  if (s_ov_timer == NULL)
    s_ov_timer = lv_timer_create(overlay_tick, OVERLAY_TICK_MS, NULL);
  if (s_ov_timer == NULL)
    goto cleanup;
  return true;
cleanup:
  if (s_ov_timer != NULL) {
    lv_timer_delete(s_ov_timer);
    s_ov_timer = NULL;
  }
  overlay_hide_cb(NULL);
  ESP_LOGE(TAG, "Cannot allocate recorder progress display");
  notify(NOTIFY_WARNING, "Recorder display unavailable");
  return false;
}

static void op_done_cb(void *unused) {
  (void)unused;
  s_op_done = true;
  s_state = ST_IDLE;
}

static void finish(const char *done_text) {
  strncpy(s_done_text, done_text, sizeof(s_done_text) - 1);
  s_done_text[sizeof(s_done_text) - 1] = '\0';
  ui_async_call(op_done_cb, NULL);
}

static void mic_level_cb(int peak, int rms, void *ctx) {
  (void)ctx;
  s_live_peak = peak;
  s_live_rms = rms;
  scope_push(peak);
}

static void record_task(void *arg) {
  (void)arg;
  size_t got = 0;
  audio_i2s_mic_record(s_rec_buf, s_rec_capacity, REC_RATE, &got, mic_level_cb, NULL);
  normalize_pcm(s_rec_buf, got, s_rec_target);
  s_rec_samples = got;
  s_last_ms = (uint32_t)((uint64_t)got * 1000 / REC_RATE);
  finish(got > 0 ? "Recorded!" : "Mic failed");
  s_busy = false;
  vTaskDelete(NULL);
}

static void play_task(void *arg) {
  (void)arg;
  do {
    audio_i2s_play_pcm(s_rec_buf, s_rec_samples, REC_RATE);
  } while (s_loop && !s_stop_req);
  finish("Done");
  s_busy = false;
  vTaskDelete(NULL);
}

static void wav_u16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
}

static void wav_u32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}

static bool write_wav(const char *path, const int16_t *pcm, size_t n, uint32_t rate) {
  FILE *f = fopen(path, "wb");
  if (f == NULL)
    return false;
  uint16_t block_align = WAV_CH_MONO * (WAV_BITS / 8);
  uint32_t data_len = (uint32_t)(n * (WAV_BITS / 8));
  uint8_t h[WAV_HDR_LEN];
  memcpy(h, "RIFF", 4);
  wav_u32(h + 4, (WAV_HDR_LEN - 8) + data_len);
  memcpy(h + 8, "WAVE", 4);
  memcpy(h + 12, "fmt ", 4);
  wav_u32(h + 16, WAV_FMT_CHUNK);
  wav_u16(h + 20, WAV_FMT_PCM);
  wav_u16(h + 22, WAV_CH_MONO);
  wav_u32(h + 24, rate);
  wav_u32(h + 28, rate * block_align);
  wav_u16(h + 32, block_align);
  wav_u16(h + 34, WAV_BITS);
  memcpy(h + 36, "data", 4);
  wav_u32(h + 40, data_len);
  bool ok = fwrite(h, 1, WAV_HDR_LEN, f) == WAV_HDR_LEN;
  if (ok)
    ok = fwrite(pcm, 1, data_len, f) == data_len;
  fclose(f);
  return ok;
}

static void next_wav_path(char *out, size_t out_sz) {
  out[0] = '\0';
  for (int i = 1; i <= SAVE_MAX_IDX; i++) {
    snprintf(out, out_sz, "%s/rec_%03d.wav", REC_DIR, i);
    FILE *t = fopen(out, "rb");
    if (t == NULL)
      return;
    fclose(t);
  }
}

static void save_task(void *arg) {
  (void)arg;
  mkdir(REC_DIR, 0777);
  char path[80];
  next_wav_path(path, sizeof(path));
  bool ok = path[0] != '\0' && write_wav(path, s_rec_buf, s_rec_samples, REC_RATE);
  if (ok) {
    const char *base = strrchr(path, '/');
    char msg[24];
    snprintf(msg, sizeof(msg), "Saved %.17s", base ? base + 1 : path);
    finish(msg);
  } else {
    finish("Save failed");
  }
  s_busy = false;
  vTaskDelete(NULL);
}

static void activate(int idx) {
  if (s_busy)
    return;
  if (idx == ROW_REC) {
    if (!ensure_buffer()) {
      overlay_show("No memory", 1, OV_TIME);
      finish("No memory");
      return;
    }
    s_live_peak = 0;
    s_live_rms = 0;
    scope_reset();
    s_rec_target =
        REC_TARGET_MIN + menu_component_get_intensity(&s_menu, ROW_LEVEL) * REC_TARGET_STEP;
    s_state = ST_RECORDING;
    uint32_t dur_ms = (uint32_t)(s_rec_capacity / REC_RATE) * 1000 + 250;
    if (!overlay_show("RECORDING", dur_ms, OV_VU)) {
      s_state = ST_IDLE;
      return;
    }
    s_busy = true;
    if (xTaskCreatePinnedToCore(
            record_task, "mic_rec", MIC_TASK_STACK, NULL, SYS_PRIO_SERVICE_LO, NULL, SYS_CORE_UI) !=
        pdPASS) {
      s_busy = false;
      s_state = ST_IDLE;
      finish("Task error");
    }
  } else if (idx == ROW_PLAY) {
    if (s_rec_samples == 0) {
      overlay_show("Record first", 1, OV_TIME);
      finish("Record first");
      return;
    }
    s_loop = menu_component_get_toggle(&s_menu, ROW_LOOP);
    s_stop_req = false;
    s_state = ST_PLAYING;
    uint32_t dur_ms = (uint32_t)(s_rec_samples / REC_RATE) * 1000 + 150;
    if (!overlay_show(s_loop ? "PLAYING (loop)" : "PLAYING", dur_ms, OV_TIME)) {
      s_state = ST_IDLE;
      return;
    }
    s_busy = true;
    if (xTaskCreatePinnedToCore(
            play_task, "mic_play", MIC_TASK_STACK, NULL, SYS_PRIO_SERVICE_LO, NULL, SYS_CORE_UI) !=
        pdPASS) {
      s_busy = false;
      s_state = ST_IDLE;
      finish("Task error");
    }
  } else if (idx == ROW_SAVE) {
    if (s_rec_samples == 0) {
      overlay_show("Record first", 1, OV_TIME);
      finish("Record first");
      return;
    }
    if (!ui_sd_ready())
      return;
    if (!overlay_show("SAVING", SAVE_OV_MS, OV_TIME))
      return;
    s_busy = true;
    if (xTaskCreatePinnedToCore(save_task,
                                "mic_save",
                                MIC_TASK_STACK,
                                NULL,
                                SYS_PRIO_SERVICE_LO,
                                NULL,
                                SYS_CORE_RADIO) != pdPASS) {
      s_busy = false;
      finish("Task error");
    }
  }
}

static void refresh_status(void) {
  if (s_status_lbl == NULL)
    return;
  char buf[40];
  if (s_state == ST_RECORDING)
    snprintf(buf, sizeof(buf), "RECORDING...");
  else if (s_state == ST_PLAYING)
    snprintf(buf, sizeof(buf), s_loop ? "PLAYING (loop)" : "PLAYING...");
  else if (s_rec_samples > 0)
    snprintf(buf,
             sizeof(buf),
             "IDLE   Last: %u.%us",
             (unsigned)(s_last_ms / 1000),
             (unsigned)((s_last_ms % 1000) / 100));
  else
    snprintf(buf, sizeof(buf), "IDLE   (no recording)");
  lv_label_set_text(s_status_lbl, buf);
}

static void layout_status(lv_event_t *event) {
  (void)event;
  if (s_menu.items_cont == NULL || s_status_lbl == NULL)
    return;
  lv_obj_set_height(s_menu.items_cont,
                    ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H - STATUS_HEIGHT -
                        STATUS_MARGIN);
  lv_obj_set_width(s_status_lbl, ui_screen_w() - 2 * STATUS_MARGIN);
}

static void micrec_tick_cb(lv_timer_t *t) {
  if (lv_screen_active() != s_screen) {
    lv_timer_delete(t);
    s_status_timer = NULL;
    return;
  }
  if (s_ov != NULL)
    return;

  refresh_status();
}

static void micrec_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  const bool nav = press || (ev->action == INPUT_ACTION_REPEAT);

  if (s_ov != NULL) {
    if (ev->button == INPUT_BTN_BACK && press && s_busy && s_state == ST_PLAYING)
      s_stop_req = true;
    return;
  }

  int sel = menu_component_get_selected(&s_menu);
  switch (ev->button) {
    case INPUT_BTN_DOWN:
      if (nav)
        menu_component_next(&s_menu);
      break;
    case INPUT_BTN_UP:
      if (nav)
        menu_component_prev(&s_menu);
      break;
    case INPUT_BTN_RIGHT:
      if (nav && sel == ROW_LEVEL)
        menu_component_intensity_inc(&s_menu, ROW_LEVEL);
      break;
    case INPUT_BTN_LEFT:
      if (nav && sel == ROW_LEVEL)
        menu_component_intensity_dec(&s_menu, ROW_LEVEL);
      break;
    case INPUT_BTN_OK:
      if (press) {
        if (sel == ROW_LOOP)
          menu_component_toggle_item(&s_menu, ROW_LOOP);
        else
          activate(sel);
      }
      break;
    case INPUT_BTN_BACK:
      if (press)
        ui_switch_screen(SCREEN_SETTINGS);
      break;
    default:
      break;
  }
}

void ui_micrec_close(void) {
  s_stop_req = true;
  if (s_status_timer != NULL) {
    lv_timer_delete(s_status_timer);
    s_status_timer = NULL;
  }
  if (s_ov_timer != NULL) {
    lv_timer_delete(s_ov_timer);
    s_ov_timer = NULL;
  }
  if (s_hide_timer != NULL) {
    lv_timer_delete(s_hide_timer);
    s_hide_timer = NULL;
  }
  s_ov = NULL;
  s_ov_dot = NULL;
  s_ov_state = NULL;
  s_ov_time = NULL;
  s_ov_db = NULL;
  s_ov_bar = NULL;
  s_scope_line = NULL;
  s_scope_line2 = NULL;
  s_status_lbl = NULL;
}

static void on_delete(lv_event_t *event) {
  if (lv_event_get_target(event) == s_screen) {
    ui_micrec_close();
    s_screen = NULL;
    memset(&s_menu, 0, sizeof(s_menu));
  }
}

void ui_micrec_open(void) {
  ui_micrec_close();
  if (s_busy) {
    ESP_LOGW(TAG, "Previous recording operation is still finishing");
    notify(NOTIFY_WARNING, "Audio is still finishing");
    ui_switch_screen(SCREEN_SETTINGS);
    return;
  }
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }
  s_ov = NULL;
  s_ov_dot = NULL;
  s_ov_state = NULL;
  s_ov_time = NULL;
  s_ov_db = NULL;
  s_ov_bar = NULL;
  s_scope_line = NULL;
  s_scope_line2 = NULL;
  s_ov_timer = NULL;
  s_state = ST_IDLE;

  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL)
    goto cleanup;

  s_menu = menu_component_create(s_screen, "Recorder", "/assets/icons/mic.bin");
  menu_component_add_intensity(&s_menu, "/assets/icons/graphic_eq.bin", "Rec Level", 3);
  menu_component_add_item(&s_menu, "/assets/icons/fiber_manual_record.bin", "Record");
  menu_component_add_item(&s_menu, "/assets/icons/play_arrow.bin", "Play");
  menu_component_add_toggle(&s_menu, "/assets/icons/repeat.bin", "Loop", false);
  menu_component_add_item(&s_menu, "/assets/icons/sd_card.bin", "Save WAV");

  if (s_menu.items_cont == NULL || s_menu.title_bar == NULL || s_menu.footer == NULL ||
      s_menu.item_count != ROW_COUNT)
    goto cleanup;
  s_status_lbl = lv_label_create(s_screen);
  if (s_status_lbl == NULL)
    goto cleanup;
  lv_obj_set_size(s_status_lbl, ui_screen_w() - 2 * STATUS_MARGIN, STATUS_HEIGHT);
  lv_label_set_long_mode(s_status_lbl, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(s_status_lbl, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(s_status_lbl, "IDLE   (no recording)");
  lv_obj_set_style_text_color(s_status_lbl, current_theme.text_main, 0);
  lv_obj_set_style_text_opa(s_status_lbl, LV_OPA_70, 0);
  lv_obj_set_style_text_font(s_status_lbl, &lv_font_montserrat_12, 0);
  lv_obj_align(s_status_lbl, LV_ALIGN_BOTTOM_MID, 0, -STATUS_MARGIN - MENU_COMP_FOOTER_H);
  refresh_status();
  layout_status(NULL);
  lv_obj_add_event_cb(s_menu.screen, layout_status, LV_EVENT_SIZE_CHANGED, NULL);

  if (s_status_timer == NULL)
    s_status_timer = lv_timer_create(micrec_tick_cb, STATUS_TICK_MS, NULL);
  if (s_status_timer == NULL)
    goto cleanup;

  lv_obj_add_event_cb(s_screen, on_delete, LV_EVENT_DELETE, NULL);
  ui_input_set_screen_handler(micrec_input, NULL);

  ui_screen_load_owned(&s_screen, s_screen);
  ESP_LOGI(TAG, "mic-rec menu opened");
  return;
cleanup:
  ui_micrec_close();
  if (s_screen != NULL) {
    lv_obj_delete(s_screen);
    s_screen = NULL;
  }
  memset(&s_menu, 0, sizeof(s_menu));
  ESP_LOGE(TAG, "Cannot allocate recorder screen");
  notify(NOTIFY_WARNING, "Recorder display unavailable");
  ui_switch_screen(SCREEN_SETTINGS);
}
