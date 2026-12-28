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

#include "qm_core.h"
#include "qm_storage.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cmath>
static unsigned raised;
static bool alert(const qm_alert_t *,void *) { raised++; return true; }
static qm_core_t core;
static void observe(qm_observation_t &o,uint32_t when) { o.received_ms=when; assert(qm_core_observe(&core,&o)); }

static void seal(uint8_t *frame) {
  frame[11]=frame[12]=frame[13]=0;
  uint32_t parity=qm_adsb_crc(frame,14);
  frame[11]=(uint8_t)(parity>>16);frame[12]=(uint8_t)(parity>>8);frame[13]=(uint8_t)parity;
  assert(qm_adsb_crc(frame,14)==0);
}
static void encoded_position(uint8_t *frame, double lat, double lon, unsigned parity, int zones) {
  memset(frame,0,14);frame[0]=0x8d;frame[1]=1;frame[4]=11<<3;
  double lat_zone=360.0/(60-parity),lon_zone=360.0/(zones-(int)parity>0?zones-(int)parity:1);
  uint32_t y=(uint32_t)floor(131072.0*(lat/lat_zone-floor(lat/lat_zone))+0.5)&0x1ffff;
  uint32_t x=(uint32_t)floor(131072.0*(lon/lon_zone-floor(lon/lon_zone))+0.5)&0x1ffff;
  frame[6]=(uint8_t)((parity<<2)|(y>>15));frame[7]=(uint8_t)(y>>7);frame[8]=(uint8_t)((y<<1)|(x>>16));
  frame[9]=(uint8_t)(x>>8);frame[10]=(uint8_t)x;seal(frame);
}
static void positions_and_controls() {
  // Published reference pair: Junzi Sun, The 1090 MHz Riddle, airborne position.
  const uint8_t even[]={0x8d,0x40,0x62,0x1d,0x58,0xc3,0x82,0xd6,0x90,0xc8,0xac,0x28,0x63,0xa7};
  const uint8_t odd[]={0x8d,0x40,0x62,0x1d,0x58,0xc3,0x86,0x43,0x5c,0xc4,0x12,0x69,0x2a,0xd6};
  qm_sdr_view_t view={};qm_sdr_decoder_t decoder={};
  assert(qm_adsb_frame(&view,odd,1000));assert(!view.aircraft[0].has_position);
  assert(qm_adsb_frame(&view,even,3000));auto &a=view.aircraft[0];
  assert(a.has_position&&fabs(a.latitude-52.2572021484375)<1e-7&&fabs(a.longitude-3.91937255859375)<1e-7);
  assert(a.altitude_ft==38000&&a.position_ms==3000);
  qm_adsb_expire(&view,18000);assert(a.has_position);
  qm_adsb_expire(&view,18001);assert(!a.has_position);
  assert(qm_adsb_frame(&view,even,19000));assert(!a.has_position);
  assert(qm_adsb_frame(&view,odd,20000));assert(a.has_position&&fabs(a.latitude-52.26578017412606)<1e-7&&fabs(a.longitude-3.93891252790179)<1e-7);
  qm_sdr_reset(&decoder,&view);qm_adsb_frame(&view,even,10);qm_adsb_frame(&view,odd,10011);assert(!a.has_position);
  qm_sdr_reset(&decoder,&view);qm_adsb_frame(&view,odd,UINT32_MAX-100);qm_adsb_frame(&view,even,100);assert(a.has_position);
  qm_adsb_expire(&view,15101);assert(!a.has_position);
  uint8_t changed[14];memcpy(changed,odd,14);changed[3]++;seal(changed);
  qm_sdr_reset(&decoder,&view);qm_adsb_frame(&view,even,1);qm_adsb_frame(&view,changed,2);assert(view.aircraft_count==2&&!a.has_position&&!view.aircraft[1].has_position);
  memcpy(changed,odd,14);changed[4]=20<<3;seal(changed);
  qm_sdr_reset(&decoder,&view);qm_adsb_frame(&view,even,1);qm_adsb_frame(&view,changed,2);assert(!a.has_position&&!a.has_altitude);
  qm_adsb_frame(&view,odd,3);assert(a.has_position);
  changed[4]=5<<3;seal(changed);qm_adsb_frame(&view,changed,4);assert(!a.has_position&&!a.has_altitude);
  qm_adsb_frame(&view,even,5);assert(!a.has_position);
  // Independent forward-encoded fixtures exercise hemispheres, date line, equator and poles.
  const double locations[][3]={{-33.85,151.2,49},{0,179.999,59},{0,-179.999,59},{87.1,45,1},{-87.1,-45,1},{45,-73,42}};
  for(const auto &location:locations){
    qm_sdr_reset(&decoder,&view);uint8_t e[14],o[14];
    encoded_position(e,location[0],location[1],0,(int)location[2]);encoded_position(o,location[0],location[1],1,(int)location[2]);
    qm_adsb_frame(&view,e,100);qm_adsb_frame(&view,o,200);
    assert(a.has_position&&fabs(a.latitude-location[0])<0.0001&&fabs(a.longitude-location[1])<0.003);
  }
  // Crossing an NL boundary cannot produce a globally unambiguous pair.
  uint8_t e[14],o[14];encoded_position(e,10.47049,10,0,58);encoded_position(o,10.47040,10,1,59);
  qm_sdr_reset(&decoder,&view);qm_adsb_frame(&view,e,1);qm_adsb_frame(&view,o,2);assert(!a.has_position);
  // Replacing the least-recent aircraft must also discard its CPR cache.
  qm_sdr_reset(&decoder,&view);qm_adsb_frame(&view,even,1);
  for(unsigned i=1;i<=16;i++){memcpy(changed,odd,14);changed[3]=(uint8_t)i;seal(changed);qm_adsb_frame(&view,changed,10+i);}
  assert(view.aircraft_count==16&&!a.has_position);
  qm_sdr_reset(&decoder,&view);qm_sdr_prepare(&view);assert(view.tune_step_hz==100000);
  qm_sdr_configure(&view,QM_SDR_CONFIG_UP);assert(view.frequency_hz==100200000);
  qm_sdr_configure(&view,QM_SDR_CONFIG_MODE);assert(view.frequency_hz==1090000000&&view.sample_rate==2000000);
  assert(!qm_sdr_configure(&view,QM_SDR_CONFIG_DOWN));qm_sdr_configure(&view,QM_SDR_CONFIG_MODE);assert(view.frequency_hz==100200000);
  view.frequency_hz=QM_SDR_MIN_HZ;qm_sdr_configure(&view,QM_SDR_CONFIG_DOWN);assert(view.frequency_hz==QM_SDR_MIN_HZ);
  view.frequency_hz=QM_SDR_MAX_HZ;qm_sdr_configure(&view,QM_SDR_CONFIG_UP);assert(view.frequency_hz==QM_SDR_MAX_HZ);
  for(unsigned i=0;i<4;i++)qm_sdr_configure(&view,QM_SDR_CONFIG_STEP);assert(view.tune_step_hz==100000);
  const int gains[]={0,87,197,297,386,496};
  for(int gain:gains){qm_sdr_configure(&view,QM_SDR_CONFIG_GAIN);assert(view.manual_gain&&view.gain_tenth_db==gain);}
  qm_sdr_prepare(&view);assert(view.manual_gain&&view.gain_tenth_db==496);
  qm_sdr_configure(&view,QM_SDR_CONFIG_GAIN);assert(!view.manual_gain);
  assert(!qm_sdr_configure(&view,QM_SDR_CONFIG_COUNT));
}

