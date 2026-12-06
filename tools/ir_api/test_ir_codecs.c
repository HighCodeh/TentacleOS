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
#include <stdio.h>
#include <string.h>
#include "ir_protocol.h"
#include "ir_protocol_nec.h"
#include "ir_protocol_sony.h"
#include "ir_protocol_rc5.h"
#include "ir_protocol_jvc.h"
#include "ir_protocol_denon.h"

static rmt_symbol_word_t input[512], output[512];
static ir_data_t decoded;

// Independent NEC timing construction, not the production encoder.
static size_t nec(uint32_t wire) {
  memset(input,0,sizeof(input));
  input[0]=(rmt_symbol_word_t){.duration0=9000,.level0=1,.duration1=4500,.level1=0};
  for(unsigned i=0;i<32;i++)
    input[i+1]=(rmt_symbol_word_t){.duration0=560,.level0=1,
      .duration1=(wire&(1U<<i))?1690:560,.level1=0};
  input[33]=(rmt_symbol_word_t){.duration0=560,.level0=1};
  return 34;
}

static void test_nec(void) {
  size_t n=nec(0xCB34ED12);
  assert(ir_decode(input,n,&decoded));
  assert(decoded.protocol==IR_PROTO_NEC && decoded.address==0x12 && decoded.command==0x34);
  assert(!decoded.extended && decoded.nbits==32);
  for(unsigned i=1;i<=32;i++) input[i].duration0=1;
  assert(!ir_protocol_nec_decode(input,n,&decoded));
  assert(!ir_decode(input,n,&decoded));
  nec(0xCB34ED12); input[1].duration1=42;
  assert(!ir_decode(input,n,&decoded));
  nec(0xCB34ED12); input[3].level0=0;
  assert(!ir_protocol_nec_decode(input,n,&decoded));
  nec(0xCB34ED12); input[33].duration0=1;
  assert(!ir_protocol_nec_decode(input,n,&decoded));
  nec(0xCB34ED12);
  assert(!ir_protocol_nec_decode(input,n-1,&decoded));
  input[0].duration1=2250;
  input[1]=(rmt_symbol_word_t){.duration0=560,.level0=1};
  assert(ir_protocol_nec_decode(input,2,&decoded) && decoded.repeat);
  assert(!ir_protocol_nec_decode(input,1,&decoded));
  input[1].duration0=1;
  assert(!ir_protocol_nec_decode(input,2,&decoded));
  n=nec(0xCB340012);
  assert(ir_decode(input,n,&decoded) && decoded.extended && decoded.address==0x12);
  assert(ir_encode(&decoded,output,512)==n);
  assert(memcmp(input,output,n*sizeof(*input))==0);
  puts("PASS NEC independent full/repeat, malformed rejection, extended identity");
}

// Independent SIRC specification: 2400/600 header, 600|1200 mark, 600 space.
static size_t sony(unsigned bits, uint32_t wire) {
  memset(input,0,sizeof(input));
  input[0]=(rmt_symbol_word_t){.duration0=2400,.level0=1,.duration1=600,.level1=0};
  for(unsigned i=0;i<bits;i++)
    input[i+1]=(rmt_symbol_word_t){.duration0=(wire&(1U<<i))?1200:600,
      .level0=1,.duration1=600,.level1=0};
  return bits+1;
}

static void test_sony(void) {
  const unsigned variants[]={12,15,20};
  for(unsigned v=0;v<3;v++) {
    size_t n=sony(variants[v],0x92);
    assert(ir_decode(input,n,&decoded));
    assert(decoded.protocol==IR_PROTO_SONY && decoded.address==1 && decoded.command==0x12);
    assert(decoded.nbits==variants[v]);
    assert(ir_encode(&decoded,output,512)==n);
    assert(memcmp(input,output,n*sizeof(*input))==0);
    input[n-1].duration1=12000;
    assert(ir_protocol_sony_decode(input,n,&decoded));
    input[n-1].duration1=0;
    assert(ir_protocol_sony_decode(input,n,&decoded));
    input[0].duration0=1;
    assert(!ir_decode(input,n,&decoded));
    sony(variants[v],0x92); input[2].duration0=42;
    assert(!ir_protocol_sony_decode(input,n,&decoded));
    sony(variants[v],0x92); input[2].duration1=42;
    assert(!ir_protocol_sony_decode(input,n,&decoded));
    sony(variants[v],0x92);
    assert(!ir_protocol_sony_decode(input,n-1,&decoded));
  }
  decoded=(ir_data_t){.protocol=IR_PROTO_SONY,.nbits=65};
  assert(ir_encode(&decoded,output,512)==0);
  puts("PASS SIRC12/15/20 independent, terminal silence, malformed rejection, bit identity");
}

