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

"""Exercise shared spectrum processing with explicit DSP/heap fakes."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
MEDIA = ROOT / "firmware_p4/components/Service/media_player"
with tempfile.TemporaryDirectory(prefix="highboy-spectrum-") as directory:
    p = Path(directory)
    (p/"esp_err.h").write_text("#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_ERR_INVALID_STATE 4\n#define ESP_ERR_INVALID_ARG 2\n#define ESP_ERR_NO_MEM 3\nconst char *esp_err_to_name(int);\n")
    (p/"esp_log.h").write_text("#define ESP_LOGE(tag,...) ((void)(tag))\n")
    (p/"esp_heap_caps.h").write_text("#include <stddef.h>\n#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_8BIT 2\nvoid *heap_caps_calloc(size_t,size_t,int);\n")
    (p/"esp_dsp.h").write_text("#define CONFIG_DSP_MAX_FFT_SIZE 512\nint dsps_fft2r_init_fc32(float*,int);void dsps_wind_hann_f32(float*,int);int dsps_fft2r_fc32(float*,int);int dsps_bit_rev_fc32(float*,int);int dsps_cplx2reC_fc32(float*,int);\n")
    (p/"test.c").write_text(r"""
#include "audio_spectrum_math.h"
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
static int fail_alloc,fail_init,fail_transform,calls;
void *heap_caps_calloc(size_t n,size_t size,int caps){assert(caps==3);return fail_alloc?NULL:calloc(n,size);}
const char *esp_err_to_name(int error){return "test";}
int dsps_fft2r_init_fc32(float *table,int size){assert(!table&&size==512);return fail_init;}
void dsps_wind_hann_f32(float *window,int count){for(int i=0;i<count;i++)window[i]=1;}
int dsps_fft2r_fc32(float *data,int count){calls++;assert(count==512);return fail_transform;}
int dsps_bit_rev_fc32(float *data,int count){calls++;return fail_transform;}
int dsps_cplx2reC_fc32(float *data,int count){calls++;return fail_transform;}
int main(void){
 audio_spectrum_math_t *context=(void*)1;
 assert(audio_spectrum_math_create(NULL)==ESP_ERR_INVALID_ARG);
 fail_alloc=1;assert(audio_spectrum_math_create(&context)==ESP_ERR_NO_MEM&&!context);
 fail_alloc=0;fail_init=77;assert(audio_spectrum_math_create(&context)==77&&!context);
 fail_init=0;assert(audio_spectrum_math_create(&context)==0&&context);
 int16_t samples[512]={0};audio_spectrum_math_frame_t frame;
 assert(audio_spectrum_math_process(NULL,samples,&frame)==ESP_ERR_INVALID_ARG);
 assert(audio_spectrum_math_process(context,NULL,&frame)==ESP_ERR_INVALID_ARG);
 assert(audio_spectrum_math_process(context,samples,NULL)==ESP_ERR_INVALID_ARG);
 assert(audio_spectrum_math_process(context,samples,&frame)==0&&calls==3);
 assert(frame.peak_db==-60&&!frame.is_clipped);
 for(int i=0;i<24;i++)assert(frame.bands[i]==0);
 for(int i=0;i<512;i++)samples[i]=INT16_MIN;
 assert(audio_spectrum_math_process(context,samples,&frame)==0);
 assert(frame.is_clipped&&frame.peak_db==0);
 for(int i=0;i<24;i++)assert(isfinite(frame.bands[i])&&frame.bands[i]>=0&&frame.bands[i]<=1);
 audio_spectrum_math_frame_t saved=frame;
 fail_transform=81;assert(audio_spectrum_math_process(context,samples,&frame)==81);
 assert(!memcmp(&saved,&frame,sizeof(frame)));
 audio_spectrum_math_destroy(context);audio_spectrum_math_destroy(NULL);
 return 0;
}
""")
    subprocess.run(["clang", "-std=c11", "-fsanitize=address,undefined", "-g",
                    "-I"+str(p), "-I"+str(MEDIA/"include"),
                    str(MEDIA/"audio_spectrum_math.c"), str(p/"test.c"), "-lm", "-o", str(p/"test")], check=True)
    subprocess.run([str(p/"test")], check=True)
print("Spectrum PSRAM allocation, bounds, clipping and failure publication passed (DSP fakes)")
