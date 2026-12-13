#!/usr/bin/env python3
# Copyright (c) 2025 HIGH CODE LLC
#
# TentacleOS is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# TentacleOS is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

"""Exercise the shared recorder codec with sanitizers and Python's WAV reader."""
import io
from pathlib import Path
import subprocess
import tempfile
import wave
ROOT = Path(__file__).resolve().parents[2]
SERVICE = ROOT / "firmware_p4/components/Service/media_player"
HARNESS = r"""
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "mic_recording_codec.h"
int main(void) {
  int16_t silence[3] = {0};
  assert(mic_recording_codec_normalize(silence, 3, 26000) == ESP_OK);
  assert(silence[0] == 0 && silence[2] == 0);
  int16_t tiny[] = {1, -1, 0};
  assert(mic_recording_codec_normalize(tiny, 3, 26000) == ESP_OK);
  assert(tiny[0] == 64 && tiny[1] == -64);
  int16_t full[] = {32767, -32768};
  assert(mic_recording_codec_normalize(full, 2, 16000) == ESP_OK);
  assert(full[0] == 32767 && full[1] == -32768);
  int16_t clip[] = {1000, -1000};
  assert(mic_recording_codec_normalize(clip, 2, 33000) == ESP_OK);
  assert(clip[0] == 32767 && clip[1] == -32768);
  int16_t untouched = 12;
  assert(mic_recording_codec_normalize(&untouched, 80001, 26000) == ESP_ERR_INVALID_ARG);
  assert(mic_recording_codec_normalize(&untouched, 1, INT32_MAX) == ESP_ERR_INVALID_ARG);
  assert(mic_recording_codec_normalize(&untouched, 1, 15999) == ESP_ERR_INVALID_ARG);
  assert(mic_recording_codec_normalize(NULL, 0, 26000) == ESP_ERR_INVALID_ARG);
  assert(untouched == 12);
  uint8_t header[45]; memset(header, 0xa5, sizeof(header));
  assert(mic_recording_codec_wav_header(header, 43, 1) == ESP_ERR_INVALID_ARG);
  assert(mic_recording_codec_wav_header(header, 44, 0) == ESP_ERR_INVALID_ARG);
  assert(mic_recording_codec_wav_header(header, 44, SIZE_MAX) == ESP_ERR_INVALID_ARG);
  assert(header[0] == 0xa5);
  assert(mic_recording_codec_wav_header(header, 44, 80000) == ESP_OK);
  assert(header[44] == 0xa5);
  assert(fwrite(header, 1, 44, stdout) == 44);
  for (int i = 0; i < 80000; i++) { assert(fputc(0, stdout) == 0); assert(fputc(0, stdout) == 0); }
  return 0;
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-rec-codec-") as directory:
    tmp = Path(directory)
    (tmp / "esp_err.h").write_text("typedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_ERR_INVALID_ARG 1\n")
    (tmp / "esp_log.h").write_text("#define ESP_LOGE(tag, ...) ((void)(tag))\n")
    (tmp / "test.c").write_text(HARNESS)
    binary = tmp / "test"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-I"+str(tmp), "-I"+str(SERVICE / "include"), str(SERVICE / "mic_recording_codec.c"), str(tmp / "test.c"), "-o", str(binary)], check=True)
    output = subprocess.check_output([str(binary)])
    with wave.open(io.BytesIO(output), "rb") as recording:
        assert recording.getnchannels() == 1
        assert recording.getsampwidth() == 2
        assert recording.getframerate() == 16000
        assert recording.getnframes() == 80000
        assert len(recording.readframes(80000)) == 160000
print("Recorder normalization and WAV codec checks passed (ASan/UBSan).")
