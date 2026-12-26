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



#include "sdr_fft.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#define PI 3.14159265358979323846
static uint8_t iq[SDR_FFT_SIZE * 2];
static float workspace[SDR_FFT_SIZE * 2];
static int8_t bins[SDR_FFT_BINS];
static void tone(int frequency_bin) {
  for (unsigned i = 0; i < SDR_FFT_SIZE; ++i) {
    double phase = 2 * PI * frequency_bin * i / SDR_FFT_SIZE;
    iq[2*i] = (uint8_t)lround(128 + 64*cos(phase));
    iq[2*i+1] = (uint8_t)lround(128 + 64*sin(phase));
  }
  sdr_fft_compute(iq,workspace,bins);
  unsigned max = 0;
  for (unsigned i=1;i<SDR_FFT_BINS;++i) if (bins[i]>bins[max]) max=i;
  assert(max == (frequency_bin + SDR_FFT_SIZE / 2) / 2);
  assert(bins[max]>=-7 && bins[max]<=-5);
}
int main(void) {
  memset(iq,128,sizeof(iq));sdr_fft_compute(iq,workspace,bins);
  for (unsigned i=0;i<SDR_FFT_BINS;++i) assert(bins[i]==-100);
  tone(32);tone(-80);tone(200);tone(-220);
  memset(iq,255,sizeof(iq));sdr_fft_compute(iq,workspace,bins);
  for (unsigned i=0;i<SDR_FFT_BINS;++i) assert(bins[i]==-100);
  puts("PASS: FFT positive/negative tone positions, dBFS normalization and DC rejection");
}
