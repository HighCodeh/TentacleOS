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

#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <libusb.h>
#include "rtl_sdr_frontend.h"
static int control(void *ctx,const rtl_sdr_control_t *r) {
  return libusb_control_transfer(ctx,r->input?0xc0:0x40,0,r->value,r->index,r->data,r->length,1000);
}
int main(void) {
 libusb_context *ctx=NULL;libusb_device_handle *dev=NULL;int code=1;
 if(libusb_init(&ctx))return 1;
 dev=libusb_open_device_with_vid_pid(ctx,0x0bda,0x2832);
 if(!dev)dev=libusb_open_device_with_vid_pid(ctx,0x0bda,0x2838);
 if(!dev||libusb_claim_interface(dev,0))goto done;
 int e=rtl_sdr_frontend_init(control,dev);printf("frontend_init=%d\n",e);if(e)goto release;
 rtl_sdr_identity_t id;rtl_sdr_frontend_identity(&id);printf("tuner=%s range=%u..%u gain_steps=%u\n",id.tuner,id.minimum_hz,id.maximum_hz,id.gain_count);
 const unsigned rates[]={240000,1024000,2048000};
 unsigned char data[16384];
 for(unsigned k=0;k<3;k++) {
  rtl_sdr_config_t c={.frequency_hz=100000000,.sample_rate=rates[k],.automatic_gain=true};
  e=rtl_sdr_frontend_configure(&c);if(e){printf("configure=%d\n",e);goto release;}
  e=rtl_sdr_frontend_reset(true);if(e)goto release;
  for(int warm=0;warm<2;warm++){int n=0;if(libusb_bulk_transfer(dev,0x81,data,sizeof(data),&n,1000))goto release;}
  unsigned long count=0,lost=0;unsigned expected=0;int initialized=0;
  for(int i=0;i<200;i++) {
   int n=0;e=libusb_bulk_transfer(dev,0x81,data,sizeof(data),&n,1000);if(e){printf("bulk=%d\n",e);goto release;}
   for(int j=0;j<n;j++){if(initialized&&data[j]!=expected)lost++;expected=(data[j]+1)&255;initialized=1;}count+=n;
  }
  printf("rate=%u test_bytes=%lu discontinuities=%lu\n",rates[k],count,lost);
 }
 const unsigned freqs[]={100000000,315000000,433920000,868350000,915000000};
 for(unsigned k=0;k<5;k++) {
  rtl_sdr_config_t c={.frequency_hz=freqs[k],.sample_rate=1024000,.automatic_gain=false,.gain_tenth_db=id.gains[id.gain_count-1]};
  e=rtl_sdr_frontend_configure(&c);if(e){printf("tune error=%d\n",e);goto release;}
  if(rtl_sdr_frontend_reset(false))goto release;
  int n=0;double sum=0,sq=0;unsigned clipped=0;
  for(int i=0;i<8;i++) {
   e=libusb_bulk_transfer(dev,0x81,data,sizeof(data),&n,1000);if(e)goto release;
   for(int j=0;j<n;j++){double v=data[j]-127.5;sum+=v;sq+=v*v;if(data[j]<2||data[j]>253)clipped++;}
  }
  printf("frequency=%u samples=%d mean=%.2f rms=%.2f clipped=%u\n",freqs[k],8*n,sum/(8*n),sqrt(sq/(8*n)),clipped);
 }
 code=0;
release:libusb_release_interface(dev,0);
done:if(dev)libusb_close(dev);libusb_exit(ctx);return code;
}
