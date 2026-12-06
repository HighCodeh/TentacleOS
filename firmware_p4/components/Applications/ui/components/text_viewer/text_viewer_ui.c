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

#include "text_viewer_ui.h"

#include "esp_log.h"

#include "ui_metrics.h"

#include "ui_chrome.h"
#include "ui_theme.h"
#include "ui_scroll.h"

#define META_H     16 // "N lines · M bytes" line under the header
#define GAP        4  // vertical breathing room
#define BODY_PAD_H 10 // horizontal inset of the text
#define BODY_PAD_V 6  // vertical inset of the text
#define LINE_SPACE 4  // extra spacing between wrapped lines

static const char *TAG = "TEXT_VIEWER";

text_viewer_t text_viewer_create(lv_obj_t *parent, const char *filename) {
  text_viewer_t tv = {0};

  // Borderless full-screen surface; the chrome header/footer carry the framing so
  // the viewer matches every other screen.
  tv.screen = lv_obj_create(parent);
  if (tv.screen == NULL)
    goto cleanup;
  lv_obj_set_size(tv.screen, ui_screen_w(), ui_screen_h());
  lv_obj_align(tv.screen, LV_ALIGN_TOP_LEFT, 0, 0);
  lv_obj_remove_flag(tv.screen, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(tv.screen, current_theme.screen_base, 0);
  lv_obj_set_style_bg_opa(tv.screen, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(tv.screen, 0, 0);
  lv_obj_set_style_border_width(tv.screen, 0, 0);
  lv_obj_set_style_radius(tv.screen, 0, 0);

  ui_chrome_header(tv.screen, filename ? filename : "File", NULL);

  // Meta line (line/byte count), right-aligned just under the header.
  tv.line_label = lv_label_create(tv.screen);
  if (tv.line_label == NULL)
    goto cleanup;
  lv_label_set_text(tv.line_label, "");
  lv_obj_set_style_text_color(tv.line_label, current_theme.text_main, 0);
  lv_obj_set_style_text_opa(tv.line_label, LV_OPA_50, 0);
  lv_obj_set_style_text_font(tv.line_label, &lv_font_montserrat_12, 0);
  lv_obj_align(tv.line_label, LV_ALIGN_TOP_RIGHT, -BODY_PAD_H, UI_CHROME_HEADER_H + GAP);

  int content_y = UI_CHROME_HEADER_H + GAP + META_H + GAP;
  int content_h = ui_screen_h() - content_y - UI_CHROME_FOOTER_H - GAP;

  // Scrollable body: borderless, themed thin scrollbar, and NO elastic/momentum
  // so a button scroll clamps hard at the content bounds (no runaway scrolling).
  tv.text_area = lv_obj_create(tv.screen);
  if (tv.text_area == NULL)
    goto cleanup;
  lv_obj_set_size(tv.text_area, ui_screen_w(), content_h);
  lv_obj_align(tv.text_area, LV_ALIGN_TOP_LEFT, 0, content_y);
  lv_obj_set_style_bg_opa(tv.text_area, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(tv.text_area, 0, 0);
  lv_obj_set_style_radius(tv.text_area, 0, 0);
  lv_obj_set_style_pad_hor(tv.text_area, BODY_PAD_H, 0);
  lv_obj_set_style_pad_ver(tv.text_area, BODY_PAD_V, 0);
  ui_scroll_vertical(tv.text_area);

  ui_chrome_footer(tv.screen, LV_SYMBOL_UP LV_SYMBOL_DOWN "  Scroll      BACK  Close");

  return tv;

cleanup:
  ESP_LOGE(TAG, "Cannot create text viewer");
  if (tv.screen != NULL)
    lv_obj_delete(tv.screen);
  return (text_viewer_t){0};
}

void text_viewer_set_text(text_viewer_t *tv, const char *text) {
  if (!tv || !tv->text_area)
    return;

  lv_obj_clean(tv->text_area);

  lv_obj_t *lbl = lv_label_create(tv->text_area);
  if (lbl == NULL) {
    ESP_LOGE(TAG, "Cannot create text label");
    return;
  }
  lv_label_set_text(lbl, text ? text : "");
  lv_obj_set_style_text_color(lbl, current_theme.text_main, 0);
  lv_obj_set_style_text_font(lbl, &lv_font_montserrat_12, 0);
  lv_obj_set_width(lbl, ui_screen_w() - BODY_PAD_H * 2 - UI_SCROLL_GUTTER);
  lv_label_set_long_mode(lbl, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_line_space(lbl, LINE_SPACE, 0);

  if (tv->line_label) {
    int lines = 1;
    int len = 0;
    for (const char *p = text ? text : ""; *p; p++) {
      if (*p == '\n')
        lines++;
      len++;
    }
    if (len < 1024) {
      lv_label_set_text_fmt(tv->line_label, "%d lines  |  %d bytes", lines, len);
    } else {
      lv_label_set_text_fmt(tv->line_label, "%d lines  |  %.1f KB", lines, len / 1024.0f);
    }
  }

  lv_obj_scroll_to_y(tv->text_area, 0, LV_ANIM_OFF);
}
