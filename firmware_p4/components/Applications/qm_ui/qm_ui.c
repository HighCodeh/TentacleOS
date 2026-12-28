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

#include "qm_ui.h"
#include "qm_assets.h"
#include <stdio.h>
#include <time.h>
#include <string.h>
#define QM_UI_WIDTH         240
#define QM_UI_HEIGHT        320
#define QM_UI_PAGES         7
#define QM_UI_BACKGROUND    s_palette.background
#define QM_UI_SURFACE       s_palette.surface
#define QM_UI_GOLD          s_palette.accent
#define QM_UI_CREAM         s_palette.text
#define QM_UI_MUTED         s_palette.muted
#define QM_UI_RULE          s_palette.rule
#define QM_UI_WARNING       s_palette.warning
#define QM_UI_HEADER_HEIGHT 49
#define QM_UI_STATUS_Y      50
#define QM_UI_BODY_Y        99
#define QM_UI_FOOTER_Y      284
#define QM_UI_BODY_HEIGHT   176
static qm_ui_palette_t s_palette = {
    0x080808, 0x191814, 0xf5b301, 0xf7edce, 0xb6b3a9, 0x4b4030, 0xff8c42};
static unsigned s_page_count = QM_UI_PAGES;
#define QM_HOME_ITEMS        8U
#define QM_HOME_BODY_Y       77
#define QM_HOME_BODY_HEIGHT  199
#define QM_HOME_CARD_HEIGHT  46
#define QM_HOME_ROW_PITCH    51
#define QM_MENU_RADIUS       8
#define QM_MENU_BORDER       1
#define QM_MENU_COLUMNS      2
#define QM_MENU_MARGIN       12
#define QM_MENU_COLUMN_PITCH 112
#define QM_MENU_CARD_WIDTH   104
#define QM_MENU_LABEL_WIDTH  88
#define QM_HOME_ICON_Y       4
#define QM_HOME_LABEL_Y      25
#define QM_SETTINGS_ITEMS    5U
#define QM_MENU_VISIBLE      4U
#define QM_EDITOR_COLUMNS    10U
#define QM_EDITOR_LETTERS    40U
#define QM_EDITOR_CONTROLS   5U
#define QM_ALERT_NOTICE_MS   6000U
static bool s_failed, s_stock, s_drive_tabs, s_key_clear;
static unsigned s_home_selection, s_settings_selection, s_key_selection, s_radio_selection;
static unsigned s_editor_cursor, s_editor_map;
static unsigned s_theme, s_theme_selection;
static unsigned s_node_selection, s_core_selection;
static qm_node_view_t s_node;
static qm_ui_node_cb_t s_node_action;
void qm_ui_node_handler(qm_ui_node_cb_t cb) {
  s_node_action = cb;
}
void qm_ui_node_status(const qm_node_view_t *view) {
  if (view)
    s_node = *view;
}
static qm_ui_theme_cb_t s_theme_save;
static bool s_theme_error;
void qm_ui_theme_handler(qm_ui_theme_cb_t callback) {
  s_theme_save = callback;
}
void qm_ui_theme_status(unsigned theme) {
  if (theme < QM_THEME_COUNT)
    s_theme = theme;
}
static uint32_t s_notice_id, s_notice_until;
static char s_key_draft[QM_KEY_MAX_BYTES + 1U], s_key_note[64];
static qm_credentials_status_t s_credentials;
static qm_ui_key_save_cb_t s_key_save;
static qm_ui_upload_cb_t s_upload_action;
static qm_upload_view_t s_upload;
static qm_log_entry_t s_log;
static unsigned s_log_selection, s_upload_site;
static bool s_upload_confirm;
void qm_ui_upload_handler(qm_ui_upload_cb_t callback) {
  s_upload_action = callback;
}
void qm_ui_upload_status(const qm_upload_view_t *view) {
  if (view) {
    s_upload = *view;
    if (s_log_selection >= s_upload.count)
      s_log_selection = 0;
  }
}

static lv_obj_t *s_subtitle, *s_activity;
static lv_obj_t *s_tiles[QM_HOME_ITEMS], *s_tile_labels[QM_HOME_ITEMS];
static lv_obj_t *s_key_labels[QM_EDITOR_LETTERS + QM_EDITOR_CONTROLS];
static const char *const HOME_NAMES[QM_HOME_ITEMS] = {
    "Wardrive", "Recon", "Logs", "Radio", "Hardware", "Settings", "Stats", "Node"};
static const char *const HOME_ICONS[QM_HOME_ITEMS] = {LV_SYMBOL_GPS,
                                                      LV_SYMBOL_BELL,
                                                      LV_SYMBOL_DIRECTORY,
                                                      LV_SYMBOL_WIFI,
                                                      LV_SYMBOL_USB,
                                                      LV_SYMBOL_SETTINGS,
                                                      LV_SYMBOL_BARS,
                                                      LV_SYMBOL_BLUETOOTH};
static const qm_page_t HOME_PAGES[QM_HOME_ITEMS] = {QM_PAGE_WARDRIVE,
                                                    QM_PAGE_RECON,
                                                    QM_PAGE_LOGS,
                                                    QM_PAGE_RADIO,
                                                    QM_PAGE_HARDWARE,
                                                    QM_PAGE_SETTINGS,
                                                    QM_PAGE_STATS,
                                                    QM_PAGE_NODE};
static const char *const EDITOR_MAPS[] = {"1234567890qwertyuiopasdfghjkl_zxcvbnm-./",
                                          "1234567890QWERTYUIOPASDFGHJKL_ZXCVBNM-./",
                                          "!@#$%^&*()_+-=[]{};:'\"\\|,.<>/?`~=0123456789"};
static const char *const EDITOR_CONTROLS[] = {"abc", "ABC", "#+=", "Del", "Save"};
static lv_obj_t *s_screen, *s_body, *s_page_title, *s_footer, *s_boot, *s_sound;
static lv_obj_t *s_status[4];
static lv_obj_t *s_rows[10], *s_bars[QM_SDR_BINS];
static qm_snapshot_t s_view;
static qm_ui_action_cb_t s_action;
static uint32_t s_boot_started, s_selected_alert_id;
static unsigned s_page, s_selection;
static unsigned s_sdr_selection;
static bool s_booting, s_simulated, s_confirm;
static const char *PAGE_NAMES[] = {"WARDRIVE",
                                   "DEVICES",
                                   "RECON",
                                   "HARDWARE",
                                   "SETTINGS",
                                   "LORA",
                                   "RTL-SDR",
                                   "HOME",
                                   "LOGS",
                                   "RADIO",
                                   "STATS",
                                   "NODE",
                                   "KEYS",
                                   "EDIT KEY",
                                   "UPLOAD",
                                   "SDR CONTROLS",
                                   "THEMES",
                                   "NODE MODE"};