int main() {
  positions_and_controls();
  qm_config_t config; qm_config_defaults(&config);
  assert(config.categories&(1UL<<QM_KARR_CATEGORY)); assert(config.repeat_after_s==900);
  qm_core_init(&core,&config); core.alert=alert; qm_core_start(&core,1);
  qm_observation_t karr={}; karr.source=QM_BLE; karr.rssi=-60; karr.mac[0]=2;
  const uint8_t ad[]={12,9,'Q','T',' ','A','B','1','2','3','4','5','6'};
  memcpy(karr.adv,ad,sizeof(ad)); karr.adv_length=sizeof(ad);
  observe(karr,100); assert(raised==0); observe(karr,200); assert(raised==0);
  observe(karr,501); assert(raised==1); observe(karr,700); assert(raised==1);
  observe(karr,900701); assert(raised==1); observe(karr,901102); assert(raised==2);
  assert(qm_core_ignore_alert(&core,core.view.alerts[0].id));
  observe(karr,1801200); observe(karr,1801700); assert(raised==2);
  qm_core_quiet(&core,UINT32_MAX-100); assert(core.view.quiet);
  qm_core_tick(&core,100); assert(core.view.quiet); qm_core_tick(&core,599900); assert(!core.view.quiet);
  qm_core_init(&core,&config); core.alert=alert; qm_core_start(&core,1); raised=0;
  for (unsigned i=0;i<16;i++) { karr.mac[5]=(uint8_t)i; observe(karr,1000+i*1000); observe(karr,1500+i*1000); }
  assert(raised==15 && core.view.alert_suppressed==1);
  karr.mac[5]=20; observe(karr,30000); observe(karr,30500); assert(raised==15);
  observe(karr,400000); observe(karr,400500); assert(raised==16);
  qm_core_init(&core,&config); core.alert=alert; qm_core_start(&core,1); raised=0;
  karr.rssi=-110; observe(karr,100);
  karr.rssi=-60; observe(karr,600); assert(raised==0);
  observe(karr,1001); assert(raised==1);
  // Continuous observations without a signature do not establish absence.
  karr.adv_length=0;
  for (uint32_t t=2000;t<1000000;t+=10000) observe(karr,t);
  karr.adv_length=sizeof(ad); observe(karr,1000000); observe(karr,1000500); assert(raised==1);
  karr.received_ms=900000; assert(!qm_core_observe(&core,&karr)); assert(core.view.invalid==1);
  qm_wire_t wire={}; qm_wire_seal(&wire); wire.version=1;
  wire.crc=qm_crc32(&wire,sizeof(wire)-sizeof(wire.crc)); assert(!qm_wire_valid(&wire));
  qm_radio_event_t event={}; event.kind=1; event.received_ms=1000;
  event.lora.length=13; event.lora.bytes[0]=0x40; event.lora.bytes[1]=0x12;
  assert(qm_lora_decode(&event.lora,1));
  config.categories=1UL<<18; qm_core_init(&core,&config); core.alert=alert; raised=0; qm_core_start(&core,1);
  qm_core_radio_alert(&core,&event); qm_core_radio_alert(&core,&event); assert(raised==1);
  event.received_ms=1000001; qm_core_radio_alert(&core,&event); assert(raised==1);
  qm_lora_packet_t packet={}; packet.length=13; packet.bytes[0]=0x40;
  packet.bytes[1]=0x12; packet.bytes[2]=0x34; packet.bytes[3]=0x56; packet.bytes[4]=0x26;
  assert(qm_lora_decode(&packet,1)); assert(packet.source==0x26563412 && packet.header_valid);
  packet.bytes[5]=15; assert(!qm_lora_decode(&packet,1)); packet.bytes[5]=0;
  for (unsigned n=0;n<12;n++) { packet.length=n; assert(!qm_lora_decode(&packet,1)); }
  packet.length=23; packet.bytes[0]=0; assert(qm_lora_decode(&packet,1));
  packet.bytes[0]=1; assert(!qm_lora_decode(&packet,1));
  packet.length=17; packet.bytes[0]=0xff; packet.bytes[4]=1;
  assert(qm_lora_decode(&packet,3)); packet.length=16; assert(!qm_lora_decode(&packet,3));
  qm_sdr_decoder_t decoder; qm_sdr_view_t view; qm_sdr_reset(&decoder,&view);
  view.sample_rate=1024000;
  uint8_t iq[8192];
  for (unsigned i=0;i<4096;i++) { double phase=6.283185307179586*i*23/256;
    iq[2*i]=(uint8_t)(127.5+65*cos(phase)); iq[2*i+1]=(uint8_t)(127.5+65*sin(phase)); }
  qm_sdr_iq(&decoder,&view,iq,7); qm_sdr_iq(&decoder,&view,iq+7,sizeof(iq)-7);
  assert(view.blocks==1 && view.peak_offset_hz==92000); assert(view.peak_dbfs>-7 && view.peak_dbfs<-5);
  const uint8_t frame[]={0x8d,0x40,0x62,0x1d,0x58,0xc3,0x82,0xd6,0x90,0xc8,0xac,0x28,0x63,0xa7};
  assert(qm_adsb_crc(frame,14)==0); assert(qm_adsb_frame(&view,frame,123));
  assert(view.aircraft[0].icao==0x40621d && view.aircraft[0].altitude_ft==38000);
  for (unsigned i=0;i<112;i++) { uint8_t bad[14]; memcpy(bad,frame,14); bad[i/8]^=1U<<(i%8); assert(!qm_adsb_frame(&view,bad,123)); }
  qm_sdr_reset(&decoder,&view); view.sample_rate=2000000; view.mode=1;
  memset(iq,127,sizeof(iq)); const unsigned pulses[]={0,2,7,9};
  for (unsigned i=0;i<4;i++) iq[2*(32+pulses[i])]=250;
  for (unsigned i=0;i<112;i++) iq[2*(32+16+2*i+((frame[i/8]>>(7-i%8))&1 ? 0 : 1))]=250;
  for (unsigned i=0;i<sizeof(iq);i+=7) qm_sdr_iq(&decoder,&view,iq+i,sizeof(iq)-i<7 ? sizeof(iq)-i : 7);
  assert(view.messages==1 && view.aircraft_count==1 && view.aircraft[0].icao==0x40621d);
  puts("PASS: current alert gates/rearm/quiet/bursts, LoRa length/header bounds, FFT frequency/level, ADS-B CRC + IQ chunk boundaries");
}
