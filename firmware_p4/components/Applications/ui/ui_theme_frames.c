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

#include "ui_theme_frames.h"

#include <string.h>

static const char *TAG __attribute__((unused)) = "UI_THEME_FRAMES";

#define FRAME_CHANNEL_MAX       255U
#define FRAME_PIXEL_BYTES       4U
#define FRAME_BLUE              0U
#define FRAME_GREEN             1U
#define FRAME_RED               2U
#define FRAME_ALPHA             3U
#define FRAME_NEUTRAL_TOLERANCE 8U

void ui_theme_frames_apply(const char *path,
                           const char *file,
                           lv_draw_buf_t *buffer,
                           lv_color_t accent) {
  static const char prefix[] = "/assets/frames/";
  if (path == NULL || file == NULL || buffer == NULL ||
      strncmp(path, prefix, sizeof(prefix) - 1) != 0 || strcmp(path, file) != 0 ||
      buffer->header.cf != LV_COLOR_FORMAT_ARGB8888 ||
      buffer->header.stride < buffer->header.w * FRAME_PIXEL_BYTES)
    return;
  const bool is_base =
      strncmp(path + sizeof(prefix) - 1, "base_frame_", sizeof("base_frame_") - 1) == 0;
  const uint8_t channels[] = {accent.blue, accent.green, accent.red};
  for (uint32_t y = 0; y < buffer->header.h; y++) {
    uint8_t *row = buffer->data + y * buffer->header.stride;
    for (uint32_t x = 0; x < buffer->header.w; x++) {
      uint8_t *pixel = row + x * FRAME_PIXEL_BYTES;
      if (pixel[FRAME_ALPHA] == 0)
        continue;
      uint32_t low = LV_MIN(pixel[FRAME_RED], LV_MIN(pixel[FRAME_GREEN], pixel[FRAME_BLUE]));
      uint32_t high = LV_MAX(pixel[FRAME_RED], LV_MAX(pixel[FRAME_GREEN], pixel[FRAME_BLUE]));
      uint32_t chroma = high - low;
      if (is_base && chroma <= FRAME_NEUTRAL_TOLERANCE)
        continue;
      for (uint32_t channel = 0; channel < FRAME_ALPHA; channel++)
        pixel[channel] = is_base ? low + chroma * channels[channel] / FRAME_CHANNEL_MAX
                                 : high * channels[channel] / FRAME_CHANNEL_MAX;
    }
  }
}
