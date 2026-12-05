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

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "sdr_dsp.h"
#define PI 3.14159265358979323846
int main(void) {
 sdr_dsp_t *d=calloc(1,sizeof(*d));assert(d);uint8_t iq[16384];int16_t bins[SDR_BINS],pcm[SDR_AUDIO_MAX];
 sdr_dsp_init(d,SDR_MODE_SPECTRUM);
 for(unsigned n=0;n<SDR_FFT_SIZE;n++){double a=2*PI*40*n/SDR_FFT_SIZE;iq[2*n]=lround(127.5+63.75*cos(a));iq[2*n+1]=lround(127.5+63.75*sin(a));}
 sdr_dsp_spectrum(d,iq,bins);unsigned peak=0;for(unsigned i=1;i<SDR_BINS;i++)if(bins[i]>bins[peak])peak=i;
 assert(peak==148);assert(bins[peak]>-65&&bins[peak]<-55);
 sdr_dsp_init(d,SDR_MODE_SPECTRUM);for(unsigned n=0;n<sizeof(iq);n++)iq[n]=128;
 sdr_dsp_spectrum(d,iq,bins);for(unsigned i=0;i<SDR_BINS;i++)assert(bins[i]==-1200);
 for(unsigned mode=SDR_MODE_WFM;mode<=SDR_MODE_AM;mode++) {
  sdr_dsp_init(d,mode);double phase=0,sum_sq=0,corr_s=0,corr_c=0;unsigned output=0;
  for(unsigned block=0;block<20;block++) {
   for(unsigned n=0;n<8192;n++) {
    unsigned t=block*8192+n;double sound=sin(2*PI*1000*t/240000.0),amp=mode==SDR_MODE_AM?50*(1+0.5*sound):80;
    phase+=2*PI*(mode==SDR_MODE_WFM?30000:mode==SDR_MODE_NFM?2000:20000)*sound/240000.0;
    if(mode==SDR_MODE_AM)phase=2*PI*2000*t/240000.0;
    iq[2*n]=lround(127.5+amp*cos(phase));iq[2*n+1]=lround(127.5+amp*sin(phase));
   }
   size_t count=sdr_dsp_audio(d,iq,sizeof(iq),pcm,SDR_AUDIO_MAX);assert(count>=819&&count<=820);
   for(size_t i=0;i<count;i++,output++)if(output>2400){double a=2*PI*1000*output/24000.0;sum_sq+=(double)pcm[i]*pcm[i];corr_s+=pcm[i]*sin(a);corr_c+=pcm[i]*cos(a);}
  }
  double samples=output-2401,coherence=2*(corr_s*corr_s+corr_c*corr_c)/(sum_sq*samples);
  printf("mode=%d audio_samples=%u tone_coherence=%.3f\n",mode,output,coherence);assert(coherence>0.9);
 }
 free(d);puts("DSP tone / DC / demodulation tests passed");return 0;
}
