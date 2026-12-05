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

#ifndef THERMALVIEW_DRAWING_H
#define THERMALVIEW_DRAWING_H

#include "../nrfview/font.h"

static uint32_t s_ink;

static int view_width(void) { return s_landscape ? PANEL_HEIGHT : PANEL_WIDTH; }
static int view_height(void) { return s_landscape ? PANEL_WIDTH : PANEL_HEIGHT; }
static unsigned frame_index(int x, int y) {
  return s_landscape ? (unsigned)(x * PANEL_WIDTH + PANEL_WIDTH - 1 - y)
                     : (unsigned)(y * PANEL_WIDTH + x);
}
static uint16_t rgb565(uint32_t color) {
  return ((color >> 8) & 0xF800U) | ((color >> 5) & 0x7E0U) | ((color >> 3) & 0x1FU);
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
static void pixel(int x, int y, uint32_t color) {
  if (x >= 0 && x < view_width() && y >= 0 && y < view_height())
    s_frame[frame_index(x, y)] = rgb565(color);
}
static void box(thermalview_rect_t rect, uint32_t color, int radius) {
  if (rect.w <= 0 || rect.h <= 0)
    return;
  if (radius > rect.w / 2) radius = rect.w / 2;
  if (radius > rect.h / 2) radius = rect.h / 2;
  for (int y = 0; y < rect.h; y++) {
    for (int x = 0; x < rect.w; x++) {
      int dx = x < radius ? radius - x - 1 : x >= rect.w - radius ? x - (rect.w - radius) : 0;
      int dy = y < radius ? radius - y - 1 : y >= rect.h - radius ? y - (rect.h - radius) : 0;
      if (dx * dx + dy * dy <= radius * radius)
        pixel(rect.x + x, rect.y + y, color);
    }
  }
}
static void card(thermalview_rect_t rect, bool selected) {
  box(rect, selected ? s_theme.accent : blend(s_theme.background, s_theme.border, 110U), 8);
  rect.x++; rect.y++; rect.w -= 2; rect.h -= 2;
  box(rect, selected ? blend(s_theme.selection, s_theme.accent, 38U) : s_theme.selection, 7);
}
static const glyph_t *font(unsigned size) {
  return size == FONT_SMALL ? FONT_12 : size == FONT_BODY ? FONT_15 : size == FONT_TITLE ? FONT_24 : FONT_36;
}
static const uint8_t *font_data(unsigned size) {
  return size == FONT_SMALL ? FONT_12_DATA : size == FONT_BODY ? FONT_15_DATA : size == FONT_TITLE ? FONT_24_DATA : FONT_36_DATA;
}
static int text_width(unsigned size, const char *text) {
  int width = 0;
  while (*text) {
    unsigned c = (uint8_t)*text++;
    if (c >= ASCII_FIRST && c <= ASCII_LAST) width += font(size)[c - ASCII_FIRST].advance;
  }
  return width;
}
static void label(int x, int y, unsigned size, const char *text) {
  const glyph_t *glyphs = font(size);
  const uint8_t *data = font_data(size);
  while (*text) {
    unsigned c = (uint8_t)*text++;
    if (c < ASCII_FIRST || c > ASCII_LAST) c = '?';
    const glyph_t *glyph = &glyphs[c - ASCII_FIRST];
    for (unsigned row = 0; row < glyph->h; row++) {
      for (unsigned col = 0; col < glyph->w; col++) {
        int px = x + glyph->x + (int)col, py = y + glyph->y + (int)row;
        unsigned alpha = data[glyph->offset + row * glyph->w + col];
        if (alpha && px >= 0 && px < view_width() && py >= 0 && py < view_height())
          pixel(px, py, blend(unpack(s_frame[frame_index(px, py)]), s_ink, alpha));
      }
    }
    x += glyph->advance;
  }
}
static void centered(int y, unsigned size, const char *text) {
  label((view_width() - text_width(size, text)) / 2, y, size, text);
}
static void wrapped(int y, const char *text) {
  for (unsigned row = 0; row < 3U && *text; row++) {
    char line[DETAIL_WIDTH];
    unsigned length = 0, space = 0;
    while (text[length] && length < sizeof(line) - 1U) {
      line[length] = text[length]; line[length + 1U] = 0;
      if (text_width(FONT_SMALL, line) > view_width() - 38) break;
      if (text[length] == ' ') space = length;
      length++;
    }
    if (text[length] && space) length = space;
    if (!length) break;
    memcpy(line, text, length); line[length] = 0;
    centered(y + (int)row * 17, FONT_SMALL, line);
    text += length;
    while (*text == ' ') text++;
  }
}
static esp_err_t present(void) {
  int min_x = PANEL_WIDTH, min_y = PANEL_HEIGHT, max_x = -1, max_y = -1;
  if (!s_previous_valid) {
    min_x = 0; min_y = 0; max_x = PANEL_WIDTH - 1; max_y = PANEL_HEIGHT - 1;
  } else {
    for (int y = 0; y < PANEL_HEIGHT; y++) {
      for (int x = 0; x < PANEL_WIDTH; x++) {
        unsigned at = (unsigned)(y * PANEL_WIDTH + x);
        if (s_frame[at] != s_previous[at]) {
          if (x < min_x) min_x = x;
          if (x > max_x) max_x = x;
          if (y < min_y) min_y = y;
          if (y > max_y) max_y = y;
        }
      }
    }
  }
  if (max_x < min_x) return ESP_OK;
  int width = max_x - min_x + 1, height = max_y - min_y + 1;
  for (int y = 0; y < height; y++)
    memcpy(s_previous + (size_t)y * width,
           s_frame + (size_t)(min_y + y) * PANEL_WIDTH + min_x, (size_t)width * sizeof(*s_frame));
  esp_err_t error = s_api->ui->canvas_blit(s_previous, min_x, min_y, width, height);
  if (error == ESP_OK) {
    memcpy(s_previous, s_frame, FRAME_BYTES);
    s_previous_valid = true;
  } else {
    s_previous_valid = false;
  }
  return error;
}

#endif