static size_t pulses(const uint16_t *raw, size_t count) {
  // Flipper fixture first sample is leading silence, so omit only that sample.
  memset(input,0,sizeof(input));
  for(size_t i=1;i<count;i+=2)
    input[(i-1)/2]=(rmt_symbol_word_t){.duration0=raw[i],.level0=1,
      .duration1=i+1<count?raw[i+1]:0,.level1=0};
  return count/2;
}

static void test_rc5_reference(void) {
  // Golden captures: Flipper Zero firmware, GPL-3.0, commit
  // be4fb60ebd1a37e6c7217093f7038694196e1723, infrared unit-test resources:
  // https://github.com/flipperdevices/flipperzero-firmware/blob/
  // be4fb60ebd1a37e6c7217093f7038694196e1723/applications/debug/unit_tests/
  // resources/unit_tests/infrared/test_rc5.irtest (decoder_input1),
  // and test_rc5x.irtest. Fixtures are reference waveforms, not our encoder output.
  // RC5X upstream reports lower six command bits; our combined family uses bit6.
  static const uint16_t rc5[]={27888,888,888,1776,1776,1776,888,888,1776,888,888,
    1776,1776,1776,888,888,888,888,888,888};
  static const uint16_t rc5x[]={27888,1776,888,888,1776,1776,888,888,1776,888,888,
    1776,1776,1776,888,888,888,888,888,888};
  size_t n=pulses(rc5,sizeof(rc5)/sizeof(*rc5));
  assert(ir_protocol_rc5_decode(input,n,&decoded));
  assert(decoded.address==0x13 && decoded.command==0x10);
  n=pulses(rc5x,sizeof(rc5x)/sizeof(*rc5x));
  assert(ir_protocol_rc5_decode(input,n,&decoded));
  assert(decoded.address==0x13 && decoded.command==0x50);
  puts("PASS Flipper independent RC5/RC5X vectors with explicit command normalization");
}

static void test_jvc_denon(void) {
  decoded=(ir_data_t){.protocol=IR_PROTO_JVC,.address=0x12,.command=0x34};
  size_t n=ir_encode(&decoded,input,512);
  assert(ir_decode(input,n,&decoded) && decoded.protocol==IR_PROTO_JVC);
  input[0].level0=0; input[0].level1=1;
  assert(!ir_protocol_jvc_decode(input,n,&decoded));
  input[0].level0=1; input[0].level1=0;
  assert(ir_protocol_jvc_decode(input,n,&decoded));
  decoded.repeat=true; n=ir_encode(&decoded,input,512);
  assert(ir_decode(input,n,&decoded) && decoded.protocol==IR_PROTO_JVC && decoded.repeat);
  decoded=(ir_data_t){.protocol=IR_PROTO_DENON,.address=0x12,.command=0x34};
  n=ir_encode(&decoded,input,512);
  assert(n==33);
  unsigned gap=0;
  for(size_t i=0;i<n;i++) {
    assert(input[i].duration0>0 && (input[i].duration1>0 || i+1==n));
    if(i==15) gap+=input[i].duration1;
    if(i==16) gap+=input[i].duration0+input[i].duration1;
  }
  assert(gap==45000 && input[15].level1==0 && input[16].level0==0 && input[16].level1==0);
  assert(ir_decode(input,n,&decoded) && decoded.protocol==IR_PROTO_DENON);
  puts("PASS JVC full/repeat/header-polarity and Denon exact gap/transport regression");
}

int main(void) {
  test_nec(); test_sony(); test_rc5_reference(); test_jvc_denon();
  return 0;
}