static lv_obj_t *
label(lv_obj_t *parent, int x, int y, int width, const lv_font_t *font, uint32_t color) {
  lv_obj_t *object = lv_label_create(parent);
  if (object == NULL) {
    s_failed = true;
    return NULL;
  }
  lv_obj_set_pos(object, x, y);
  lv_obj_set_width(object, width);
  lv_obj_set_height(object, font->line_height);
  lv_label_set_long_mode(object, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_font(object, font, 0);
  lv_obj_set_style_text_color(object, lv_color_hex(color), 0);
  lv_label_set_text(object, "");
  return object;
}
static lv_obj_t *box(lv_obj_t *parent, int x, int y, int width, int height, uint32_t color) {
  lv_obj_t *object = lv_obj_create(parent);
  if (object == NULL) {
    s_failed = true;
    return NULL;
  }
  lv_obj_remove_style_all(object);
  lv_obj_set_pos(object, x, y);
  lv_obj_set_size(object, width, height);
  lv_obj_set_style_bg_color(object, lv_color_hex(color), 0);
  lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
  lv_obj_remove_flag(object, LV_OBJ_FLAG_SCROLLABLE);
  return object;
}
static void text(lv_obj_t *object, const char *value) {
  if (object == NULL)
    return;
  if (strcmp(lv_label_get_text(object), value) != 0)
    lv_label_set_text(object, value);
}
static void build_page(void) {
  if (s_body != NULL)
    lv_obj_delete(s_body);
  memset(s_rows, 0, sizeof(s_rows));
  memset(s_bars, 0, sizeof(s_bars));
  memset(s_tiles, 0, sizeof(s_tiles));
  memset(s_tile_labels, 0, sizeof(s_tile_labels));
  memset(s_key_labels, 0, sizeof(s_key_labels));
  bool is_home = s_stock && s_page == QM_PAGE_HOME && !s_confirm;
  if (is_home) {
    lv_obj_add_flag(s_page_title, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_sound, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_remove_flag(s_page_title, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_sound, LV_OBJ_FLAG_HIDDEN);
  }
  s_body = box(s_screen,
               0,
               is_home ? QM_HOME_BODY_Y : QM_UI_BODY_Y,
               QM_UI_WIDTH,
               is_home ? QM_HOME_BODY_HEIGHT : QM_UI_BODY_HEIGHT,
               QM_UI_BACKGROUND);
  if (s_body == NULL)
    return;
  if (s_stock && s_page == QM_PAGE_HOME && !s_confirm) {
    for (unsigned i = 0; i < QM_HOME_ITEMS; i++) {
      s_tiles[i] = box(s_body,
                       QM_MENU_MARGIN + (i % QM_MENU_COLUMNS) * QM_MENU_COLUMN_PITCH,
                       (i / QM_MENU_COLUMNS) * QM_HOME_ROW_PITCH,
                       QM_MENU_CARD_WIDTH,
                       QM_HOME_CARD_HEIGHT,
                       QM_UI_SURFACE);
      if (s_tiles[i] == NULL)
        return;
      lv_obj_set_style_radius(s_tiles[i], QM_MENU_RADIUS, 0);
      lv_obj_set_style_border_width(s_tiles[i], QM_MENU_BORDER, 0);
      s_tile_labels[i] = label(s_tiles[i],
                               QM_MENU_RADIUS,
                               QM_HOME_LABEL_Y,
                               QM_MENU_LABEL_WIDTH,
                               &lv_font_montserrat_14,
                               QM_UI_CREAM);
      s_rows[i] = label(s_tiles[i],
                        QM_MENU_RADIUS,
                        QM_HOME_ICON_Y,
                        QM_MENU_LABEL_WIDTH,
                        &lv_font_montserrat_16,
                        QM_UI_MUTED);
      if (s_failed)
        return;
      lv_obj_set_style_text_align(s_tile_labels[i], LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_set_style_text_align(s_rows[i], LV_TEXT_ALIGN_CENTER, 0);
      text(s_tile_labels[i], HOME_NAMES[i]);
      text(s_rows[i], HOME_ICONS[i]);
    }
  } else if (s_stock && !s_confirm &&
             (s_page == QM_PAGE_SETTINGS || s_page == QM_PAGE_THEMES ||
              s_page == QM_PAGE_SDR_SETTINGS ||
              (s_page == QM_PAGE_KEYS && !s_key_clear && s_credentials.available))) {
    for (unsigned i = 0; i < QM_MENU_VISIBLE; i++) {
      s_tiles[i] = box(s_body, 12, i * 44, 216, 40, QM_UI_SURFACE);
      if (s_tiles[i] == NULL)
        return;
      lv_obj_set_style_radius(s_tiles[i], QM_MENU_RADIUS, 0);
      lv_obj_set_style_border_width(s_tiles[i], QM_MENU_BORDER, 0);
      s_rows[i * 2] = label(s_tiles[i], 10, 3, 196, &lv_font_montserrat_14, QM_UI_CREAM);
      s_rows[i * 2 + 1] = label(s_tiles[i], 10, 23, 196, &lv_font_montserrat_12, QM_UI_MUTED);
    }
  } else if (s_stock && (s_page == QM_PAGE_RADIO || s_page == QM_PAGE_NODE) && !s_confirm) {
    for (unsigned i = 0; i < 2; i++) {
      s_tiles[i] = box(s_body, 12, i * 66, 216, 58, QM_UI_SURFACE);
      if (!s_tiles[i])
        return;
      lv_obj_set_style_radius(s_tiles[i], QM_MENU_RADIUS, 0);
      lv_obj_set_style_border_width(s_tiles[i], QM_MENU_BORDER, 0);
      s_rows[i * 2] = label(s_tiles[i],
                            s_page == QM_PAGE_NODE ? 60 : 10,
                            8,
                            s_page == QM_PAGE_NODE ? 146 : 196,
                            &lv_font_montserrat_14,
                            QM_UI_CREAM);
      s_rows[i * 2 + 1] = label(s_tiles[i],
                                s_page == QM_PAGE_NODE ? 60 : 10,
                                32,
                                s_page == QM_PAGE_NODE ? 146 : 196,
                                &lv_font_montserrat_12,
                                QM_UI_MUTED);
    }
    if (s_page == QM_PAGE_NODE) {
      const lv_image_dsc_t *logos[] = {&qm_jcmk_image, &qm_biscuitshop_image};
      for (unsigned i = 0; i < 2; i++) {
        lv_obj_t *logo = lv_image_create(s_tiles[i]);
        if (!logo) {
          s_failed = true;
          return;
        }
        lv_image_set_src(logo, logos[i]);
        lv_image_set_pivot(logo, 0, 0);
        lv_image_set_scale(logo, 40U * 256U / logos[i]->header.w);
        lv_obj_set_pos(logo, 10, 9);
        lv_obj_set_style_image_recolor(logo, lv_color_hex(QM_UI_GOLD), 0);
        lv_obj_set_style_image_recolor_opa(logo, LV_OPA_COVER, 0);
      }
    }
    s_rows[4] = label(s_body, 12, 141, 216, &lv_font_montserrat_12, QM_UI_MUTED);
    s_rows[5] = label(s_body, 12, 159, 216, &lv_font_montserrat_12, QM_UI_MUTED);
  } else if (s_stock && s_page == QM_PAGE_LOGS && !s_confirm) {
    for (unsigned i = 0; i < QM_LOG_PAGE_SIZE; i++) {
      s_tiles[i] = box(s_body, 12, i * 44, 216, 40, QM_UI_SURFACE);
      if (!s_tiles[i])
        return;
      lv_obj_set_style_radius(s_tiles[i], QM_MENU_RADIUS, 0);
      lv_obj_set_style_border_width(s_tiles[i], QM_MENU_BORDER, 0);
      s_rows[i * 2] = label(s_tiles[i], 10, 3, 196, &lv_font_montserrat_14, QM_UI_CREAM);
      s_rows[i * 2 + 1] = label(s_tiles[i], 10, 23, 196, &lv_font_montserrat_12, QM_UI_MUTED);
    }
  } else if (s_stock && s_page == QM_PAGE_UPLOAD && !s_confirm) {
    const int positions[] = {0, 23, 49, 90, 113, 136, 160, 160};
    for (unsigned i = 0; i < 8; i++)
      s_rows[i] =
          label(s_body,
                12,
                positions[i],
                216,
                i == 0 || i == 2 || i == 3 ? &lv_font_montserrat_14 : &lv_font_montserrat_12,
                QM_UI_CREAM);
    if (s_failed)
      return;
    lv_obj_set_style_text_color(s_rows[2], lv_color_hex(QM_UI_GOLD), 0);
    s_bars[0] = box(s_body, 12, 77, 216, 4, QM_UI_RULE);
    s_bars[1] = box(s_body, 12, 77, 1, 4, QM_UI_GOLD);
    lv_obj_add_flag(s_rows[7], LV_OBJ_FLAG_HIDDEN);
  } else if (s_stock && s_page == QM_PAGE_KEY_EDITOR) {
    s_rows[0] = label(s_body, 12, 0, 216, &lv_font_montserrat_14, QM_UI_CREAM);
    s_rows[1] = label(s_body, 12, 23, 216, &lv_font_montserrat_12, QM_UI_MUTED);
    for (unsigned i = 0; i < QM_EDITOR_LETTERS + QM_EDITOR_CONTROLS; i++) {
      bool control = i >= QM_EDITOR_LETTERS;
      int x = control ? 12 + (i - QM_EDITOR_LETTERS) * 44 : 12 + (i % QM_EDITOR_COLUMNS) * 22;
      int y = control ? 145 : 46 + (i / QM_EDITOR_COLUMNS) * 24;
      s_key_labels[i] = label(s_body, x, y, control ? 40 : 18, &lv_font_montserrat_14, QM_UI_CREAM);
      if (s_key_labels[i] == NULL)
        return;
      lv_obj_set_height(s_key_labels[i], 20);
      lv_obj_set_style_text_align(s_key_labels[i], LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_set_style_radius(s_key_labels[i], 3, 0);
      lv_obj_set_style_bg_opa(s_key_labels[i], LV_OPA_COVER, 0);
    }
  } else if (s_page == 0 && !s_confirm) {
    s_rows[0] = label(s_body, 12, 0, 216, &lv_font_montserrat_12, QM_UI_CREAM);
    for (unsigned i = 0; i < 2; i++) {
      lv_obj_t *card = box(s_body, 12 + i * 112, 22, 104, 60, QM_UI_SURFACE);
      if (card == NULL)
        return;
      lv_obj_set_style_radius(card, 6, 0);
      lv_obj_set_style_border_width(card, 1, 0);
      lv_obj_set_style_border_color(card, lv_color_hex(QM_UI_RULE), 0);
    }
    s_rows[1] = label(s_body, 22, 26, 84, &lv_font_montserrat_24, QM_UI_GOLD);
    s_rows[2] = label(s_body, 134, 26, 84, &lv_font_montserrat_24, QM_UI_CREAM);
    s_rows[3] = label(s_body, 22, 58, 84, &lv_font_montserrat_12, QM_UI_MUTED);
    s_rows[4] = label(s_body, 134, 58, 84, &lv_font_montserrat_12, QM_UI_MUTED);
    s_rows[5] = label(s_body, 12, 89, 216, &lv_font_montserrat_12, QM_UI_CREAM);
    lv_obj_t *card = box(s_body, 12, 110, 216, 65, QM_UI_SURFACE);
    if (card == NULL)
      return;
    lv_obj_set_style_radius(card, 6, 0);
    box(s_body, 12, 116, 3, 53, QM_UI_GOLD);
    s_rows[6] = label(s_body, 23, 117, 194, &lv_font_montserrat_14, QM_UI_GOLD);
    s_rows[7] = label(s_body, 23, 139, 194, &lv_font_montserrat_12, QM_UI_CREAM);
    s_rows[8] = label(s_body, 23, 156, 194, &lv_font_montserrat_12, QM_UI_MUTED);
  } else {
    if (s_page == QM_PAGE_SDR && !s_confirm) {
      lv_obj_t *card = box(s_body, 12, 43, 216, 91, QM_UI_SURFACE);
      if (card == NULL)
        return;
      lv_obj_set_style_radius(card, QM_MENU_RADIUS, 0);
      lv_obj_set_style_border_width(card, QM_MENU_BORDER, 0);
      lv_obj_set_style_border_color(card, lv_color_hex(QM_UI_RULE), 0);
    }
    for (unsigned i = 0; i < 8; i++)
      s_rows[i] = label(s_body,
                        12,
                        (int)i * 22,
                        216,
                        &lv_font_montserrat_14,
                        i % 2 == 0 ? QM_UI_CREAM : QM_UI_MUTED);
    if (s_failed)
      return;
    if (s_page == QM_PAGE_NODE_STATUS && !s_confirm) {
      for (unsigned i = 1; i < 8; i++)
        lv_obj_set_style_text_font(s_rows[i], &lv_font_montserrat_12, 0);
      lv_label_set_long_mode(s_rows[3], LV_LABEL_LONG_WRAP);
      lv_obj_set_height(s_rows[3], 40);
    }
    if (s_page == 5 && !s_confirm) {
      for (unsigned i = 1; i < 8; i++)
        lv_obj_set_style_text_font(s_rows[i], &lv_font_montserrat_12, 0);
    }
    if (s_page == 6 && !s_confirm) {
      const int positions[] = {0, 22, 51, 75, 96, 114, 142, 162};
      for (unsigned i = 0; i < 8; i++) {
        lv_obj_set_y(s_rows[i], positions[i]);
        if (i >= 2 && i <= 5) {
          lv_obj_set_x(s_rows[i], 22);
          lv_obj_set_width(s_rows[i], 196);
        }
      }
      for (unsigned i = 0; i < QM_SDR_BINS; i++)
        s_bars[i] = box(s_body, 24 + i * 3, 115, 2, 1, QM_UI_GOLD);
      for (unsigned i = 1; i < 8; i++)
        lv_obj_set_style_text_font(s_rows[i], &lv_font_montserrat_12, 0);
    }
    if (s_page == 2 && !s_confirm) {
      const int positions[] = {0, 25, 47, 69, 119, 141, 160, 160};
      for (unsigned i = 0; i < 8; i++) {
        lv_obj_set_y(s_rows[i], positions[i]);
        lv_obj_set_height(s_rows[i], i == 0 ? 18 : i == 1 ? 14 : 12);
        lv_obj_set_style_text_font(s_rows[i],
                                   i == 0   ? &lv_font_montserrat_16
                                   : i == 1 ? &lv_font_montserrat_14
                                            : &lv_font_montserrat_12,
                                   0);
      }
      lv_obj_set_style_text_color(s_rows[0], lv_color_hex(QM_UI_GOLD), 0);
      lv_label_set_long_mode(s_rows[3], LV_LABEL_LONG_WRAP);
      lv_obj_set_height(s_rows[3], 44);
      lv_obj_add_flag(s_rows[7], LV_OBJ_FLAG_HIDDEN);
    }
  }
}
static void finish_boot(void) {
  if (s_boot != NULL)
    lv_obj_delete(s_boot);
  s_boot = NULL;
  s_booting = false;
  lv_obj_remove_flag(s_screen, LV_OBJ_FLAG_HIDDEN);
}
void qm_ui_init(qm_ui_action_cb_t action, bool simulated) {
  s_failed = false;
  s_action = action;
  s_simulated = simulated;
  s_page = s_stock ? QM_PAGE_HOME : QM_PAGE_WARDRIVE;
  s_selection = s_home_selection = s_settings_selection = s_key_selection = 0;
  s_sdr_selection = 0;
  s_node_selection = s_core_selection = 0;
  s_theme_selection = s_theme;
  s_theme_error = false;
  s_editor_cursor = s_editor_map = 0;
  s_log_selection = s_upload_site = 0;
  s_upload_confirm = false;
  memset(&s_log, 0, sizeof(s_log));
  s_drive_tabs = s_key_clear = false;
  s_notice_id = s_notice_until = 0;
  s_key_note[0] = 0;
  qm_credentials_wipe(s_key_draft, sizeof(s_key_draft));
  s_selected_alert_id = 0;
  s_confirm = false;
  memset(&s_view, 0, sizeof(s_view));
  s_screen = box(lv_screen_active(), 0, 0, QM_UI_WIDTH, QM_UI_HEIGHT, QM_UI_BACKGROUND);
  if (s_screen == NULL)
    return;
  lv_obj_t *logo = lv_image_create(s_screen);
  if (logo == NULL) {
    s_failed = true;
    return;
  }
  lv_image_set_src(logo, &qm_spyglass_image);
  lv_obj_set_size(logo, 72, 72);
  lv_image_set_scale(logo, 114);
  lv_image_set_pivot(logo, 0, 0);
  lv_obj_set_pos(logo, 10, 8);
  lv_obj_t *title = label(s_screen, 52, 9, 183, &lv_font_montserrat_16, QM_UI_GOLD);
  text(title, "QUARTERMASTER");
  lv_obj_t *subtitle = label(s_screen, 53, 30, 180, &lv_font_montserrat_12, QM_UI_MUTED);
  s_subtitle = subtitle;
  text(subtitle, simulated ? "HIGHBOY  /  SIMULATOR" : "HIGHBOY");
  box(s_screen, 12, QM_UI_HEADER_HEIGHT, 216, 1, QM_UI_RULE);
  const int status_x[] = {12, 76, 120, 182};
  const int status_w[] = {64, 44, 62, 46};
  for (unsigned i = 0; i < 4; i++)
    s_status[i] = label(s_screen,
                        status_x[i],
                        QM_UI_STATUS_Y + 8,
                        status_w[i],
                        &lv_font_montserrat_12,
                        QM_UI_CREAM);
  s_page_title = label(s_screen, 12, 79, 124, &lv_font_montserrat_12, QM_UI_GOLD);
  s_sound = label(s_screen, 137, 79, 91, &lv_font_montserrat_12, QM_UI_MUTED);
  if (s_failed)
    return;
  lv_obj_set_style_text_align(s_sound, LV_TEXT_ALIGN_RIGHT, 0);
  box(s_screen, 12, 278, 216, 1, QM_UI_RULE);
  s_footer = label(s_screen, 12, QM_UI_FOOTER_Y, 216, &lv_font_montserrat_12, QM_UI_CREAM);
  if (s_failed)
    return;
  lv_label_set_long_mode(s_footer, LV_LABEL_LONG_WRAP);
  lv_obj_set_height(s_footer, s_stock ? 14 : 32);
  s_activity = s_stock ? label(s_screen, 12, 302, 216, &lv_font_montserrat_12, QM_UI_MUTED) : NULL;
  build_page();
  if (s_failed)
    return;
  lv_obj_add_flag(s_screen, LV_OBJ_FLAG_HIDDEN);
  s_boot = box(lv_screen_active(), 0, 0, QM_UI_WIDTH, QM_UI_HEIGHT, QM_UI_BACKGROUND);
  if (s_boot == NULL)
    return;
  logo = lv_image_create(s_boot);
  if (logo == NULL) {
    s_failed = true;
    return;
  }
  lv_image_set_src(logo, &qm_spyglass_image);
  lv_obj_set_pos(logo, 84, 20);
  lv_obj_t *animation = lv_gif_create(s_boot);
  if (animation == NULL) {
    s_failed = true;
    return;
  }
#ifdef QM_STOCK_APP
  lv_gif_set_src(animation, "A:assets/quartermaster/boot.gif");
#else
  lv_gif_set_src(animation, &qm_boot_image);
#endif
  lv_obj_set_pos(animation, 0, 111);
  if (!lv_gif_is_loaded(animation)) {
    lv_obj_t *missing = label(s_boot, 12, 174, 216, &lv_font_montserrat_12, QM_UI_CREAM);
    if (missing == NULL)
      return;
    text(missing, "Install matching P4 assets\nfor the boot animation");
    lv_obj_set_style_text_align(missing, LV_TEXT_ALIGN_CENTER, 0);
  }
  title = label(s_boot, 10, 256, 220, &lv_font_montserrat_16, QM_UI_GOLD);
  if (s_failed)
    return;
  lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
  text(title, "QUARTERMASTER");
  subtitle = label(s_boot, 10, 284, 220, &lv_font_montserrat_12, QM_UI_CREAM);
  if (s_failed)
    return;
  lv_obj_set_style_text_align(subtitle, LV_TEXT_ALIGN_CENTER, 0);
  text(subtitle, "HIGHBOY");
  s_boot_started = lv_tick_get();
  s_booting = true;
}

void qm_ui_credentials(const qm_credentials_status_t *status) {
  if (status != NULL)
    s_credentials = *status;
}
void qm_ui_key_handler(qm_ui_key_save_cb_t callback) {
  s_key_save = callback;
}
bool qm_ui_is_home(void) {
  return s_stock && s_page == QM_PAGE_HOME;
}
bool qm_ui_is_editing(void) {
  return s_stock && s_page == QM_PAGE_KEY_EDITOR;
}
void qm_ui_open_page(qm_page_t page) {
  if (page == QM_PAGE_THEMES)
    s_theme_selection = s_theme;
  if (!s_stock || (unsigned)page >= QM_PAGE_COUNT || page == QM_PAGE_KEY_EDITOR || s_confirm ||
      s_booting)
    return;
  qm_credentials_wipe(s_key_draft, sizeof(s_key_draft));
  s_key_clear = false;
  s_page = page;
  if (page == QM_PAGE_LOGS && !s_upload.busy && s_upload_action) {
    s_log_selection = 0;
    s_upload_action(QM_UPLOAD_LIST_ACTION, 0, 0);
  }
  s_drive_tabs = page == QM_PAGE_WARDRIVE || page == QM_PAGE_DEVICES;
  build_page();
  if ((page == QM_PAGE_KEYS || page == QM_PAGE_SETTINGS) && s_action != NULL)
    s_action(QM_ACTION_KEYS_REFRESH);
}
void qm_ui_request_stop(void) {
  if (!s_view.running || s_view.finishing || s_booting)
    return;
  s_confirm = true;
  build_page();
}
bool qm_ui_keyboard_text(const char *value) {
  if (!qm_ui_is_editing() || value == NULL)
    return false;
  size_t count = strlen(value), length = strlen(s_key_draft);
  if (count > QM_KEY_MAX_BYTES - length ||
      !qm_credentials_valid((qm_credential_t)s_key_selection, value, count)) {
    snprintf(s_key_note, sizeof(s_key_note), "Use 1-256 visible characters");
    return false;
  }
  memcpy(s_key_draft + length, value, count + 1);
  s_key_note[0] = 0;
  return true;
}
void qm_ui_keyboard_backspace(void) {
  if (!qm_ui_is_editing())
    return;
  size_t length = strlen(s_key_draft);
  if (length)
    s_key_draft[length - 1] = 0;
}
static void save_key(bool clear) {
  size_t length = clear ? 0 : strlen(s_key_draft);
  if (!clear && length == 0) {
    snprintf(s_key_note, sizeof(s_key_note), "Enter a key or Back to cancel");
    return;
  }
  bool saved = s_key_save != NULL &&
               s_key_save((qm_credential_t)s_key_selection, clear ? "" : s_key_draft, length);
  if (saved) {
    qm_credentials_wipe(s_key_draft, sizeof(s_key_draft));
    snprintf(s_key_note,
             sizeof(s_key_note),
             "%s",
             clear ? "Key removed" : "Key saved; not tested online");
    s_page = QM_PAGE_KEYS;
    s_key_clear = false;
    build_page();
    if (s_action != NULL)
      s_action(QM_ACTION_KEYS_REFRESH);
  } else {
    snprintf(s_key_note, sizeof(s_key_note), "Save failed; previous key may remain");
  }
}
void qm_ui_keyboard_save(void) {
  if (qm_ui_is_editing())
    save_key(false);
}
static void editor_key(qm_key_t key) {
  if (key == QM_KEY_BACK) {
    qm_credentials_wipe(s_key_draft, sizeof(s_key_draft));
    s_key_note[0] = 0;
    s_page = QM_PAGE_KEYS;
    build_page();
    return;
  }
  if (key == QM_KEY_LEFT || key == QM_KEY_RIGHT)
    s_editor_cursor = (s_editor_cursor + (key == QM_KEY_RIGHT ? 1 : 44)) % 45;
  else if (key == QM_KEY_DOWN) {
    if (s_editor_cursor >= 40)
      s_editor_cursor = (s_editor_cursor - 40) * 2;
    else if (s_editor_cursor >= 30)
      s_editor_cursor = 40 + (s_editor_cursor - 30) / 2;
    else
      s_editor_cursor += 10;
  } else if (key == QM_KEY_UP) {
    if (s_editor_cursor >= 40)
      s_editor_cursor = 30 + (s_editor_cursor - 40) * 2;
    else if (s_editor_cursor < 10)
      s_editor_cursor = 40 + s_editor_cursor / 2;
    else
      s_editor_cursor -= 10;
  } else if (key == QM_KEY_OK) {
    if (s_editor_cursor < QM_EDITOR_LETTERS) {
      size_t length = strlen(EDITOR_MAPS[s_editor_map]);
      if (s_editor_cursor < length) {
        char letter[2] = {EDITOR_MAPS[s_editor_map][s_editor_cursor], 0};
        qm_ui_keyboard_text(letter);
      }
    } else if (s_editor_cursor < 43)
      s_editor_map = s_editor_cursor - 40;
    else if (s_editor_cursor == 43)
      qm_ui_keyboard_backspace();
    else
      qm_ui_keyboard_save();
  }
}
static bool menu_key(qm_key_t key) {
  if (!s_stock)
    return false;
  if (qm_ui_is_editing()) {
    editor_key(key);
    return true;
  }
  if (s_page == QM_PAGE_KEYS && s_key_clear) {
    if (key == QM_KEY_BACK) {
      s_key_clear = false;
      build_page();
    } else if (key == QM_KEY_OK)
      save_key(true);
    return true;
  }
  if (s_page == QM_PAGE_UPLOAD) {
    bool active = s_upload.busy && !s_upload.listing;
    if (key == QM_KEY_BACK) {
      if (s_upload_confirm)
        s_upload_confirm = false;
      else
        qm_ui_open_page(QM_PAGE_LOGS);
    } else if (key == QM_KEY_OK && s_upload_action) {
      if (active)
        s_upload_action(QM_UPLOAD_CANCEL_ACTION, 0, 0);
      else if (s_upload_confirm) {
        s_upload_confirm = false;
        s_upload_action(QM_UPLOAD_START_ACTION, s_log.id, s_upload_site);
      } else
        s_upload_confirm = true;
    } else if (!active && !s_upload_confirm &&
               (key == QM_KEY_LEFT || key == QM_KEY_RIGHT || key == QM_KEY_UP ||
                key == QM_KEY_DOWN))
      s_upload_site =
          (s_upload_site + ((key == QM_KEY_RIGHT || key == QM_KEY_DOWN) ? 1 : QM_SITE_COUNT - 1)) %
          QM_SITE_COUNT;
    return true;
  }
  if (key == QM_KEY_BACK) {
    qm_ui_open_page(s_page == QM_PAGE_SDR_SETTINGS                         ? QM_PAGE_SDR
                    : s_page == QM_PAGE_NODE_STATUS                        ? QM_PAGE_NODE
                    : (s_page == QM_PAGE_KEYS || s_page == QM_PAGE_THEMES) ? QM_PAGE_SETTINGS
                    : (s_page == QM_PAGE_LORA || s_page == QM_PAGE_SDR)    ? QM_PAGE_RADIO
                                                                           : QM_PAGE_HOME);
    return true;
  }
  if (s_page == QM_PAGE_HOME) {
    if (key == QM_KEY_OK)
      qm_ui_open_page(HOME_PAGES[s_home_selection]);
    else
      s_home_selection = (s_home_selection + (key == QM_KEY_UP     ? 6
                                              : key == QM_KEY_DOWN ? 2
                                              : key == QM_KEY_LEFT ? 7
                                                                   : 1)) %
                         QM_HOME_ITEMS;
    return true;
  }
  if (s_page == QM_PAGE_SETTINGS) {
    if (key == QM_KEY_UP || key == QM_KEY_DOWN)
      s_settings_selection =
          (s_settings_selection + (key == QM_KEY_DOWN ? 1 : QM_SETTINGS_ITEMS - 1)) %
          QM_SETTINGS_ITEMS;
    else if (key == QM_KEY_OK) {
      if (s_settings_selection == 0)
        qm_ui_open_page(QM_PAGE_KEYS);
      else if (s_settings_selection == 1 && s_action != NULL && !s_view.running &&
               !s_view.finishing)
        s_action(QM_ACTION_BAUD);
      else if (s_settings_selection == 2 && s_action != NULL)
        s_action(QM_ACTION_QUIET);
      else if (s_settings_selection == 3)
        qm_ui_open_page(QM_PAGE_LOGS);
      else if (s_settings_selection == 4) {
        s_theme_selection = s_theme;
        qm_ui_open_page(QM_PAGE_THEMES);
      }
    }
    return true;
  }
  if (s_page == QM_PAGE_NODE) {
    if (key == QM_KEY_UP || key == QM_KEY_DOWN)
      s_node_selection ^= 1;
    else if (key == QM_KEY_OK) {
      s_core_selection = 0;
      qm_ui_open_page(QM_PAGE_NODE_STATUS);
    }
    return true;
  }
  if (s_page == QM_PAGE_NODE_STATUS) {
    if (key == QM_KEY_UP || key == QM_KEY_DOWN) {
      if (s_node.count)
        s_core_selection =
            (s_core_selection + (key == QM_KEY_DOWN ? 1 : s_node.count - 1)) % s_node.count;
    } else if (s_node_action) {
      if (key == QM_KEY_LEFT && s_node.active)
        s_node_action(QM_NODE_STOP, 0);
      else if (key == QM_KEY_OK && !s_node.active)
        s_node_action(QM_NODE_START, s_node_selection);
      else if (key == QM_KEY_OK && s_node.state == QM_NODE_CHOOSE &&
               s_node.kind == s_node_selection)
        s_node_action(QM_NODE_PAIR, s_core_selection);
    }
    return true;
  }
  if (s_page == QM_PAGE_THEMES) {
    if (key == QM_KEY_UP || key == QM_KEY_DOWN)
      s_theme_selection =
          (s_theme_selection + (key == QM_KEY_DOWN ? 1 : QM_THEME_COUNT - 1)) % QM_THEME_COUNT;
    else if (key == QM_KEY_OK) {
      s_theme_error = !s_theme_save || !s_theme_save(s_theme_selection);
      if (!s_theme_error)
        s_theme = s_theme_selection;
    }
    return true;
  }
  if (s_page == QM_PAGE_KEYS) {
    if (key == QM_KEY_UP || key == QM_KEY_DOWN)
      s_key_selection = (s_key_selection + (key == QM_KEY_DOWN ? 1 : QM_CREDENTIAL_COUNT - 1)) %
                        QM_CREDENTIAL_COUNT;
    else if (key == QM_KEY_LEFT && (s_credentials.present & (1U << s_key_selection))) {
      s_key_clear = true;
      build_page();
    } else if (key == QM_KEY_OK && s_credentials.available) {
      qm_credentials_wipe(s_key_draft, sizeof(s_key_draft));
      s_key_note[0] = 0;
      s_editor_cursor = s_editor_map = 0;
      s_page = QM_PAGE_KEY_EDITOR;
      build_page();
    }
    return true;
  }
  if (s_page == QM_PAGE_LOGS) {
    if ((key == QM_KEY_UP || key == QM_KEY_DOWN) && s_upload.count)
      s_log_selection =
          (s_log_selection + (key == QM_KEY_DOWN ? 1 : s_upload.count - 1)) % s_upload.count;
    else if (key == QM_KEY_OK && s_upload.count) {
      s_log = s_upload.logs[s_log_selection];
      s_upload_confirm = false;
      qm_ui_open_page(QM_PAGE_UPLOAD);
    } else if (!s_upload.busy && s_upload_action &&
               (key == QM_KEY_LEFT || (key == QM_KEY_RIGHT && s_upload.more && s_upload.count))) {
      s_log_selection = 0;
      s_upload_action(
          QM_UPLOAD_LIST_ACTION, key == QM_KEY_LEFT ? 0 : s_upload.logs[s_upload.count - 1].id, 0);
    }
    return true;
  }
  if (s_page == QM_PAGE_RADIO) {
    if (key == QM_KEY_OK)
      qm_ui_open_page(s_radio_selection ? QM_PAGE_SDR : QM_PAGE_LORA);
    else if (key == QM_KEY_UP || key == QM_KEY_DOWN)
      s_radio_selection = !s_radio_selection;
    return true;
  }
  if (s_page == QM_PAGE_SDR_SETTINGS) {
    if (key == QM_KEY_UP || key == QM_KEY_DOWN)
      s_sdr_selection = (s_sdr_selection + (key == QM_KEY_DOWN ? 1 : 3)) % 4;
    else if (s_action && (key == QM_KEY_OK || key == QM_KEY_LEFT || key == QM_KEY_RIGHT)) {
      const qm_action_t actions[] = {
          QM_ACTION_SDR_MODE, QM_ACTION_SDR_TUNE, QM_ACTION_SDR_STEP, QM_ACTION_SDR_GAIN};
      qm_action_t action = actions[s_sdr_selection];
      if (s_sdr_selection == 1 && key != QM_KEY_OK)
        action = key == QM_KEY_LEFT ? QM_ACTION_SDR_DOWN : QM_ACTION_SDR_UP;
      s_action(action);
    }
    return true;
  }
  if (s_page >= QM_PAGE_HOME)
    return true;
  if (key == QM_KEY_LEFT || key == QM_KEY_RIGHT) {
    if (s_drive_tabs) {
      const qm_page_t tabs[] = {QM_PAGE_WARDRIVE, QM_PAGE_DEVICES, QM_PAGE_HARDWARE};
      unsigned index = s_page == QM_PAGE_WARDRIVE ? 0 : s_page == QM_PAGE_DEVICES ? 1 : 2;
      s_page = tabs[(index + (key == QM_KEY_RIGHT ? 1 : 2)) % 3];
      build_page();
    }
    return true;
  }
  return false;
}
static bool menu_update(char *line, size_t capacity) {
  if (!s_stock)
    return false;
  if (s_page == QM_PAGE_HOME) {
    for (unsigned i = 0; i < QM_HOME_ITEMS; i++) {
      bool selected = i == s_home_selection;
      lv_obj_set_style_border_color(
          s_tiles[i], lv_color_hex(selected ? QM_UI_GOLD : QM_UI_RULE), 0);
      lv_obj_set_style_text_color(s_rows[i], lv_color_hex(selected ? QM_UI_GOLD : QM_UI_MUTED), 0);
      lv_obj_set_style_text_color(
          s_tile_labels[i], lv_color_hex(selected ? QM_UI_GOLD : QM_UI_CREAM), 0);
    }
    text(s_footer, "OK Open                   Back Exit");
  } else if (s_page == QM_PAGE_SDR_SETTINGS) {
    const qm_sdr_view_t *radio = &s_view.sdr;
    const char *names[] = {"Receiver mode", "Frequency", "Tuning step", "Requested gain"};
    for (unsigned i = 0; i < 4; i++) {
      text(s_rows[i * 2], names[i]);
      lv_obj_set_style_border_color(
          s_tiles[i], lv_color_hex(i == s_sdr_selection ? QM_UI_GOLD : QM_UI_RULE), 0);
      lv_obj_set_style_text_color(
          s_rows[i * 2], lv_color_hex(i == s_sdr_selection ? QM_UI_GOLD : QM_UI_CREAM), 0);
    }
    text(s_rows[1], radio->mode ? "ADS-B / 2.000 MS/s" : "Spectrum / 1.024 MS/s");
    snprintf(
        line, capacity, "%.3f MHz%s", radio->frequency_hz / 1e6, radio->mode ? " / fixed" : "");
    text(s_rows[3], line);
    snprintf(line, capacity, "%lu kHz", (unsigned long)(radio->tune_step_hz / 1000U));
    text(s_rows[5], line);
    if (radio->manual_gain)
      snprintf(line, capacity, "Manual %.1f dB", radio->gain_tenth_db / 10.0);
    else
      snprintf(line, capacity, "Automatic");
    text(s_rows[7], line);
    text(s_footer,
         radio->state == QM_RECEIVER_LISTENING || radio->state == QM_RECEIVER_STARTING
             ? "Stop SDR to edit       Back Receiver"
         : s_sdr_selection == 1 ? "L/R Tune    OK Preset    Back Return"
                                : "Up/Down Select    OK Change");
  } else if (s_page == QM_PAGE_SETTINGS) {
    const char *names[] = {"Keys", "GPS baud", "Alert sound", "Uploads", "Theme"};
    unsigned first =
        s_settings_selection >= QM_MENU_VISIBLE ? s_settings_selection - QM_MENU_VISIBLE + 1 : 0;
    for (unsigned row = 0; row < QM_MENU_VISIBLE; row++) {
      unsigned i = first + row;
      text(s_rows[row * 2], names[i]);
      lv_obj_set_style_border_color(
          s_tiles[row], lv_color_hex(i == s_settings_selection ? QM_UI_GOLD : QM_UI_RULE), 0);
      switch (i) {
        case 0:
          snprintf(line,
                   capacity,
                   "%u of 3 sites configured",
                   qm_credentials_sites(s_credentials.present));
          text(s_rows[row * 2 + 1], s_credentials.available ? line : "Key storage unavailable");
          break;
        case 1:
          snprintf(line,
                   capacity,
                   "%lu baud%s",
                   (unsigned long)s_view.gps_baud,
                   s_view.running ? " / stop to change" : "");
          text(s_rows[row * 2 + 1], line);
          break;
        case 2:
          text(s_rows[row * 2 + 1], s_view.quiet ? "Quiet for ten minutes" : "Enabled");
          break;
        case 3:
          text(s_rows[row * 2 + 1], "Browse and upload saved logs");
          break;
        default:
          text(s_rows[row * 2 + 1], qm_theme_name(s_theme));
          break;
      }
    }
    text(s_footer, "Up / Down Select  OK Open  Back");
  } else if (s_page == QM_PAGE_THEMES) {
    unsigned first =
        s_theme_selection >= QM_MENU_VISIBLE ? s_theme_selection - QM_MENU_VISIBLE + 1 : 0;
    for (unsigned row = 0; row < QM_MENU_VISIBLE; row++) {
      unsigned i = first + row;
      text(s_rows[row * 2], qm_theme_name(i));
      text(s_rows[row * 2 + 1],
           i == s_theme           ? "Selected"
           : i == QM_THEME_SYSTEM ? "Use the Highboy theme"
                                  : "Quartermaster palette");
      lv_obj_set_style_border_color(
          s_tiles[row], lv_color_hex(i == s_theme_selection ? QM_UI_GOLD : QM_UI_RULE), 0);
    }
    text(s_footer, s_theme_error ? "Could not save / OK Retry" : "Up / Down   OK Apply   Back");
  } else if (s_page == QM_PAGE_KEYS) {
    if (!s_credentials.available) {
      for (unsigned i = 0; i < 8; i++)
        text(s_rows[i], "");
      text(s_rows[0], "Key storage unavailable");
      text(s_rows[1], "Saved keys were not read");
      text(s_rows[3], "Reopen Settings to retry");
      text(s_footer, "Back Settings");
      return true;
    }
    if (s_key_clear) {
      text(s_rows[0], "Remove this saved key?");
      text(s_rows[1], qm_credentials_label((qm_credential_t)s_key_selection));
      text(s_rows[3], "This cannot be undone.");
      text(s_footer, "OK Remove     Back Cancel");
    } else {
      for (unsigned i = 0; i < QM_CREDENTIAL_COUNT; i++) {
        text(s_rows[i * 2], qm_credentials_label((qm_credential_t)i));
        if (s_tiles[i] != NULL)
          lv_obj_set_style_border_color(
              s_tiles[i], lv_color_hex(i == s_key_selection ? QM_UI_GOLD : QM_UI_RULE), 0);
        text(s_rows[i * 2 + 1], s_credentials.present & (1U << i) ? "Saved / hidden" : "Not set");
        lv_obj_set_style_text_color(
            s_rows[i * 2], lv_color_hex(i == s_key_selection ? QM_UI_GOLD : QM_UI_CREAM), 0);
      }
      text(s_footer, "OK Edit  Left Remove  Back Settings");
      if (s_key_note[0] && (int32_t)(s_notice_until - lv_tick_get()) <= 0)
        text(s_activity, s_key_note);
    }
  } else if (s_page == QM_PAGE_KEY_EDITOR) {
    text(s_rows[0], qm_credentials_label((qm_credential_t)s_key_selection));
    snprintf(line,
             capacity,
             "%s (%u / %u)",
             s_key_draft[0] ? "********" : "Empty",
             (unsigned)strlen(s_key_draft),
             QM_KEY_MAX_BYTES);
    text(s_rows[1], s_key_note[0] ? s_key_note : line);
    for (unsigned i = 0; i < QM_EDITOR_LETTERS + QM_EDITOR_CONTROLS; i++) {
      char letter[2] = {i < strlen(EDITOR_MAPS[s_editor_map]) ? EDITOR_MAPS[s_editor_map][i] : ' ',
                        0};
      text(s_key_labels[i],
           i < QM_EDITOR_LETTERS ? letter : EDITOR_CONTROLS[i - QM_EDITOR_LETTERS]);
      lv_obj_set_style_bg_color(
          s_key_labels[i], lv_color_hex(i == s_editor_cursor ? QM_UI_GOLD : QM_UI_SURFACE), 0);
      lv_obj_set_style_text_color(
          s_key_labels[i], lv_color_hex(i == s_editor_cursor ? QM_UI_BACKGROUND : QM_UI_CREAM), 0);
    }
    text(s_footer, "OK Type  Arrows Move  Back Cancel");
  } else if (s_page == QM_PAGE_LOGS) {
    for (unsigned i = 0; i < QM_LOG_PAGE_SIZE; i++) {
      text(s_rows[i * 2], "");
      text(s_rows[i * 2 + 1], "");
      lv_obj_set_style_border_color(
          s_tiles[i], lv_color_hex(i == s_log_selection ? QM_UI_GOLD : QM_UI_RULE), 0);
      if (i < s_upload.count) {
        const qm_log_entry_t *row = &s_upload.logs[i];
        snprintf(line, capacity, "Session %08lx", (unsigned long)row->id);
        text(s_rows[i * 2], line);
        time_t modified = row->modified;
        struct tm *date = gmtime(&modified);
        char stamp[24] = "Saved log";
        if (date && date->tm_year >= 120)
          strftime(stamp, sizeof(stamp), "%d %b %H:%M", date);
        snprintf(line, capacity, "%s / %lu KB", stamp, (unsigned long)((row->bytes + 1023) / 1024));
        text(s_rows[i * 2 + 1], line);
      }
    }
    if (!s_upload.count) {
      text(s_rows[0],
           s_upload.listing      ? "Reading saved logs"
           : s_upload.list_error ? "Logs unavailable"
                                 : "No completed logs");
      text(s_rows[1],
           s_upload.list_error ? qm_upload_error(s_upload.list_error)
                               : "Save a drive with a GPS fix");
    }
    text(s_footer, "OK Open    L First    R Next");
  } else if (s_page == QM_PAGE_UPLOAD) {
    bool active = s_upload.busy && !s_upload.listing;
    if (active) {
      s_upload_site = s_upload.site;
      s_log.id = s_upload.file_id;
      s_log.bytes = s_upload.total;
      s_upload_confirm = false;
    }
    bool matches = s_upload.file_id == s_log.id && s_upload.site == s_upload_site;
    const qm_upload_wire_t *upload = &s_upload.upload;
    uint32_t id = active ? s_upload.file_id : s_log.id,
             total = active ? s_upload.total : s_log.bytes;
    unsigned site = active ? s_upload.site : s_upload_site;
    snprintf(line, capacity, "Session %08lx", (unsigned long)id);
    text(s_rows[0], line);
    snprintf(line, capacity, "Saved CSV / %lu KB", (unsigned long)((total + 1023) / 1024));
    text(s_rows[1], line);
    snprintf(line, capacity, active ? "%s" : "<  %s  >", qm_upload_site(site));
    text(s_rows[2], line);
    unsigned percent =
        (active || matches) && total ? (unsigned)((uint64_t)upload->sent * 100 / total) : 0;
    if (percent > 100)
      percent = 100;
    snprintf(line,
             capacity,
             "%s%s",
             (s_upload_confirm && !active) ? "Upload this saved log?"
             : (active || matches)         ? qm_upload_state(upload->state)
                                           : "Ready to upload",
             s_simulated ? "" : "");
    text(s_rows[3], line);
    double divisor = total >= 1048576U ? 1048576.0 : 1024.0;
    snprintf(line,
             capacity,
             "%u%% / %.1f of %.1f %s",
             percent,
             ((active || matches) ? upload->sent : 0) / divisor,
             total / divisor,
             total >= 1048576U ? "MB" : "KB");
    text(s_rows[4], line);
    text(s_rows[5],
         (active || matches) && upload->error ? qm_upload_error(upload->error)
         : s_simulated                        ? "Simulated delivery only"
                                              : "Connect Wi-Fi before starting");
    if ((active || matches) && upload->http_status)
      snprintf(line,
               capacity,
               "HTTP %u / %s",
               upload->http_status,
               upload->receipt[0] ? upload->receipt : "service response");
    else
      line[0] = 0;
    text(s_rows[6], line);
    if (s_bars[1])
      lv_obj_set_width(s_bars[1], percent ? 216 * percent / 100 : 1);
    text(s_footer,
         s_upload_confirm ? "OK Send              Back Cancel"
         : active         ? "OK Cancel             Back Logs"
                          : "OK Upload    L/R Site    Back");
  } else if (s_page == QM_PAGE_STATS) {
    text(s_rows[0], "Current / last drive");
    const char *names[] = {"Wi-Fi unique",
                           "BLE unique",
                           "Observations",
                           "Located rows",
                           "Alerts",
                           "Queue drops",
                           "Storage errors"};
    const uint32_t counts[] = {s_view.wifi_unique,
                               s_view.ble_unique,
                               s_view.observations,
                               s_view.rows_saved,
                               s_view.alert_count,
                               s_view.dropped,
                               s_view.storage_errors};
    for (unsigned i = 0; i < 7; i++) {
      snprintf(line, capacity, "%s: %lu", names[i], (unsigned long)counts[i]);
      text(s_rows[i + 1], line);
    }
    text(s_footer, "Live session totals     Back Home");
  } else if (s_page == QM_PAGE_RADIO) {
    const uint8_t states[] = {s_view.lora.state, s_view.sdr.state};
    text(s_rows[0], "LoRa / SX1262");
    text(s_rows[2], "RTL-SDR / R820T2");
    for (unsigned i = 0; i < 2; i++) {
      lv_obj_set_style_border_color(
          s_tiles[i], lv_color_hex(i == s_radio_selection ? QM_UI_GOLD : QM_UI_RULE), 0);
      text(s_rows[i * 2 + 1],
           states[i] == QM_RECEIVER_LISTENING  ? "Receiving"
           : states[i] == QM_RECEIVER_STARTING ? "Starting / stopping"
           : states[i] == QM_RECEIVER_ERROR    ? "Needs attention / open"
                                               : "Off / open to configure");
    }
    text(s_rows[4], "Receive only / separate controls");
    text(s_rows[5],
         s_view.running ? "Drive and alerts stay active" : "Start a drive to save radio data");
    text(s_footer, "Up / Down   OK Open   Back Home");
  } else if (s_page == QM_PAGE_NODE) {
    text(s_rows[0], "JCMK Wardriver");
    text(s_rows[1], "2.4 + 5 GHz node");
    text(s_rows[2], "Biscuit node");
    text(s_rows[3], "Ultra / Pro");
    for (unsigned i = 0; i < 2; i++)
      lv_obj_set_style_border_color(
          s_tiles[i], lv_color_hex(i == s_node_selection ? QM_UI_GOLD : QM_UI_RULE), 0);
    text(s_rows[4], "Dedicated C5 radio mode");
    text(s_rows[5],
         s_view.running ? "Save drive before starting a node"
                        : "Core supplies location and storage");
    text(s_footer, "Up / Down   OK Open   Back Home");
  } else if (s_page == QM_PAGE_NODE_STATUS) {
    for (unsigned i = 0; i < 10; i++)
      text(s_rows[i], "");
    text(s_rows[0], s_node_selection == QM_NODE_JCMK ? "JUSTCALLMEKOKO" : "Biscuit Ultra / Pro");
    if (s_node.kind != s_node_selection) {
      text(s_rows[1], s_node.active ? "Another node is running" : "Off");
      text(s_rows[3],
           s_node.active ? "Stop the current node first" : "Save drive, then start node");
      text(s_rows[5], "Pair with your own manager");
      text(s_rows[6], "Manager supplies GPS / logs");
      text(s_footer, s_node.active ? "Left Stop   Back Nodes" : "OK Start   Back Nodes");
      return true;
    }
    text(s_rows[1], qm_node_state_name(s_node.state));
    snprintf(line,
             capacity,
             "Ch %u / radio errors %lu",
             s_node.channel,
             (unsigned long)s_node.radio_errors);
    text(s_rows[2], line);
    if (s_node.state == QM_NODE_CHOOSE) {
      for (unsigned i = 0; i < s_node.count && i < QM_NODE_CORES; i++) {
        const uint8_t *mac = s_node.candidates[i];
        snprintf(line,
                 capacity,
                 "%s%02X:%02X:%02X:%02X:%02X:%02X",
                 i == s_core_selection ? "> " : "  ",
                 mac[0],
                 mac[1],
                 mac[2],
                 mac[3],
                 mac[4],
                 mac[5]);
        text(s_rows[3 + i], line);
      }
      text(s_footer, "Up / Down  OK Pair  Left Stop");
    } else {
      text(s_rows[3], s_view.running ? "Save drive to use node mode" : s_node.message);
      snprintf(line,
               capacity,
               "Observed %lu / sent %lu",
               (unsigned long)s_node.observed,
               (unsigned long)s_node.sent);
      text(s_rows[5], line);
      if (s_node.kind == QM_NODE_BISCUIT)
        snprintf(line, capacity, "Storage: check Biscuit log");
      else
        snprintf(line, capacity, "Saved by core %lu", (unsigned long)s_node.persisted);
      text(s_rows[6], line);
      snprintf(line,
               capacity,
               "Rejected %lu / dropped %lu",
               (unsigned long)s_node.rejected,
               (unsigned long)s_node.dropped);
      text(s_rows[7], line);
      text(s_footer, s_node.active ? "Left Stop   Back Nodes" : "OK Start   Back Nodes");
    }
  } else
    return false;
  return true;
}

void qm_ui_update(const qm_snapshot_t *view, uint32_t now_ms) {
  if (s_failed || s_screen == NULL)
    return;
  if (view->started_ms != s_view.started_ms) {
    s_selected_alert_id = 0;
    s_notice_id = s_notice_until = 0;
    s_selection = 0;
  }
  if (s_confirm && (!view->running || view->finishing)) {
    s_confirm = false;
    build_page();
  }
  s_view = *view;
  if (s_booting) {
    if (now_ms - s_boot_started < qm_boot_duration_ms)
      return;
    finish_boot();
  }
  char line[256];
  const char *status[] = {view->has_fix      ? "GPS FIX"
                          : view->gps_online ? "GPS WAIT"
                                             : "GPS --",
                          view->storage_ok ? "SD OK" : "SD --",
                          view->radio_ok ? "Wi-Fi OK" : "Wi-Fi --",
                          view->ble_ok ? "BT OK" : "BT --"};
  const bool ready[] = {view->has_fix, view->storage_ok, view->radio_ok, view->ble_ok};
  for (unsigned i = 0; i < 4; i++) {
    text(s_status[i], status[i]);
    lv_obj_set_style_text_color(
        s_status[i], lv_color_hex(ready[i] ? QM_UI_CREAM : QM_UI_WARNING), 0);
  }
  uint32_t remaining = view->quiet && (int32_t)(view->quiet_until_ms - now_ms) > 0
                           ? (view->quiet_until_ms - now_ms + 999) / 1000
                           : 0;
  if (view->quiet)
    snprintf(line,
             sizeof(line),
             "Quiet %02lu:%02lu",
             (unsigned long)(remaining / 60),
             (unsigned long)(remaining % 60));
  else
    snprintf(line, sizeof(line), "Sound on");
  text(s_sound, line);
  lv_obj_set_style_text_color(s_sound, lv_color_hex(view->quiet ? QM_UI_WARNING : QM_UI_MUTED), 0);
  snprintf(line, sizeof(line), "%02u / %02u    %s", s_page + 1, s_page_count, PAGE_NAMES[s_page]);
  if (s_stock) {
    snprintf(line, sizeof(line), "%s", PAGE_NAMES[s_page]);
    char state[64];
    if (view->running || view->finishing)
      snprintf(state,
               sizeof(state),
               "%s %02lu:%02lu  /  %lu alerts",
               view->finishing ? "SAVE"
               : view->paused  ? "PAUSE"
                               : "REC",
               (unsigned long)(view->elapsed_s / 60),
               (unsigned long)(view->elapsed_s % 60),
               (unsigned long)view->alert_count);
    else
      snprintf(state, sizeof(state), "%s", s_simulated ? "HIGHBOY / SIMULATOR" : "HIGHBOY");
    text(s_subtitle, state);
    if (view->alerts_count && view->alerts[0].id != s_notice_id) {
      s_notice_id = view->alerts[0].id;
      s_notice_until = now_ms + QM_ALERT_NOTICE_MS;
    }
    if (view->alerts_count && (int32_t)(s_notice_until - now_ms) > 0) {
      snprintf(
          state, sizeof(state), "Alert: %s", qm_category_label(view->alerts[0].match.category));
      text(s_activity, state);
      lv_obj_set_style_text_color(s_activity, lv_color_hex(QM_UI_GOLD), 0);
    } else if (s_upload.busy && !s_upload.listing) {
      snprintf(state,
               sizeof(state),
               "%s: %s",
               qm_upload_site(s_upload.site),
               qm_upload_state(s_upload.upload.state));
      text(s_activity, state);
      lv_obj_set_style_text_color(s_activity, lv_color_hex(QM_UI_GOLD), 0);
    } else {
      text(s_activity,
           view->running
               ? (view->paused ? "Recording and alerts paused" : "Recording and alerts continue")
           : view->storage_errors ? "Save error: review Logs"
           : s_simulated          ? "Synthetic data / keys in memory"
                                  : "Local files / stock services");
      lv_obj_set_style_text_color(s_activity, lv_color_hex(QM_UI_MUTED), 0);
    }
  }
  text(s_page_title, line);
  if (s_confirm) {
    text(s_rows[0], "Stop and save this drive?");
    text(s_rows[2], "Recording continues until");
    text(s_rows[3], "you confirm.");
    text(s_footer, "OK Save     Back Cancel");
    return;
  }
  if (menu_update(line, sizeof(line)))
    return;
  if (s_page == 0) {
    const char *state = view->finishing  ? "SAVING"
                        : !view->running ? (view->storage_ok && view->radio_ok ? "READY" : "CHECK")
                        : view->paused   ? "PAUSED"
                                         : "RECORDING";
    snprintf(line,
             sizeof(line),
             "%s    %02lu:%02lu:%02lu",
             state,
             (unsigned long)(view->elapsed_s / 3600),
             (unsigned long)(view->elapsed_s / 60 % 60),
             (unsigned long)(view->elapsed_s % 60));
    text(s_rows[0], line);
    snprintf(
        line, sizeof(line), "%lu%s", (unsigned long)view->wifi_unique, view->saturated ? "+" : "");
    text(s_rows[1], line);
    snprintf(
        line, sizeof(line), "%lu%s", (unsigned long)view->ble_unique, view->saturated ? "+" : "");
    text(s_rows[2], line);
    text(s_rows[3], "Wi-Fi unique");
    text(s_rows[4], "BLE unique");
    snprintf(line,
             sizeof(line),
             "%lu rows  /  %lu alerts",
             (unsigned long)view->rows_saved,
             (unsigned long)view->alert_count);
    text(s_rows[5], line);
    if (view->finishing) {
      text(s_rows[6], "Saving your drive");
      text(s_rows[7], "Finishing received records");
      text(s_rows[8], "Please keep power connected");
    } else if (!view->storage_ok || !view->radio_ok) {
      text(s_rows[6], !view->storage_ok ? "Storage needs attention" : "Radio unavailable");
      text(s_rows[7], view->message);
      text(s_rows[8], "Check SD / paired C5");
    } else if (view->running && view->paused) {
      text(s_rows[6], "Drive paused");
      text(s_rows[7], "Recording and alerts paused");
      text(s_rows[8], "Press Up to resume");
    } else if (view->running && !view->ble_ok) {
      text(s_rows[6], "Bluetooth unavailable");
      text(s_rows[7], "Wi-Fi recording continues");
      text(s_rows[8], "BLE alerts need reception");
    } else if (view->saturated) {
      text(s_rows[6], "Device limit reached");
      text(s_rows[7], "New-device alerts limited");
      text(s_rows[8], "Save and start another drive");
    } else if (view->alerts_count > 0 && view->running) {
      const qm_alert_t *alert = &view->alerts[0];
      text(s_rows[6], qm_category_label(alert->match.category));
      text(s_rows[7], alert->observation.name[0] ? alert->observation.name : "Unnamed device");
      snprintf(line,
               sizeof(line),
               "%s evidence  /  %d dBm",
               alert->match.confidence == 2 ? "Strong" : "Medium",
               alert->observation.rssi);
      text(s_rows[8], line);
    } else {
      text(s_rows[6],
           view->finishing ? "Saving your drive"
           : view->running ? "Drive status"
                           : "Quartermaster is ready");
      text(s_rows[7], view->message);
      text(s_rows[8], view->has_fix ? "GPS ready for geotagging" : "No fix: local records only");
    }
    text(s_footer,
         view->finishing ? "Saving...  Left / Right Pages"
         : view->running ? (view->paused ? "OK Save  Up Resume  Down Quiet\nLeft / Right Pages"
                                         : "OK Save  Up Pause  Down Quiet\nLeft / Right Pages")
                         : (s_stock ? "OK Start  Left / Right Views  Back"
                                    : "OK Start drive\nLeft / Right Pages"));
  } else if (s_page == 1) {
    for (unsigned i = 0; i < 4; i++) {
      if (i >= view->recent_count) {
        text(s_rows[i * 2], i == 0 ? "No observations yet" : "");
        text(s_rows[i * 2 + 1], "");
        continue;
      }
      const qm_observation_t *observation = &view->recent[i];
      text(s_rows[i * 2], observation->name[0] ? observation->name : "Hidden / unnamed");
      snprintf(line,
               sizeof(line),
               "%s  %d dBm  CH %u",
               observation->source == QM_WIFI   ? "Wi-Fi"
               : observation->source == QM_LORA ? "LoRa"
                                                : "BLE",
               observation->rssi,
               observation->channel);
      text(s_rows[i * 2 + 1], line);
    }
    text(s_footer,
         s_stock ? (s_drive_tabs ? "Left / Right Views   Back Home" : "Back Home")
                 : "Left / Right Pages\nBack Drive");
  } else if (s_page == 2) {
    if (view->alerts_count == 0) {
      for (unsigned i = 0; i < 8; i++)
        text(s_rows[i], "");
      text(s_rows[0], "No alerts yet");
      text(s_rows[1], view->running ? "Listening during your drive" : "Start a drive to listen");
      text(s_rows[3], "Alerts describe received evidence. Names can be imitated.");
    } else {
      unsigned selected = 0;
      if (s_selected_alert_id) {
        selected = view->alerts_count - 1;
        for (unsigned i = 0; i < view->alerts_count; i++)
          if (view->alerts[i].id == s_selected_alert_id) {
            selected = i;
            break;
          }
        s_selected_alert_id = view->alerts[selected].id;
      }
      const qm_alert_t *alert = &view->alerts[selected];
      text(s_rows[0], qm_category_label(alert->match.category));
      text(s_rows[1], alert->observation.name[0] ? alert->observation.name : "Unnamed device");
      snprintf(line,
               sizeof(line),
               "%s  %d dBm  /  %s",
               alert->observation.source == QM_WIFI  ? "Wi-Fi"
               : alert->observation.source == QM_BLE ? "BLE"
                                                     : "LoRa",
               alert->observation.rssi,
               alert->match.confidence == 2 ? "Strong" : "Medium");
      text(s_rows[2], line);
      text(s_rows[3], alert->match.reason);
      const uint8_t *mac = alert->observation.mac;
      snprintf(line,
               sizeof(line),
               "%02X:%02X:%02X:%02X:%02X:%02X",
               mac[0],
               mac[1],
               mac[2],
               mac[3],
               mac[4],
               mac[5]);
      text(s_rows[4], line);
      uint32_t seconds = (alert->observation.received_ms - view->started_ms) / 1000;
      snprintf(line,
               sizeof(line),
               "%02lu:%02lu:%02lu  /  %s",
               (unsigned long)(seconds / 3600),
               (unsigned long)(seconds / 60 % 60),
               (unsigned long)(seconds % 60),
               alert->located ? "GPS saved" : "No GPS fix");
      text(s_rows[5], line);
      snprintf(line, sizeof(line), "%u / %u recent alerts", selected + 1, view->alerts_count);
      text(s_rows[6], line);
    }
    text(s_footer,
         s_stock ? "Up / Down Alerts  OK Quiet  Back"
                 : "Up / Down History   OK Quiet\nLeft / Right Pages");
  } else if (s_page == 3) {
    text(s_rows[0],
         view->has_fix      ? "GPS fix acquired"
         : view->gps_online ? "GPS connected - no fix"
                            : "Waiting for UART GPS");
    snprintf(line, sizeof(line), "Satellites %u   HDOP %.1f", view->fix.satellites, view->fix.hdop);
    text(s_rows[2], line);
    if (view->has_fix) {
      snprintf(line, sizeof(line), "Lat  %.6f", view->fix.latitude);
      text(s_rows[3], line);
      snprintf(line, sizeof(line), "Lon %.6f", view->fix.longitude);
      text(s_rows[4], line);
      snprintf(line, sizeof(line), "Speed %.1f km/h", view->fix.speed_kmh);
      text(s_rows[5], line);
    } else {
      text(s_rows[3], "Unlocated data stays local.");
      text(s_rows[4], "Fresh fix required for WiGLE.");
      text(s_rows[5], "");
    }
    snprintf(line, sizeof(line), "NMEA errors: %lu", (unsigned long)view->gps_errors);
    text(s_rows[7], line);
    text(s_footer,
         s_stock ? (s_drive_tabs ? "Left / Right Views   Back Home" : "Back Home")
                 : "Left / Right Pages\nBack Drive");
  } else if (s_page == 4) {
    text(s_rows[0], view->quiet ? "Quiet timer active" : "Sound: enabled");
    text(s_rows[1], "OK toggles sound");
    snprintf(line, sizeof(line), "GPS UART: %lu baud", (unsigned long)view->gps_baud);
    text(s_rows[2], line);
    text(s_rows[3], "Up cycles baud while idle");
    snprintf(line, sizeof(line), "Radio queue drops: %lu", (unsigned long)view->dropped);
    text(s_rows[4], line);
    snprintf(line, sizeof(line), "Storage errors: %lu", (unsigned long)view->storage_errors);
    text(s_rows[5], line);
    snprintf(line, sizeof(line), "Burst-suppressed: %lu", (unsigned long)view->alert_suppressed);
    text(s_rows[6], line);
#ifdef QM_STOCK_APP
    text(s_rows[7], "Power managed by TentacleOS");
#else
    text(s_rows[7],
         s_simulated      ? "Simulated input"
         : view->power_ok ? "Power OK / charge disabled"
                          : "Check battery / power");
#endif
    text(s_footer, "OK Quiet   Up GPS baud\nLeft / Right Pages");
  } else if (s_page == 5) {
    const qm_lora_view_t *radio = &view->lora;
    const qm_lora_profile_t *profile = qm_lora_profile(radio->profile);
    text(s_rows[0],
         radio->state == QM_RECEIVER_LISTENING  ? "LoRa receiving"
         : radio->state == QM_RECEIVER_STARTING ? "Starting LoRa..."
         : radio->state == QM_RECEIVER_ERROR    ? "LoRa needs attention"
                                                : "LoRa receiver off");
    text(s_rows[1], profile ? profile->name : "Select a preset");
    if (profile)
      snprintf(line,
               sizeof(line),
               "%.3f MHz  SF%u  %u kHz",
               profile->frequency_hz / 1e6,
               profile->spreading_factor,
               profile->bandwidth_khz);
    else
      line[0] = 0;
    text(s_rows[2], line);
    snprintf(line,
             sizeof(line),
             "%lu packets / %lu rejected",
             (unsigned long)radio->packets,
             (unsigned long)(radio->malformed + radio->errors));
    text(s_rows[3], line);
    if (radio->recent_count && radio->state == QM_RECEIVER_LISTENING) {
      const qm_lora_packet_t *packet = &radio->recent[s_selection % radio->recent_count];
      snprintf(line,
               sizeof(line),
               "%s / %u bytes",
               packet->protocol == QM_LORA_LORAWAN      ? "LoRaWAN"
               : packet->protocol == QM_LORA_MESHTASTIC ? "Mesh header"
                                                        : "Raw LoRa",
               packet->length);
      text(s_rows[4], line);
      if (packet->source)
        snprintf(line, sizeof(line), "Source %08lX", (unsigned long)packet->source);
      else
        snprintf(line, sizeof(line), "No source address decoded");
      text(s_rows[5], line);
      snprintf(line, sizeof(line), "%d dBm   SNR %d dB", packet->rssi, packet->snr);
      text(s_rows[6], line);
      text(s_rows[7], packet->header_valid ? "Unauthenticated header" : "Raw packet / no identity");
    } else {
      text(s_rows[4], radio->message);
      text(s_rows[5], "One frequency + preset at a time");
      text(s_rows[6], "Logs during a running drive");
      text(s_rows[7], "Receive only");
    }
    text(s_footer,
         s_stock ? "OK Run/Stop   Up Preset   D History"
                 : "OK Listen / Stop  Up Preset\nDown History  Left / Right Pages");
  } else if (s_page == 6) {
    const qm_sdr_view_t *radio = &view->sdr;
    text(s_rows[0],
         radio->state == QM_RECEIVER_LISTENING  ? (radio->mode ? "ADS-B 1090 MHz" : "Spectrum")
         : radio->state == QM_RECEIVER_STARTING ? "Starting USB receiver..."
         : radio->state == QM_RECEIVER_ERROR    ? "RTL-SDR needs attention"
                                                : "RTL-SDR receiver off");
    snprintf(line,
             sizeof(line),
             "%.3f MHz  /  %.3f MS/s",
             radio->frequency_hz / 1e6,
             radio->sample_rate / 1e6);
    text(s_rows[1], line);
    lv_label_set_long_mode(s_rows[2], LV_LABEL_LONG_DOT);
    lv_obj_set_height(s_rows[2], 16);
    bool graph = !radio->mode && radio->state == QM_RECEIVER_LISTENING;
    for (unsigned i = 0; i < QM_SDR_BINS; i++) {
      if (graph) {
        lv_obj_remove_flag(s_bars[i], LV_OBJ_FLAG_HIDDEN);
        unsigned height = radio->spectrum[i] * 60 / 100 + 1;
        lv_obj_set_y(s_bars[i], 117 - height);
        lv_obj_set_height(s_bars[i], height);
      } else
        lv_obj_add_flag(s_bars[i], LV_OBJ_FLAG_HIDDEN);
    }
    for (unsigned i = 2; i < 6; i++) {
      if (graph)
        lv_obj_add_flag(s_rows[i], LV_OBJ_FLAG_HIDDEN);
      else {
        lv_obj_remove_flag(s_rows[i], LV_OBJ_FLAG_HIDDEN);
        text(s_rows[i], "");
      }
    }
    if (graph) {
      snprintf(line,
               sizeof(line),
               "Peak %.1f dBFS / %+ld kHz",
               radio->peak_dbfs,
               (long)(radio->peak_offset_hz / 1000));
      text(s_rows[6], line);
      snprintf(line,
               sizeof(line),
               "%lu blocks / %lu losses",
               (unsigned long)radio->blocks,
               (unsigned long)radio->dropped);
      text(s_rows[7], line);
    } else if (radio->mode && radio->state == QM_RECEIVER_LISTENING) {
      if (radio->aircraft_count) {
        const qm_aircraft_t *a = &radio->aircraft[s_selection % radio->aircraft_count];
        snprintf(line,
                 sizeof(line),
                 "%06lX   %s",
                 (unsigned long)a->icao,
                 a->callsign[0] ? a->callsign : "No callsign yet");
        text(s_rows[2], line);
        if (a->has_altitude)
          snprintf(line,
                   sizeof(line),
                   "%ld ft baro / %lu reports",
                   (long)a->altitude_ft,
                   (unsigned long)a->messages);
        else
          snprintf(
              line, sizeof(line), "Altitude unknown / %lu messages", (unsigned long)a->messages);
        text(s_rows[3], line);
        if (a->has_position) {
          snprintf(line, sizeof(line), "Lat  %+.5f", a->latitude);
          text(s_rows[4], line);
          snprintf(line, sizeof(line), "Lon %+.5f", a->longitude);
          text(s_rows[5], line);
          snprintf(line,
                   sizeof(line),
                   "Position age %lu s",
                   (unsigned long)((radio->now_ms - a->position_ms) / 1000U));
        } else {
          text(s_rows[4], "Waiting for position pair");
          text(s_rows[5], "No current aircraft location");
          snprintf(line,
                   sizeof(line),
                   "Last heard %lu s ago",
                   (unsigned long)((radio->now_ms - a->last_seen_ms) / 1000U));
        }
        text(s_rows[7], line);
      } else
        text(s_rows[7], "Waiting for aircraft broadcasts");
      snprintf(line,
               sizeof(line),
               "Aircraft %u/%u / %lu frames",
               radio->aircraft_count ? s_selection % radio->aircraft_count + 1U : 0,
               radio->aircraft_count,
               (unsigned long)radio->messages);
      text(s_rows[6], line);
    } else {
      text(s_rows[2], radio->message);
      lv_label_set_long_mode(s_rows[2], LV_LABEL_LONG_WRAP);
      lv_obj_set_height(s_rows[2], 40);
      text(s_rows[4], "Generic RTL2832U / R820T2");
      text(s_rows[5], "Use the bottom USB-C port");
      text(s_rows[6], "Guarded USB power / bias-T off");
      text(s_rows[7], radio->mode ? "Mode: ADS-B 1090" : "Mode: spectrum");
    }
    text(s_footer,
         s_stock ? "OK Run/Stop   Up Setup   D Next"
                 : "OK Listen / Stop  Up Mode\nDown Tune (idle)  Left / Right Pages");
  }
}
void qm_ui_key(qm_key_t key) {
  if (s_failed || s_screen == NULL)
    return;
  if (s_booting) {
    if (key == QM_KEY_OK || key == QM_KEY_BACK)
      finish_boot();
    return;
  }
  if (s_confirm) {
    if (key == QM_KEY_OK) {
      s_confirm = false;
      if (s_action != NULL)
        s_action(QM_ACTION_STOP);
      build_page();
    } else if (key == QM_KEY_BACK) {
      s_confirm = false;
      build_page();
    }
    return;
  }
  if (menu_key(key))
    return;
  if (key == QM_KEY_LEFT || key == QM_KEY_RIGHT) {
    s_page = (s_page + (key == QM_KEY_RIGHT ? 1 : s_page_count - 1)) % s_page_count;
    s_selection = 0;
    s_selected_alert_id = 0;
    build_page();
    return;
  }
  if (key == QM_KEY_BACK) {
    s_page = 0;
    build_page();
    return;
  }
  if (s_action == NULL)
    return;
  if (s_page == 0) {
    if (s_view.finishing)
      return;
    if (key == QM_KEY_OK) {
      if (s_view.running) {
        s_confirm = true;
        build_page();
      } else
        s_action(QM_ACTION_START);
    } else if (key == QM_KEY_UP && s_view.running)
      s_action(QM_ACTION_PAUSE);
    else if (key == QM_KEY_DOWN)
      s_action(QM_ACTION_QUIET);
  } else if (s_page == 2) {
    if ((key == QM_KEY_UP || key == QM_KEY_DOWN) && s_view.alerts_count) {
      unsigned selected = 0;
      for (unsigned i = 0; i < s_view.alerts_count; i++)
        if (s_view.alerts[i].id == s_selected_alert_id) {
          selected = i;
          break;
        }
      selected =
          (selected + (key == QM_KEY_DOWN ? 1 : s_view.alerts_count - 1)) % s_view.alerts_count;
      s_selected_alert_id = selected ? s_view.alerts[selected].id : 0;
    } else if (key == QM_KEY_OK)
      s_action(QM_ACTION_QUIET);
  } else if (s_page == 5) {
    if (key == QM_KEY_OK)
      s_action(QM_ACTION_LORA);
    else if (key == QM_KEY_UP)
      s_action(QM_ACTION_LORA_PROFILE);
    else if (key == QM_KEY_DOWN)
      s_selection++;
  } else if (s_page == 6) {
    if (key == QM_KEY_OK)
      s_action(QM_ACTION_SDR);
    else if (key == QM_KEY_UP) {
      if (s_stock)
        qm_ui_open_page(QM_PAGE_SDR_SETTINGS);
      else
        s_action(QM_ACTION_SDR_MODE);
    } else if (key == QM_KEY_DOWN) {
      if (s_view.sdr.mode && s_view.sdr.state == QM_RECEIVER_LISTENING)
        s_selection++;
      else
        s_action(QM_ACTION_SDR_TUNE);
    }
  } else if (s_page == 4) {
    if (key == QM_KEY_OK)
      s_action(QM_ACTION_QUIET);
    else if (key == QM_KEY_UP && !s_view.running)
      s_action(QM_ACTION_BAUD);
  }
}
bool qm_ui_is_booting(void) {
  return s_booting;
}
unsigned qm_ui_page(void) {
  return s_page;
}

void qm_ui_configure(const qm_ui_palette_t *palette, unsigned pages) {
  if (palette != NULL)
    s_palette = *palette;
  s_stock = pages == 5;
  s_page_count = pages > 0 && pages <= QM_UI_PAGES ? pages : QM_UI_PAGES;
}
void qm_ui_deinit(void) {
  if (s_boot != NULL)
    lv_obj_delete(s_boot);
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  s_boot = s_screen = s_body = NULL;
  s_action = NULL;
  s_key_save = NULL;
  s_upload_action = NULL;
  memset(&s_upload, 0, sizeof(s_upload));
  qm_credentials_wipe(s_key_draft, sizeof(s_key_draft));
  s_booting = s_confirm = false;
}
bool qm_ui_healthy(void) {
  return !s_failed && s_screen != NULL;
}
bool qm_ui_confirming(void) {
  return s_confirm;
}
static uint32_t mapped(uint32_t value, const qm_ui_palette_t *next) {
  const uint32_t before[] = {s_palette.background,
                             s_palette.surface,
                             s_palette.accent,
                             s_palette.text,
                             s_palette.muted,
                             s_palette.rule,
                             s_palette.warning};
  const uint32_t after[] = {next->background,
                            next->surface,
                            next->accent,
                            next->text,
                            next->muted,
                            next->rule,
                            next->warning};
  for (unsigned i = 0; i < sizeof(before) / sizeof(before[0]); i++)
    if (value == before[i])
      return after[i];
  return value;
}
static void recolor(lv_obj_t *object, const qm_ui_palette_t *next) {
  if (object == NULL)
    return;
  lv_obj_set_style_bg_color(
      object,
      lv_color_hex(mapped(lv_color_to_u32(lv_obj_get_style_bg_color(object, 0)) & 0xffffff, next)),
      0);
  lv_obj_set_style_text_color(
      object,
      lv_color_hex(
          mapped(lv_color_to_u32(lv_obj_get_style_text_color(object, 0)) & 0xffffff, next)),
      0);
  lv_obj_set_style_border_color(
      object,
      lv_color_hex(
          mapped(lv_color_to_u32(lv_obj_get_style_border_color(object, 0)) & 0xffffff, next)),
      0);
  for (uint32_t i = 0; i < lv_obj_get_child_count(object); i++)
    recolor(lv_obj_get_child(object, i), next);
}
void qm_ui_retheme(const qm_ui_palette_t *palette) {
  if (palette == NULL || memcmp(&s_palette, palette, sizeof(s_palette)) == 0)
    return;
  recolor(s_screen, palette);
  recolor(s_boot, palette);
  s_palette = *palette;
}
