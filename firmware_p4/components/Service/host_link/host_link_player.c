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

#include "host_link_player.h"

#include <string.h>
#include <strings.h>

#include "esp_log.h"
#include "media_player.h"
#include "mp4_meta.h"
#include "led_control.h"
#include "spi_protocol.h"

#define PLAYER_STATUS_BYTES        18U
#define VIDEO_INFO_BYTES           210U
#define VIDEO_COVER_BYTES          9U
#define VIDEO_COVER_OFFSET         1U
#define VIDEO_COVER_SIZE_OFFSET    5U
#define VIDEO_INFO_DURATION_OFFSET 200U
#define VIDEO_INFO_WIDTH_OFFSET    204U
#define VIDEO_INFO_HEIGHT_OFFSET   206U
#define VIDEO_INFO_CODEC_OFFSET    208U
#define VIDEO_INFO_AUDIO_OFFSET    209U
static const char *TAG = "HOST_PLAYER";
static char s_owner;

bool host_player_is_active(void) {
  return media_player_is_owned_by(&s_owner);
}

void host_player_stop(void) {
  media_player_stop(&s_owner);
}

uint8_t host_player_handle(uint16_t command,
                           const uint8_t *payload,
                           uint16_t length,
                           uint8_t *out,
                           uint16_t capacity,
                           uint16_t *out_length) {
  if (out == NULL || out_length == NULL || (length != 0 && payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  switch (command) {
    case SPI_ID_AUDIO_VIDEO_COVER:
    case SPI_ID_AUDIO_VIDEO_INFO: {
      const uint16_t response_size =
          command == SPI_ID_AUDIO_VIDEO_COVER ? VIDEO_COVER_BYTES : VIDEO_INFO_BYTES;
      if (length == 0 || length >= MEDIA_PLAYER_PATH_MAX || capacity < response_size ||
          memchr(payload, 0, length) != NULL)
        return SPI_STATUS_INVALID_ARG;
      char path[MEDIA_PLAYER_PATH_MAX];
      memcpy(path, payload, length);
      path[length] = '\0';
      const char *extension = strrchr(path, '.');
      if ((strncmp(path, "/sdcard/", strlen("/sdcard/")) != 0 &&
           strncmp(path, "/assets/", strlen("/assets/")) != 0) ||
          strstr(path, "..") != NULL || strchr(path, '\\') != NULL || extension == NULL ||
          (strcasecmp(extension, ".mp4") != 0 && strcasecmp(extension, ".m4v") != 0 &&
           strcasecmp(extension, ".mov") != 0))
        return SPI_STATUS_INVALID_ARG;
      mp4_meta_t metadata;
      if (!mp4_meta_parse(path, &metadata)) {
        ESP_LOGW(TAG, "Cannot inspect video metadata");
        led_signal_warning();
        return SPI_STATUS_ERROR;
      }
      if (command == SPI_ID_AUDIO_VIDEO_COVER) {
        memset(out, 0, VIDEO_COVER_BYTES);
        if (metadata.cover_fmt != MP4_COVER_NONE && metadata.cover_size != 0 &&
            metadata.cover_off > 0 && (uint64_t)metadata.cover_off <= UINT32_MAX &&
            metadata.cover_size <= UINT32_MAX - (uint64_t)metadata.cover_off) {
          const uint32_t cover_offset = (uint32_t)metadata.cover_off;
          out[0] = metadata.cover_fmt;
          memcpy(out + VIDEO_COVER_OFFSET, &cover_offset, sizeof(cover_offset));
          memcpy(out + VIDEO_COVER_SIZE_OFFSET, &metadata.cover_size, sizeof(uint32_t));
        }
        *out_length = VIDEO_COVER_BYTES;
        return SPI_STATUS_OK;
      }
      memset(out, 0, VIDEO_INFO_BYTES);
      size_t offset = 0;
      memcpy(out + offset, metadata.title, sizeof(metadata.title));
      offset += sizeof(metadata.title);
      memcpy(out + offset, metadata.artist, sizeof(metadata.artist));
      offset += sizeof(metadata.artist);
      memcpy(out + offset, metadata.album, sizeof(metadata.album));
      offset += sizeof(metadata.album);
      memcpy(out + offset, metadata.year, sizeof(metadata.year));
      memcpy(out + VIDEO_INFO_DURATION_OFFSET, &metadata.duration_sec, sizeof(uint32_t));
      memcpy(out + VIDEO_INFO_WIDTH_OFFSET, &metadata.width, sizeof(uint16_t));
      memcpy(out + VIDEO_INFO_HEIGHT_OFFSET, &metadata.height, sizeof(uint16_t));
      out[VIDEO_INFO_CODEC_OFFSET] = metadata.vcodec;
      out[VIDEO_INFO_AUDIO_OFFSET] = metadata.has_audio;
      *out_length = VIDEO_INFO_BYTES;
      return SPI_STATUS_OK;
    }
    case SPI_ID_AUDIO_PLAYER_START: {
      if (length == 0 || length >= MEDIA_PLAYER_PATH_MAX || memchr(payload, 0, length) != NULL)
        return SPI_STATUS_INVALID_ARG;
      char path[MEDIA_PLAYER_PATH_MAX];
      memcpy(path, payload, length);
      path[length] = '\0';
      esp_err_t error = media_player_start(path, &s_owner);
      if (error != ESP_OK) {
        ESP_LOGW(TAG, "Cannot start playback: %s", esp_err_to_name(error));
        return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
      }
      return SPI_STATUS_OK;
    }
    case SPI_ID_AUDIO_PLAYER_STOP:
      if (length != 0)
        return SPI_STATUS_INVALID_ARG;
      host_player_stop();
      return SPI_STATUS_OK;
    case SPI_ID_AUDIO_PLAYER_PAUSE:
      if (length != 1 || payload[0] > 1)
        return SPI_STATUS_INVALID_ARG;
      if (!host_player_is_active())
        return SPI_STATUS_BUSY;
      media_player_pause(&s_owner, payload[0] != 0);
      return SPI_STATUS_OK;
    case SPI_ID_AUDIO_PLAYER_SEEK: {
      if (length != sizeof(uint32_t))
        return SPI_STATUS_INVALID_ARG;
      uint32_t position_ms;
      memcpy(&position_ms, payload, sizeof(position_ms));
      esp_err_t error = media_player_seek(&s_owner, position_ms);
      if (error == ESP_ERR_NOT_SUPPORTED)
        return SPI_STATUS_UNSUPPORTED;
      return error == ESP_OK ? SPI_STATUS_OK : SPI_STATUS_BUSY;
    }
    case SPI_ID_AUDIO_PLAYER_STATUS: {
      if (length != 0 || capacity < PLAYER_STATUS_BYTES)
        return SPI_STATUS_INVALID_ARG;
      media_player_status_t status;
      media_player_status(&status);
      out[0] = status.active;
      out[1] = status.paused;
      memcpy(out + 2, &status.position_ms, sizeof(uint32_t));
      memcpy(out + 6, &status.duration_ms, sizeof(uint32_t));
      memcpy(out + 10, &status.sample_rate, sizeof(uint32_t));
      memcpy(out + 14, &status.error, sizeof(uint32_t));
      *out_length = PLAYER_STATUS_BYTES;
      return SPI_STATUS_OK;
    }
    default:
      return SPI_STATUS_UNSUPPORTED;
  }
}
