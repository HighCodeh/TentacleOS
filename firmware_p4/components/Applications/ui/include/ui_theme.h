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

#ifndef UI_THEME_H
#define UI_THEME_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"
#include "esp_err.h"

/** @brief Theme color configuration for the UI. */
typedef struct {
  lv_color_t bg_primary;
  lv_color_t bg_secondary;
  lv_color_t bg_item_top;
  lv_color_t bg_item_bot;
  lv_color_t border_accent;
  lv_color_t border_selected;
  lv_color_t border_interface;
  lv_color_t border_inactive;
  lv_color_t icon_info;
  lv_color_t icon_coverflow;
  bool icon_coverflow_original;
  lv_color_t text_main;
  lv_color_t text_secondary;
  lv_color_t screen_base;

  lv_color_t protocol_nfc;
  lv_color_t protocol_wifi;
  lv_color_t protocol_ble;
  lv_color_t protocol_subghz;
  lv_color_t protocol_rfid;
  lv_color_t protocol_ir;
  lv_color_t protocol_lora;
} ui_theme_t;

/** @brief Protocol identifiers for accent color selection. */
typedef enum {
  PROTOCOL_NONE,
  PROTOCOL_NFC,
  PROTOCOL_WIFI,
  PROTOCOL_BLE,
  PROTOCOL_SUBGHZ,
  PROTOCOL_RFID,
  PROTOCOL_IR,
  PROTOCOL_LORA,
  PROTOCOL_COUNT
} protocol_id_t;

extern ui_theme_t current_theme;

#define UI_THEME_WATERFALL_MAX 255U

/** Fixed RF intensity palette, independent of the interface accent. */
static inline lv_color_t ui_theme_get_waterfall_color(uint8_t intensity) {
  static const uint32_t WATERFALL_COLORS[] = {
      0x000020, 0x0000FF, 0x00FFFF, 0x00FF00, 0xFFFF00, 0xFF0000};
  const uint32_t segments = sizeof(WATERFALL_COLORS) / sizeof(WATERFALL_COLORS[0]) - 1;
  uint32_t position = intensity * segments;
  uint32_t index = position / UI_THEME_WATERFALL_MAX;
  if (index == segments)
    return lv_color_hex(WATERFALL_COLORS[index]);
  return lv_color_mix(lv_color_hex(WATERFALL_COLORS[index + 1]),
                      lv_color_hex(WATERFALL_COLORS[index]),
                      position % UI_THEME_WATERFALL_MAX);
}

/** Fixed RAW signal intensity palette, independent of the interface accent. */
static inline lv_color_t ui_theme_get_raw_signal_color(uint8_t intensity) {
  static const uint32_t RAW_COLORS[] = {
      0x02030A, 0x151047, 0x392076, 0x7438B5, 0xAF53D3, 0xE57E5A, 0xFFD45B, 0xFFF4D0};
  const uint32_t segments = sizeof(RAW_COLORS) / sizeof(RAW_COLORS[0]) - 1;
  uint32_t position = intensity * segments;
  uint32_t index = position / UI_THEME_WATERFALL_MAX;
  if (index == segments)
    return lv_color_hex(RAW_COLORS[index]);
  return lv_color_mix(lv_color_hex(RAW_COLORS[index + 1]),
                      lv_color_hex(RAW_COLORS[index]),
                      position % UI_THEME_WATERFALL_MAX);
}

/** @brief Initialize the theme system from config or fallback. */
void ui_theme_init(void);

/** @brief Load a built-in theme by index. */
void ui_theme_load_idx(int color_idx);

/** @brief Load a theme by name from SD or flash. */
// Returns ESP_ERR_INVALID_SIZE without changing the theme when the name cannot fit.
esp_err_t ui_theme_load_from_name(const char *theme_name);

/** @brief Load theme from the stored config file. */
void ui_theme_load_from_sd(void);

/** @brief Set the active protocol for accent color. */
void ui_theme_set_protocol(protocol_id_t protocol);

/** @brief Get the accent color for the active protocol. */
lv_color_t ui_theme_get_accent(void);

#ifdef __cplusplus
}
#endif

#endif // UI_THEME_H
