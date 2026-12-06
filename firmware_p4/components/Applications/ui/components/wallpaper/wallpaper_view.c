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

#include "wallpaper_view.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "assets_manager.h"
#include "misc/cache/instance/lv_image_cache.h"
#include "draw/lv_image_decoder_private.h"
#include "libs/lodepng/lodepng.h"
#include "power_policy.h"
#include "ui_metrics.h"
#include "ui_theme.h"
#include "wallpaper_stream.h"
#define POLL_MS                  50U
#define IMAGE_BYTES_MAX          (2U * 1024U * 1024U)
#define GIF_BYTES_MAX            (2U * 1024U * 1024U)
#define IMAGE_PIXELS_MAX         (4U * WALLPAPER_MAX_PIXELS)
#define IMAGE_DIM_MAX            1024U
#define PNG_HEADER_BYTES         33U
#define PNG_SCAN_BYTES_PER_PIXEL 8U
#define PNG_METADATA_BYTES_MAX   (16U * 1024U)
#define GIF_PIXELS_MAX           WALLPAPER_MAX_PIXELS
#define LV_PATH_BYTES            (TOS_WALLPAPER_PATH_SIZE + 3)
#define DIM_MAX                  80
static const char *TAG = "WALLPAPER_VIEW";
struct wallpaper_view {
  lv_obj_t *layer, *image;
  lv_timer_t *timer;
  wallpaper_stream_t *stream;
  uint16_t *pixels;
  lv_image_dsc_t descriptor;
  lv_draw_buf_t *png_buffer;
  uint32_t version;
  char source[LV_PATH_BYTES];
  bool is_gif, is_ready, is_failed, is_paused, has_motion;
  int fit;
};
static const char *extension(const char *path) {
  const char *dot = path != NULL ? strrchr(path, '.') : NULL;
  return dot != NULL ? dot : "";
}
bool wallpaper_view_supports(const char *filename) {
  const char *ext = extension(filename);
  return strcasecmp(ext, ".png") == 0 || strcasecmp(ext, ".jpg") == 0 ||
         strcasecmp(ext, ".jpeg") == 0 || strcasecmp(ext, ".gif") == 0 ||
         strcasecmp(ext, ".hwp") == 0;
}
static bool valid_path(const char *path) {
  const char *prefix = "/sdcard/wallpapers/";
  return path != NULL && strncmp(path, prefix, strlen(prefix)) == 0 &&
         strstr(path, "/../") == NULL && strstr(path, "/./") == NULL &&
         wallpaper_view_supports(path);
}
static void fit(wallpaper_view_t *view) {
  lv_obj_set_size(view->image, ui_screen_w(), ui_screen_h());
  lv_image_set_inner_align(view->image,
                           view->fit == TOS_WALLPAPER_CONTAIN ? LV_IMAGE_ALIGN_CONTAIN
                                                              : LV_IMAGE_ALIGN_COVER);
  lv_image_set_antialias(view->image, true);
  lv_obj_center(view->image);
}
static void release_media(wallpaper_view_t *view) {
  if (view->timer != NULL) {
    lv_timer_delete(view->timer);
    view->timer = NULL;
  }
  if (view->image != NULL) {
    lv_obj_delete(view->image);
    view->image = NULL;
  }
  wallpaper_stream_close(view->stream);
  view->stream = NULL;
  lv_image_cache_drop(&view->descriptor);
  if (view->source[0] != '\0')
    lv_image_cache_drop(view->source);
  if (view->png_buffer != NULL) {
    lv_draw_buf_destroy(view->png_buffer);
    view->png_buffer = NULL;
  }
  free(view->pixels);
  view->pixels = NULL;
}
static void failed(wallpaper_view_t *view) {
  if (view->is_failed)
    return;
  view->is_failed = true;
  view->is_ready = false;
  release_media(view);
  ESP_LOGW(TAG, "Wallpaper unavailable; using theme background");
}
static bool image_dimensions_valid(uint32_t width, uint32_t height) {
  return width != 0 && height != 0 && width <= IMAGE_DIM_MAX && height <= IMAGE_DIM_MAX &&
         (uint64_t)width * height <= IMAGE_PIXELS_MAX;
}
static bool jpeg_signature_valid(const char *path) {
  static const uint8_t signature[] = {0xFF, 0xD8, 0xFF};
  uint8_t header[sizeof(signature)];
  FILE *file = fopen(path, "rb");
  if (file == NULL)
    return false;
  size_t bytes = fread(header, 1, sizeof(header), file);
  fclose(file);
  return bytes == sizeof(header) && memcmp(header, signature, sizeof(header)) == 0;
}
static bool load_png(wallpaper_view_t *view, const char *path, size_t file_size) {
  bool loaded = false;
  FILE *file = fopen(path, "rb");
  uint8_t *encoded = NULL;
  uint8_t header[PNG_HEADER_BYTES];
  unsigned width = 0, height = 0;
  LodePNGState state;
  lodepng_state_init(&state);
  if (file == NULL || fread(header, 1, sizeof(header), file) != sizeof(header) ||
      lodepng_inspect(&width, &height, &state, header, sizeof(header)) != 0 ||
      !image_dimensions_valid(width, height))
    goto cleanup;
  encoded = heap_caps_malloc(file_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (encoded == NULL) {
    ESP_LOGE(TAG, "No PSRAM for PNG input");
    goto cleanup;
  }
  if (fseek(file, 0, SEEK_SET) != 0 || fread(encoded, 1, file_size, file) != file_size ||
      memcmp(encoded, header, sizeof(header)) != 0)
    goto cleanup;
  // Bound inflation before decoding, including corrupt compressed streams.
  state.decoder.zlibsettings.max_output_size =
      IMAGE_PIXELS_MAX * PNG_SCAN_BYTES_PER_PIXEL + IMAGE_DIM_MAX * PNG_SCAN_BYTES_PER_PIXEL;
  state.decoder.read_text_chunks = 0;
  state.decoder.remember_unknown_chunks = 0;
  state.decoder.max_icc_size = PNG_METADATA_BYTES_MAX;
  state.decoder.max_text_size = PNG_METADATA_BYTES_MAX;
  if (lodepng_decode(
          (unsigned char **)&view->png_buffer, &width, &height, &state, encoded, file_size) != 0 ||
      view->png_buffer == NULL)
    goto cleanup;
  lv_color32_t *pixels = (lv_color32_t *)view->png_buffer->data;
  for (size_t i = 0; i < (size_t)width * height; ++i) {
    uint8_t blue = pixels[i].blue;
    pixels[i].blue = pixels[i].red;
    pixels[i].red = blue;
  }
  lv_draw_buf_to_image(view->png_buffer, &view->descriptor);
  view->image = lv_image_create(view->layer);
  if (view->image == NULL)
    goto cleanup;
  lv_image_set_src(view->image, &view->descriptor);
  loaded = true;
cleanup:
  if (file != NULL)
    fclose(file);
  free(encoded);
  lodepng_state_cleanup(&state);
  return loaded;
}
static void update(lv_timer_t *timer) {
  wallpaper_view_t *view = lv_timer_get_user_data(timer);
  if (view->is_failed)
    return;
  bool paused = !view->has_motion || power_policy_is_asleep();
  wallpaper_stream_pause(view->stream, paused);
  if (view->is_gif && paused != view->is_paused) {
    if (paused)
      lv_gif_pause(view->image);
    else
      lv_gif_resume(view->image);
  }
  view->is_paused = paused;
  if (view->stream == NULL)
    return;
  wallpaper_snapshot_t state;
  esp_err_t error = wallpaper_stream_copy(view->stream, NULL, 0, &state);
  if (error == ESP_ERR_NOT_FINISHED || error == ESP_ERR_TIMEOUT)
    return;
  if (error != ESP_OK) {
    failed(view);
    return;
  }
  if (view->version == state.version)
    return;
  lv_image_cache_drop(&view->descriptor);
  error = wallpaper_stream_copy(view->stream, view->pixels, WALLPAPER_MAX_PIXELS, &state);
  if (error == ESP_ERR_TIMEOUT)
    return;
  if (error != ESP_OK) {
    failed(view);
    return;
  }
  view->version = state.version;
  view->descriptor.header.magic = LV_IMAGE_HEADER_MAGIC;
  view->descriptor.header.cf = LV_COLOR_FORMAT_RGB565;
  view->descriptor.header.w = state.info.width;
  view->descriptor.header.h = state.info.height;
  view->descriptor.header.stride = state.info.width * sizeof(uint16_t);
  view->descriptor.data = (uint8_t *)view->pixels;
  view->descriptor.data_size = state.info.width * state.info.height * sizeof(uint16_t);
  lv_image_set_src(view->image, &view->descriptor);
  fit(view);
  lv_obj_invalidate(view->image);
  view->is_ready = true;
}
wallpaper_view_t *wallpaper_view_create(lv_obj_t *parent, const tos_wallpaper_config_t *config) {
  if (parent == NULL || config == NULL)
    return NULL;
  wallpaper_view_t *view = heap_caps_calloc(1, sizeof(*view), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (view == NULL) {
    ESP_LOGE(TAG, "Cannot allocate wallpaper view");
    return NULL;
  }
  view->fit = config->fit;
  view->has_motion = config->motion;
  view->layer = lv_obj_create(parent);
  if (view->layer == NULL)
    goto fail;
  lv_obj_move_background(view->layer);
  lv_obj_remove_style_all(view->layer);
  lv_obj_remove_flag(view->layer, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(view->layer, ui_screen_w(), ui_screen_h());
  lv_obj_set_style_bg_color(view->layer, current_theme.screen_base, 0);
  lv_obj_set_style_bg_opa(view->layer, LV_OPA_COVER, 0);
  if (config->kind == TOS_WALLPAPER_THEME) {
    view->is_ready = true;
    return view;
  }
  if (config->kind == TOS_WALLPAPER_OCTOBIT) {
    const lv_image_dsc_t *art = assets_get("/assets/img/image.bin");
    if (art == NULL)
      goto fail;
    view->image = lv_image_create(view->layer);
    if (view->image == NULL)
      goto fail;
    lv_image_set_src(view->image, art);
    view->fit = TOS_WALLPAPER_CONTAIN;
    fit(view);
    view->is_ready = true;
    return view;
  }
  if (config->kind != TOS_WALLPAPER_FILE || !valid_path(config->path))
    goto fail;
  struct stat status;
  if (stat(config->path, &status) != 0 || !S_ISREG(status.st_mode) || status.st_size <= 0)
    goto fail;
  const char *ext = extension(config->path);
  if (strcasecmp(ext, ".hwp") == 0) {
    view->pixels = heap_caps_malloc(WALLPAPER_MAX_PIXELS * sizeof(uint16_t),
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    view->image = lv_image_create(view->layer);
    if (view->pixels == NULL || view->image == NULL ||
        wallpaper_stream_open(config->path, &view->stream) != ESP_OK)
      goto fail;
  } else {
    if (status.st_size > IMAGE_BYTES_MAX)
      goto fail;
    snprintf(view->source, sizeof(view->source), "A:%s", config->path + 1);
    if (strcasecmp(ext, ".gif") == 0) {
      uint8_t header[10];
      FILE *file = fopen(config->path, "rb");
      if (file == NULL)
        goto fail;
      size_t size = fread(header, 1, sizeof(header), file);
      fclose(file);
      if (size != sizeof(header) || (memcmp(header, "GIF87a", 6) && memcmp(header, "GIF89a", 6)))
        goto fail;
      uint32_t w = header[6] | (header[7] << 8), h = header[8] | (header[9] << 8);
      if (status.st_size > GIF_BYTES_MAX || !w || !h || w * h > GIF_PIXELS_MAX ||
          w > WALLPAPER_MAX_DIM || h > WALLPAPER_MAX_DIM)
        goto fail;
      view->is_gif = true;
      view->image = lv_gif_create(view->layer);
      if (view->image == NULL)
        goto fail;
      lv_gif_set_color_format(view->image, LV_COLOR_FORMAT_RGB565);
      lv_gif_set_src(view->image, view->source);
      if (!lv_gif_is_loaded(view->image))
        goto fail;
      lv_gif_set_loop_count(view->image, -1);
    } else if (strcasecmp(ext, ".png") == 0) {
      if (!load_png(view, config->path, (size_t)status.st_size))
        goto fail;
    } else {
      if (!jpeg_signature_valid(config->path))
        goto fail;
      lv_image_header_t info;
      if (lv_image_decoder_get_info(view->source, &info) != LV_RESULT_OK ||
          !image_dimensions_valid(info.w, info.h))
        goto fail;
      lv_image_decoder_dsc_t decoder;
      memset(&decoder, 0, sizeof(decoder));
      if (lv_image_decoder_open(&decoder, view->source, NULL) != LV_RESULT_OK)
        goto fail;
      lv_image_decoder_close(&decoder);
      view->image = lv_image_create(view->layer);
      if (view->image == NULL)
        goto fail;
      lv_image_set_src(view->image, view->source);
    }
    fit(view);
    view->is_ready = true;
  }
  lv_obj_t *shade = lv_obj_create(view->layer);
  if (shade == NULL)
    goto fail;
  lv_obj_remove_style_all(shade);
  lv_obj_set_size(shade, ui_screen_w(), ui_screen_h());
  lv_obj_remove_flag(shade, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_bg_color(shade, current_theme.screen_base, 0);
  int dim = config->dim < 0 ? 0 : (config->dim > DIM_MAX ? DIM_MAX : config->dim);
  lv_obj_set_style_bg_opa(shade, (lv_opa_t)(dim * LV_OPA_COVER / 100), 0);
  if (view->stream != NULL || view->is_gif) {
    view->timer = lv_timer_create(update, POLL_MS, view);
    if (view->timer == NULL)
      goto fail;
    update(view->timer);
  }
  return view;
fail:
  failed(view);
  return view;
}
bool wallpaper_view_failed(const wallpaper_view_t *view) {
  return view == NULL || view->is_failed;
}
bool wallpaper_view_ready(const wallpaper_view_t *view) {
  return view != NULL && view->is_ready && !view->is_failed;
}
void wallpaper_view_destroy(wallpaper_view_t *view) {
  if (view == NULL)
    return;
  release_media(view);
  if (view->layer != NULL)
    lv_obj_delete(view->layer);
  free(view);
}
