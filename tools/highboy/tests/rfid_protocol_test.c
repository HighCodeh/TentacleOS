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
#include <stdlib.h>
#include <string.h>
#include "rfid_protocol.h"
#include "protocols/rfid_protocol_internal.h"
#include "rfid_program.h"
#include "rfid_config.h"
#include "rfid_config_fixture.h"
#include "rfid_reference_vectors.h"
static bool fail_allocation;
static unsigned allocations, releases, yields;
void *heap_caps_calloc(size_t n,size_t size,unsigned caps) {
  assert(caps==3 && n*size<=65536);
  if(fail_allocation)return NULL;
  allocations++;return calloc(n,size);
}
void test_free(void *p){if(p)releases++;free(p);}
void vTaskDelay(unsigned ticks){assert(ticks==1);yields++;}
static unsigned detect_with(rfid_protocol_id_t selection,const rfid_protocol_record_t *r,
                            const lf_rfid_rmt_pulse_t *p,size_t count) {
  rfid_protocol_decoder_t *decoder=NULL;
  assert(!rfid_protocol_decoder_has_candidate(NULL));
  assert(rfid_protocol_decoder_create(selection,&decoder)==ESP_OK);
  assert(!rfid_protocol_decoder_has_candidate(decoder));
  rfid_protocol_record_t out;
  bool level=p[0].level;uint32_t us=0;unsigned found=0;
  for(size_t i=0;i<count*16;i++) {
    lf_rfid_rmt_pulse_t cur=p[i%count];
    if(level==cur.level){us+=cur.duration_us;continue;}
    lf_rfid_rmt_pulse_t edge={.level=level,.duration_us=us};
    if(rfid_protocol_decoder_feed(decoder,&edge,&out)==ESP_OK){
      assert(rfid_protocol_decoder_has_candidate(decoder));
      if(selection!=r->protocol && out.protocol!=r->protocol){
        const rfid_protocol_info_t *other=rfid_protocol_info(out.protocol);
        assert(other&&(selection==RFID_PROTOCOL_ASK?other->has_ask:other->has_psk));
        level=cur.level;us=cur.duration_us;
        continue;
      }
      assert(out.protocol==r->protocol && out.length==r->length);
      if(memcmp(out.data,r->data,r->length)){fprintf(stderr,"mismatch protocol %u: ",r->protocol);for(unsigned b=0;b<r->length;b++)fprintf(stderr,"%02X/%02X ",out.data[b],r->data[b]);fprintf(stderr,"\n");} assert(memcmp(out.data,r->data,r->length)==0);found++;
    }
    level=cur.level;us=cur.duration_us;
  }
  assert(rfid_protocol_decoder_reset(decoder)==ESP_OK);
  assert(!rfid_protocol_decoder_has_candidate(decoder));
  lf_rfid_rmt_pulse_t invalid={0};
  assert(rfid_protocol_decoder_feed(decoder,&invalid,&out)==ESP_ERR_INVALID_ARG);
  invalid.duration_us=UINT32_MAX;
  assert(rfid_protocol_decoder_feed(decoder,&invalid,&out)==ESP_ERR_INVALID_ARG);
  rfid_protocol_decoder_free(decoder);
  return found;
}
static unsigned roundtrip(const rfid_protocol_record_t *r,const lf_rfid_rmt_pulse_t *p,size_t count){
  return detect_with(r->protocol,r,p,count);
}
static unsigned psk_roundtrip(const rfid_protocol_record_t *r,const lf_rfid_rmt_pulse_t *p,size_t count) {
  assert(count % 32 == 0);
  size_t bits=count/32;
  lf_rfid_rmt_pulse_t *phase=calloc(bits,sizeof(*phase));assert(phase);
  for(size_t i=0;i<bits;i++){phase[i].level=p[i*32].level;phase[i].duration_us=255;}
  unsigned found=roundtrip(r,phase,bits);free(phase);return found;
}
static void reference_vectors(void) {
  struct vector {rfid_protocol_id_t id;const int8_t *pulses;size_t count;const uint8_t *data;size_t size;} vectors[]={
    {RFID_PROTOCOL_EM4100,reference_em,sizeof(reference_em),reference_em_data,sizeof(reference_em_data)},
    {RFID_PROTOCOL_H10301,reference_hid10301,sizeof(reference_hid10301),reference_hid10301_data,sizeof(reference_hid10301_data)},
    {RFID_PROTOCOL_IO_PROX_XSF,reference_ioprox_xsf,sizeof(reference_ioprox_xsf),reference_ioprox_xsf_data,sizeof(reference_ioprox_xsf_data)},
    {RFID_PROTOCOL_FDX_B,reference_fdxb,sizeof(reference_fdxb),reference_fdxb_data,sizeof(reference_fdxb_data)},
  };
  for(size_t i=0;i<sizeof(vectors)/sizeof(*vectors);i++){
    const struct vector *v=&vectors[i];
    lf_rfid_rmt_pulse_t *p=calloc(v->count,sizeof(*p));assert(p);
    for(size_t n=0;n<v->count;n++)p[n]=(lf_rfid_rmt_pulse_t){.level=v->pulses[n]>0,.duration_us=abs(v->pulses[n])*8U};
    rfid_protocol_record_t r={.protocol=v->id,.length=v->size};memcpy(r.data,v->data,v->size);
    assert(roundtrip(&r,p,v->count)>0);
    assert(detect_with(RFID_PROTOCOL_ASK,&r,p,v->count)>0);
    assert((detect_with(RFID_PROTOCOL_PSK,&r,p,v->count)>0)==(v->id==RFID_PROTOCOL_EM4100));
    free(p);
  }
}
static void malformed_stream(void){
  rfid_protocol_decoder_t *decoder=NULL;assert(rfid_protocol_decoder_create(RFID_PROTOCOL_AUTO,&decoder)==ESP_OK);
  uint32_t random=0x103948AB;rfid_protocol_record_t out;
  for(unsigned n=0;n<10000;n++){
    random=random*1664525U+1013904223U;
    lf_rfid_rmt_pulse_t pulse={.level=!!(random&1),.duration_us=1+(random>>1)%200000};
    int result=rfid_protocol_decoder_feed(decoder,&pulse,&out);
    assert(result==ESP_ERR_NOT_FOUND || (result==ESP_OK && rfid_protocol_validate(&out)==ESP_OK));
  }
  rfid_protocol_decoder_free(decoder);
}
static bool cancel_encoding(void *context){unsigned *checks=context;return ++*checks>=2;}
static bool tbit(const lf_rfid_rmt_pulse_t *p,size_t *i){
  assert(p[*i].level && (p[*i].duration_us==192 || p[*i].duration_us==448));
  bool bit=p[(*i)++].duration_us==448;
  assert(!p[*i].level && p[*i].duration_us==144);(*i)++;return bit;
}
static uint32_t tfield(const lf_rfid_rmt_pulse_t *p,size_t *i,unsigned bits){
  uint32_t value=0;for(unsigned n=0;n<bits;n++)value=(value<<1)|tbit(p,i);return value;
}
static bool ebit(const lf_rfid_rmt_pulse_t *p,size_t *i){
  if(p[*i].level){assert(p[(*i)++].duration_us==256);return true;}
  assert(p[(*i)++].duration_us==184);assert(p[*i].level && p[*i].duration_us==144);(*i)++;return false;
}
static uint32_t efield(const lf_rfid_rmt_pulse_t *p,size_t *i,unsigned bits){
  uint32_t value=0;bool parity=false;
  for(unsigned n=0;n<bits;n++){bool bit=ebit(p,i);value|=(uint32_t)bit<<n;parity^=bit;}
  assert(ebit(p,i)==parity);return value;
}
static void program_vectors(void){
  lf_rfid_rmt_pulse_t pulses[RFID_PROGRAM_PULSE_MAX+2];
  memset(pulses,0xA5,sizeof(pulses));
  rfid_program_wave_t wave={.pulses=pulses+1,.capacity=RFID_PROGRAM_PULSE_MAX};
  rfid_program_plan_t plan={.target=RFID_PROGRAM_T5577,.t5577={.count=8}};
  assert(rfid_protocol_validate_plan(NULL)==ESP_ERR_INVALID_ARG);
  assert(rfid_program_build(NULL,&wave)==ESP_ERR_INVALID_ARG&&!wave.count);
  assert(rfid_protocol_validate_plan(&(rfid_program_plan_t){.target=RFID_PROGRAM_COUNT})==ESP_ERR_INVALID_ARG);
  for(unsigned a=1;a<8;a++)plan.t5577.block[a]=0x81324657U^(a*0x7654321U);
  plan.t5577.block[0]=0x001480E0U;
  assert(rfid_protocol_validate_plan(&plan)==ESP_OK);
  const unsigned forbidden[]={0x10,0x100,0x200,0x20};
  for(size_t i=0;i<sizeof(forbidden)/sizeof(*forbidden);i++){
    rfid_program_plan_t bad=plan;
    bad.t5577.block[0]^=forbidden[i];
    assert(rfid_program_build(&bad,&wave)==ESP_ERR_INVALID_ARG&&!wave.count);
  }
  plan.t5577.mask=1;
  assert(rfid_program_build(&plan,&wave)==ESP_ERR_INVALID_ARG&&!wave.count);
  plan.t5577.mask=0;
  assert(rfid_program_build(&plan,&wave)==ESP_OK);
  size_t i=0;
  for(unsigned word=0;word<8;word++){
    unsigned address=(word+1)%8;const lf_rfid_rmt_pulse_t *p=wave.pulses;
    assert(p[i].level && p[i++].duration_us==3200);
    assert(!p[i].level && p[i++].duration_us==240);
    assert(tfield(p,&i,2)==2 && !tbit(p,&i));
    assert(tfield(p,&i,32)==plan.t5577.block[address]);
    assert(tfield(p,&i,3)==address);
    assert(p[i].level && p[i++].duration_us==8800);
    assert(!p[i].level && p[i++].duration_us==240);
    assert(tfield(p,&i,2)==2);
  }
  assert(i==wave.count);
  plan=(rfid_program_plan_t){.target=RFID_PROGRAM_EM4305,.em4305={.mask=0x3FF0}};
  for(unsigned a=5;a<14;a++)plan.em4305.word[a]=0x81324657U^(a*0x7654321U);
  plan.em4305.word[4]=(13U<<14)|0x5FU;
  assert(rfid_protocol_validate_plan(&plan)==ESP_OK);
  for(unsigned rate=2;rate<=128;rate+=2){
    rfid_program_plan_t test=plan;
    test.em4305.word[4]=(13U<<14)|0x40U|(rate/2-1);
    bool valid=rate==8||rate==16||rate==32||rate==40||rate==64;
    assert(rfid_config_supports_rate(rate)==valid);
    assert(rfid_protocol_validate_plan(&test)==(valid?ESP_OK:ESP_ERR_INVALID_ARG));
  }
  for(unsigned bit=0;bit<16;bit++){
    rfid_program_plan_t bad=plan;
    bad.em4305.mask^=1U<<bit;
    assert(rfid_program_build(&bad,&wave)==ESP_ERR_INVALID_ARG&&!wave.count);
  }
  for(unsigned bit=6;bit<32;bit++){
    rfid_program_plan_t bad=plan;
    bad.em4305.word[4]^=1U<<bit;
    assert(rfid_program_build(&bad,&wave)==ESP_ERR_INVALID_ARG&&!wave.count);
  }
  assert(rfid_program_build(&plan,&wave)==ESP_OK);i=0;
  for(unsigned word=0;word<10;word++){
    unsigned address=word==9 ? 4 : word+5;const lf_rfid_rmt_pulse_t *p=wave.pulses;
    assert(p[i].level && p[i++].duration_us==8000);
    assert(!p[i].level && p[i++].duration_us==440);
    assert(p[i].level && p[i++].duration_us==144);
    assert(!ebit(p,&i));assert(efield(p,&i,3)==2);
    unsigned actual=0;bool parity=false;
    for(unsigned b=0;b<4;b++){bool bit=ebit(p,&i);actual|=(unsigned)bit<<b;parity^=bit;}
    assert(actual==address && !ebit(p,&i) && !ebit(p,&i) && ebit(p,&i)==parity);
    uint32_t data=0;uint8_t column=0;
    for(unsigned b=0;b<4;b++){uint8_t byte=efield(p,&i,8);column^=byte;data|=(uint32_t)byte<<(b*8);}
    assert(data==plan.em4305.word[address]);
    for(unsigned b=0;b<8;b++)assert(ebit(p,&i)==!!(column&(1U<<b)));
    assert(!ebit(p,&i));assert(p[i].level && p[i++].duration_us==10820);
  }
  assert(i==wave.count);
  size_t required=wave.count;
  for(size_t cap=1;cap<required;cap++) {
    wave.capacity=cap;assert(rfid_program_build(&plan,&wave)==ESP_ERR_INVALID_SIZE && !wave.count);
  }
  wave.capacity=RFID_PROGRAM_PULSE_MAX;plan.em4305.mask|=1;
  assert(rfid_program_build(&plan,&wave)==ESP_ERR_INVALID_ARG && !wave.count);
  assert(pulses[0].duration_us==0xA5A5A5A5U && pulses[RFID_PROGRAM_PULSE_MAX+1].duration_us==0xA5A5A5A5U);
}
static void report_variants(void) {
  static const struct {
    rfid_protocol_id_t protocol;
    uint8_t data[RFID_PROTOCOL_DATA_MAX];
    const char *field;
    const char *frame;
  } cases[] = {
    {RFID_PROTOCOL_NORALSY,{0xBB},"Header  OK","Body XOR  OK\nFrame XOR  OK"},
    {RFID_PROTOCOL_NORALSY,{0xBB,0,0,0,0,0,0,0,0,1},"Body XOR  OK","Frame XOR  Invalid"},
    {RFID_PROTOCOL_NORALSY,{0xBB,0,0,0,0,0,0,0,0,0x11},"Body XOR  Invalid","Frame XOR  OK"},
    {RFID_PROTOCOL_NORALSY,{0},"Header  Invalid","Frame XOR  OK"},
    {RFID_PROTOCOL_INDALA224,{0x80,0,0,7},"Phase prefix  OK","Frame  224 bits"},
    {RFID_PROTOCOL_INDALA224,{0x80,0,0,8},"Phase prefix  Invalid","Frame  224 bits"},
    {RFID_PROTOCOL_INDALA26,{0,0,0,8},"Padding  3 bits","Zero padding  OK"},
    {RFID_PROTOCOL_INDALA26,{0,0,0,1},"Padding  3 bits","Zero padding  Invalid"},
    {RFID_PROTOCOL_PARADOX,{0,0,0,0,0,16},"Padding  4 bits","Zero padding  OK"},
    {RFID_PROTOCOL_PARADOX,{0,0,0,0,0,8},"Padding  4 bits","Zero padding  Invalid"},
    {RFID_PROTOCOL_GPROXII,{0xF8},"Header  OK","Zero markers  OK"},
    {RFID_PROTOCOL_GPROXII,{0xF8,0x20},"Header  OK","Zero markers  Invalid"},
    {RFID_PROTOCOL_GPROXII,{0,0,0,0,0,0,0,0,0,0,0,1},"Header  Invalid","Zero markers  Invalid"},
    {RFID_PROTOCOL_KERI,{0x80},"Start bit  OK","Payload  28 bits"},
    {RFID_PROTOCOL_KERI,{0},"Start bit  Invalid","Payload  28 bits"},
    {RFID_PROTOCOL_IO_PROX_XSF,{0,6},"Version  6","Frame check  Checksum"},
    {RFID_PROTOCOL_PYRAMID,{26},"Format  26 bits","Frame check  CRC-8"},
    {RFID_PROTOCOL_AWID,{26},"Format  26 bits","Frame check  Odd parity"},
    {RFID_PROTOCOL_HID_GENERIC,{0x00},"Format  37 bits","Frame  96 bits"},
    {RFID_PROTOCOL_HID_GENERIC,{0x80},"Format  43 bits","Frame  96 bits"},
    {RFID_PROTOCOL_HID_GENERIC,{0x04},"Format  38 bits","Frame  96 bits"},
    {RFID_PROTOCOL_HID_GENERIC,{0x03},"Format  36 bits","Frame  96 bits"},
    {RFID_PROTOCOL_HID_GENERIC,{0x02,0,0x40},"Format  26 bits","Frame  96 bits"},
    {RFID_PROTOCOL_HID_GENERIC,{0x02,0,0x20},"Format  Unknown","Frame  96 bits"},
    {RFID_PROTOCOL_HID_GENERIC,{0x02},"Format  Unknown","Frame  96 bits"},
    {RFID_PROTOCOL_SECURAKEY,{0,0},"Format  RKKTH","Frame  64 bits"},
    {RFID_PROTOCOL_SECURAKEY,{0,1},"Format  RKKT 26-bit","Frame  96 bits"},
    {RFID_PROTOCOL_SECURAKEY,{1,0},"Format  RKKT 32-bit","Frame  96 bits"},
    {RFID_PROTOCOL_NORALSY,{0,0,0,0,0,6,0},"Year  2060","Frame  96 bits"},
    {RFID_PROTOCOL_NORALSY,{0,0,0,0,0,6,0x10},"Year  1961","Frame  96 bits"},
    {RFID_PROTOCOL_NORALSY,{0,0,0,0,0,2,0x50},"Year  2025","Frame  96 bits"},
    {RFID_PROTOCOL_NORALSY,{0,0,0,0,0,0xF,0},"Year  Unknown","Frame  96 bits"},
    {RFID_PROTOCOL_NORALSY,{0,0,0,0,0,0,0xA0},"Year  Unknown","Frame  96 bits"},
    {RFID_PROTOCOL_NEXWATCH,{0,0,0,0,0,0x18},"Reserved byte  OK","Parity  OK"},
    {RFID_PROTOCOL_NEXWATCH,{1,0,0,0,0,0x10},"Reserved byte  Invalid","Parity  Invalid"},
    {RFID_PROTOCOL_HID_GENERIC,{0,0,0,0,0,1},"Format  37 bits","Zero padding  Invalid"},
    {RFID_PROTOCOL_HID_EX_GENERIC,{0,0,0,0,0,0,0,0,0,0,0,0x10},"Padding  4 bits","Zero padding  OK"},
    {RFID_PROTOCOL_HID_EX_GENERIC,{0,0,0,0,0,0,0,0,0,0,0,1},"Padding  4 bits","Zero padding  Invalid"},
    {RFID_PROTOCOL_AWID,{34,0,0,0,0,0,0,0,1},"Format  34 bits","Zero padding  Invalid"},
    {RFID_PROTOCOL_AWID,{36},"Format  36 bits","Zero padding  OK"},
    {RFID_PROTOCOL_AWID,{37},"Format  37 bits","Zero padding  OK"},
    {RFID_PROTOCOL_AWID,{50},"Format  50 bits","Zero padding  OK"},
    {RFID_PROTOCOL_AWID,{32},"Format  Unknown","Frame check  Odd parity"},
    {RFID_PROTOCOL_PYRAMID,{34},"Format  Unknown","Frame check  CRC-8"},
    {RFID_PROTOCOL_NEXWATCH,{0,0,0,0,0,0xBF},"Mode  11","Frame  96 bits"},
    {RFID_PROTOCOL_AWID,{255},"Format  Unknown","Frame  96 bits"},
    {RFID_PROTOCOL_PYRAMID,{0},"Format  Unknown","Frame  128 bits"},
    {RFID_PROTOCOL_IDTECK,{0},"IDTECK header  Invalid","Frame  64 bits"},
    {RFID_PROTOCOL_INSTA_FOB,{0},"Block header  Invalid","Frame  224 bits"},
  };
  for(size_t i=0;i<sizeof(cases)/sizeof(cases[0]);i++){
    rfid_protocol_record_t r={.protocol=cases[i].protocol};
    r.length=rfid_protocol_info(r.protocol)->data_size;
    memcpy(r.data,cases[i].data,sizeof(cases[i].data));
    rfid_protocol_record_t original=r;
    char text[RFID_PROTOCOL_REPORT_SIZE];
    assert(rfid_protocol_describe(&r,text,sizeof(text))==ESP_OK);
    assert(strstr(text,cases[i].field)&&strstr(text,cases[i].frame));
    char brief[RFID_PROTOCOL_BRIEF_SIZE];
    assert(rfid_protocol_brief(&r,brief,sizeof(brief))==ESP_OK&&strstr(text,brief));
    size_t used=strlen(text);
    assert(rfid_protocol_describe(&r,text,used+1)==ESP_OK);
    assert(rfid_protocol_describe(&r,text,used)==ESP_ERR_INVALID_SIZE&&!text[0]);
    assert(!memcmp(r.data,original.data,sizeof(r.data)));
  }
}
static void configuration_vectors(void) {
  static const uint8_t rates[]={8,16,32,40,64};
  lf_rfid_rmt_pulse_t p[256];
  char report[RFID_PROTOCOL_REPORT_SIZE];
  size_t count;
  assert(rfid_config_request(NULL,32,&count)==ESP_ERR_INVALID_ARG&&!count);
  assert(rfid_config_request(p,3,&count)==ESP_ERR_INVALID_SIZE&&!count);
  assert(rfid_config_request(p,32,NULL)==ESP_ERR_INVALID_ARG);
  p[0].duration_us=123;
  assert(rfid_config_request(p,22,&count)==ESP_ERR_INVALID_SIZE&&!count&&p[0].duration_us==123);
  p[23].duration_us=321;
  assert(rfid_config_request(p,23,&count)==ESP_OK&&count==23&&p[23].duration_us==321);
  assert(rfid_config_request(p,LF_RFID_RMT_QUERY_PULSES,&count)==ESP_OK);
  assert(p[0].level&&p[0].duration_us>=3300&&!p[1].level&&p[1].duration_us==440);
  unsigned decoded=0,bits=0;
  for(size_t i=2;i<count-1;i++){
    assert(p[i].level);
    bool bit=p[i].duration_us==256;
    if(!bit){
      assert(p[i].duration_us==144&&i+1<count-1);i++;
      assert(!p[i].level&&p[i].duration_us==184);
    }
    decoded=(decoded<<1)|bit;bits++;
  }
  assert(decoded==0x491&&bits==12&&p[count-1].level&&p[count-1].duration_us>=28000);
  assert(rfid_config_feed(NULL,p,1)==ESP_ERR_INVALID_ARG);
  assert(rfid_config_describe(NULL,report,sizeof(report))==ESP_ERR_INVALID_ARG&&!report[0]);
  for(unsigned mode=0;mode<=1;mode++)for(unsigned i=0;i<sizeof(rates);i++){
    uint32_t config=(8U<<14)|(mode?128U:64U)|(rates[i]/2-1);
    if(i&1)config|=1U<<20;
    for(unsigned flags=0;flags<4;flags++){
      size_t n=config_response(p+1,rates[i],mode,config,-1,flags&1,flags&2);
      p[0]=(lf_rfid_rmt_pulse_t){.duration_us=586,.level=!p[1].level};
      for(size_t j=1;j<=n;j++)p[j].duration_us+=j%3==1?3:-2;
      rfid_config_decoder_t decoder={0};
      assert(rfid_config_feed(&decoder,NULL,1)==ESP_ERR_INVALID_ARG);
      assert(rfid_config_feed(&decoder,NULL,0)==ESP_OK);
      for(size_t j=0;j<=n;j++)assert(rfid_config_feed(&decoder,p+j,1)==ESP_OK);
      assert(rfid_config_describe(&decoder,report,sizeof(report))==ESP_OK);
      assert(strstr(report,mode?"Coding  Biphase":"Coding  Manchester"));
      assert(strstr(report,i&1?"Write login  Required":"Write login  Off"));
      assert(strstr(report,"Last word  8")&&strstr(report,"Word locks  Unknown"));
      assert(!strstr(report,"UID")&&!strstr(report,"Data  ")&&!strstr(report,"0x"));
      char rate[18];snprintf(rate,sizeof(rate),"Rate  RF/%u\n",rates[i]);
      assert(strstr(report,rate));
      size_t used=strlen(report);
      assert(rfid_config_describe(&decoder,report,used)==ESP_ERR_INVALID_SIZE&&!report[0]);
      assert(rfid_config_describe(&decoder,report,used+1)==ESP_OK);
      assert(rfid_config_describe(&decoder,NULL,0)==ESP_ERR_INVALID_ARG);
    }
    for(unsigned code=0;code<4;code++)for(unsigned flags=0;flags<4;flags++){
      bool invert=flags&1;
      size_t n=config_response(p,rates[i],mode,config|(code<<12),-1,invert,flags&2);
      unsigned delay=code==3?0:code*(rates[i]==40?64:rates[i]);
      bool checked_long_pulse=false;
      for(size_t j=0;j<n;j++){
        uint32_t width=p[j].duration_us;
        if(i==4&&!code&&width==512&&!checked_long_pulse){
          width=576;
          checked_long_pulse=true;
        }else width+=j%2?2:-2;
        p[j].duration_us=p[j].level==invert?width+delay:width-delay;
      }
      rfid_config_decoder_t decoder={0};
      assert(rfid_config_feed(&decoder,p,n)==ESP_OK);
      assert(rfid_config_describe(&decoder,report,sizeof(report))==ESP_OK);
      char expected[24];snprintf(expected,sizeof(expected),"Delay code  %u\n",code);
      assert(strstr(report,expected));
      if(i==4&&!code)assert(checked_long_pulse);
    }
    for(int bit=0;bit<53;bit++){
      size_t n=config_response(p,rates[i],mode,config,bit,false,false);
      rfid_config_decoder_t decoder={0};
      assert(rfid_config_feed(&decoder,p,n)==ESP_OK);
      assert(rfid_config_describe(&decoder,report,sizeof(report))==ESP_ERR_INVALID_RESPONSE&&!report[0]);
    }
    size_t n=config_response(p,rates[i],mode,config,-1,false,false);
    for(size_t length=0;length<n;length++){
      rfid_config_decoder_t decoder={0};
      assert(rfid_config_feed(&decoder,p,length)==ESP_OK);
      assert(rfid_config_describe(&decoder,report,sizeof(report))==ESP_ERR_INVALID_RESPONSE&&!report[0]);
    }
  }
  for(unsigned flags=0;flags<4;flags++){
    rfid_config_decoder_t option={0};
    uint32_t word=0x2004F|(flags&1?1U<<24:0)|(flags&2?1U<<26:0);
    size_t length=config_response(p,32,false,word,-1,false,false);
    assert(rfid_config_feed(&option,p,length)==ESP_OK);
    assert(rfid_config_describe(&option,report,sizeof(report))==ESP_OK);
    assert(strstr(report,flags&1?"Reader first  Yes":"Reader first  No"));
    assert(strstr(report,flags&2?"Pigeon mode  Yes":"Pigeon mode  No"));
    assert(strstr(report,flags&2?"Last word  Ignored":"Last word  8"));
  }
  const uint32_t invalid[]={0x2005F,0x2008F,0x20042,0x1004F,0x3804F,0x6004F,0x2204F,0x8002004F};
  for(size_t i=0;i<sizeof(invalid)/sizeof(*invalid);i++){
    rfid_config_decoder_t decoder={0};
    size_t n=config_response(p,32,false,invalid[i],-1,false,false);
    assert(rfid_config_feed(&decoder,p,n)==ESP_OK);
    assert(rfid_config_describe(&decoder,report,sizeof(report))==ESP_ERR_INVALID_RESPONSE&&!report[0]);
  }
  rfid_config_decoder_t decoder={0};
  size_t n=config_response(p,8,false,0x20043,-1,false,false);
  assert(rfid_config_feed(&decoder,p,n)==ESP_OK&&decoder.has_response);
  p[n]=(lf_rfid_rmt_pulse_t){.duration_us=600};
  assert(rfid_config_feed(&decoder,p+n,1)==ESP_OK);
  assert(rfid_config_feed(&decoder,p,n)==ESP_OK);
  assert(rfid_config_describe(&decoder,report,sizeof(report))==ESP_ERR_INVALID_RESPONSE&&!report[0]);
  decoder=(rfid_config_decoder_t){0};
  p[n].duration_us=16000;
  assert(rfid_config_feed(&decoder,p+n,1)==ESP_OK&&rfid_config_feed(&decoder,p,n)==ESP_OK);
  assert(rfid_config_describe(&decoder,report,sizeof(report))==ESP_ERR_INVALID_RESPONSE&&!report[0]);
  decoder=(rfid_config_decoder_t){0};
  p[0].duration_us=0;
  assert(rfid_config_feed(&decoder,p,1)==ESP_ERR_INVALID_RESPONSE);
  p[0]=p[1];
  assert(rfid_config_feed(&decoder,p,2)==ESP_ERR_INVALID_RESPONSE);
}
// Compare only the public FDX-B animal fixture from the upstream unit test.
static bool matches_animal_period(const lf_rfid_rmt_pulse_t *actual, size_t count) {
  if (count != sizeof(reference_fdxb)) return false;
  for (size_t i = 0; i < count; ++i) {
    int expected = reference_fdxb[i];
    if (actual[i].level != (expected > 0) ||
        actual[i].duration_us != 8U * (unsigned)abs(expected)) return false;
  }
  return true;
}

static void animal_reference_output(void) {
  _Static_assert(sizeof(reference_fdxb) == 206, "Momentum FDX-B animal fixture");
  _Static_assert(sizeof(reference_fdxb_data) == 11, "FDX-B animal report size");
  rfid_protocol_record_t pet = {.protocol=RFID_PROTOCOL_FDX_B, .length=sizeof(reference_fdxb_data)};
  memcpy(pet.data, reference_fdxb_data, sizeof(reference_fdxb_data));
  assert(pet.data[7] & 1);
  char summary[RFID_PROTOCOL_BRIEF_SIZE], report[RFID_PROTOCOL_REPORT_SIZE];
  assert(!rfid_protocol_summary(&pet, summary, sizeof(summary)));
  assert(!strcmp(summary, "985-113007399202 No ISO Unavailable"));
  assert(!rfid_protocol_describe_record(&pet, report, sizeof(report)));
  assert(strstr(report, "Country  985  Unknown\nID  985-113007399202\nAnimal  Yes"));
  assert(strstr(report, "Extra data  No\nTemp  Unavailable"));
  lf_rfid_rmt_pulse_t period[sizeof(reference_fdxb)] = {0};
  size_t count = 0;
  assert(!rfid_protocol_encode(&pet, period, sizeof(reference_fdxb), &count));
  assert(matches_animal_period(period, count));
  assert(!matches_animal_period(period, count-1));
  for (size_t shift = 1; shift <= count; ++shift) {
    lf_rfid_rmt_pulse_t first = period[0];
    memmove(period, period + 1, (count - 1) * sizeof(*period));
    period[count - 1] = first;
    assert(matches_animal_period(period, count) == (shift == count));
  }
  for (size_t i = 0; i < count; ++i) {
    period[i].level = !period[i].level;
    assert(!matches_animal_period(period, count));
    period[i].level = !period[i].level;
    ++period[i].duration_us;
    assert(!matches_animal_period(period, count));
    --period[i].duration_us;
  }
  assert(matches_animal_period(period, count));
  assert(rfid_protocol_encode(&pet, period, count-1, &count) == ESP_ERR_INVALID_SIZE && !count);
  assert(!memcmp(pet.data, reference_fdxb_data, sizeof(reference_fdxb_data)));
  puts("PASS: FDX-B animal fixture matches all 206 intervals from the first sample");
}

// Non-cryptographic checksums from the pinned animal codecs, before the worker or radio.
#define ANIMAL_CHECK_START UINT64_C(14695981039346656037)
#define ANIMAL_CHECK_MULTIPLIER UINT64_C(1099511628211)

static uint64_t accumulate_animal_value(uint64_t previous, uint32_t value) {
  return (previous ^ value) * ANIMAL_CHECK_MULTIPLIER;
}

static rfid_protocol_record_t animal_case(bool is_b, unsigned index) {
  rfid_protocol_record_t pet = {0};
  if (is_b) {
    pet.protocol = RFID_PROTOCOL_FDX_B;
    pet.length = 11;
    pet.data[7] = 1;
    pet.data[6] = (index & 256U) ? 0x80 : 0;
    pet.data[8] = (uint8_t)index;
    pet.data[9] = (index & 512U) ? 0x80 : 0;
  } else {
    pet.protocol = RFID_PROTOCOL_FDX_A;
    pet.length = 5;
    memset(pet.data, 0x80, pet.length);
    pet.data[index / 256U] = (uint8_t)index;
  }
  return pet;
}

static void compare_animal_cases(bool is_b, lf_rfid_rmt_pulse_t *buffer) {
  const unsigned cases = is_b ? 1024U : 1280U;
  const rfid_protocol_ops_t *ops = is_b ? &rfid_ops_fdx_b : &rfid_ops_fdx_a;
  uint64_t samples = ANIMAL_CHECK_START;
  uint64_t layouts = ANIMAL_CHECK_START;
  unsigned accepted = 0;
  for (unsigned i = 0; i < cases; ++i) {
    rfid_protocol_record_t pet = animal_case(is_b, i);
    const rfid_protocol_record_t original = pet;
    void *encoder = calloc(1, ops->state_size);
    void *decoder = calloc(1, ops->state_size);
    assert(encoder && decoder);
    ops->initialize(encoder);
    ops->initialize(decoder);
    ops->reset(decoder);
    memcpy(ops->data(encoder), pet.data, pet.length);
    assert(ops->encode(encoder));
    size_t count = 0;
    assert(!rfid_protocol_encode(&pet, buffer, RFID_PROTOCOL_FRAME_MAX, &count));
    assert(is_b ? count >= 224 && count <= 474 : count == 1080);
    samples = accumulate_animal_value(samples, count);
    unsigned first = 0;
    for (size_t j = 0; j < 4 * count; ++j) {
      rfid_symbol_t value = ops->next(encoder);
      uint32_t us = value.cycles * RFID_CARRIER_CYCLE_US;
      if (j < count) samples = accumulate_animal_value(samples, 2 * us + value.level);
      // FDX-A settles during the first period. FDX-B is periodic immediately.
      if (is_b || j >= count) {
        assert(buffer[j % count].level == value.level);
        assert(buffer[j % count].duration_us == us);
      }
      if (ops->feed(decoder, value.level, us)) {
        assert(!memcmp(ops->data(decoder), original.data, pet.length));
        if (!first) first = j + 1;
        ++accepted;
      }
    }
    samples = accumulate_animal_value(samples, first);
    free(encoder);
    free(decoder);
    rfid_program_plan_t plan;
    assert(!rfid_protocol_program(&pet, RFID_PROGRAM_T5577, &plan));
    assert(plan.t5577.count == (is_b ? 5U : 4U));
    layouts = accumulate_animal_value(layouts, plan.t5577.count);
    for (unsigned j = 0; j < plan.t5577.count; j++) {
      layouts = accumulate_animal_value(layouts, plan.t5577.block[j]);
    }
    int result = rfid_protocol_program(&pet, RFID_PROGRAM_EM4305, &plan);
    if (is_b) {
      assert(result == ESP_OK);
      layouts = accumulate_animal_value(layouts, plan.em4305.mask);
      for (unsigned j = 0; j < 16; j++) {
        if ((plan.em4305.mask >> j) & 1) {
          layouts = accumulate_animal_value(layouts, plan.em4305.word[j]);
        }
      }
    } else {
      assert(result == ESP_ERR_NOT_SUPPORTED);
    }
    assert(pet.protocol == original.protocol && pet.length == original.length);
    assert(!memcmp(pet.data, original.data, original.length));
  }
  assert(accepted == (is_b ? 3072U : 1920U));
  assert(samples == (is_b ? UINT64_C(0xf20b5386a1dae205) : UINT64_C(0x0e567d773bb73d25)));
  assert(layouts == (is_b ? UINT64_C(0xd3f9f1971788ef25) : UINT64_C(0x66c1bc087c210425)));
}

static void animal_zero_reference(lf_rfid_rmt_pulse_t *buffer) {
  // Second period of Momentum d3f89dfe's FDX-A codec for animal ID zero.
  // Alternating run lengths of 5- and 4-cycle intervals, starting high.
  static const uint8_t runs[] = {
      2, 12, 10, 12, 10, 12, 10, 14, 10, 36, 30, 14, 20, 24, 10, 12, 10, 14, 10, 12,
      10, 12, 10, 12, 10, 14, 20, 24, 10, 12, 10, 14, 10, 12, 10, 12, 10, 12, 10, 14,
      20, 24, 10, 12, 10, 14, 10, 12, 10, 12, 10, 12, 10, 14, 20, 24, 10, 12, 10, 14,
      10, 12, 10, 12, 10, 12, 10, 14, 20, 24, 10, 12, 10, 14, 10, 12, 10, 12, 10, 12,
      10, 14, 8,
  };
  const rfid_protocol_record_t zero = animal_case(false, 0x80);
  const rfid_protocol_ops_t *ops = &rfid_ops_fdx_a;
  lf_rfid_rmt_pulse_t stable[1080];
  size_t length = 0;
  for (size_t i = 0; i < sizeof(runs); ++i) {
    for (uint8_t j = 0; j < runs[i]; ++j) {
      assert(length < sizeof(stable) / sizeof(*stable));
      stable[length].level = !(length & 1);
      stable[length].duration_us = (i & 1 ? 4U : 5U) * RFID_CARRIER_CYCLE_US;
      ++length;
    }
  }
  assert(length == 1080);
  assert(detect_with(RFID_PROTOCOL_FDX_A, &zero, stable, length) > 0);
  assert(detect_with(RFID_PROTOCOL_ASK, &zero, stable, length) > 0);
  assert(!detect_with(RFID_PROTOCOL_PSK, &zero, stable, length));
  void *codec = calloc(1, ops->state_size);
  assert(codec);
  ops->initialize(codec);
  memcpy(ops->data(codec), zero.data, zero.length);
  for (unsigned start = 0; start < 2; ++start) {
    assert(ops->encode(codec));
    for (size_t i = 0; i < 2 * length; ++i) {
      rfid_symbol_t sample = ops->next(codec);
      uint32_t us = i < 2 ? 4U * RFID_CARRIER_CYCLE_US : stable[i % length].duration_us;
      assert(sample.level == stable[i % length].level);
      assert(sample.cycles * RFID_CARRIER_CYCLE_US == us);
    }
  }
  free(codec);
  size_t count = 0;
  assert(!rfid_protocol_encode(&zero, buffer, RFID_PROTOCOL_FRAME_MAX, &count));
  assert(count == length);
  for (size_t i = 0; i < count; ++i) {
    assert(buffer[i].level == stable[i].level);
    assert(buffer[i].duration_us == stable[i].duration_us);
  }
}

// Synthetic animal telemetry only. Compare acceptance positions as well as record values.
static void animal_timing_edges(bool is_b, lf_rfid_rmt_pulse_t *buffer) {
  static const uint32_t durations[] = {
      1, 10, 20, 21, 22, 23, 31, 32, 33, 35, 36, 37, 39, 40, 41, 49, 50, 58, 60, 67, 68,
      69, 70, 99, 100, 101, 127, 128, 187, 188, 189, 191, 195, 196, 197, 255, 256, 315, 316,
      317, 500,
  };
  const rfid_protocol_ops_t *ops = is_b ? &rfid_ops_fdx_b : &rfid_ops_fdx_a;
  const size_t period = is_b ? sizeof(reference_fdxb) : 1080U;
  const size_t step = is_b ? 13U : 71U;
  const size_t samples = 5U * period;
  const rfid_protocol_record_t animal = animal_case(false, 0x80);
  const uint8_t *expected = is_b ? reference_fdxb_data : animal.data;
  assert(samples <= RFID_PROTOCOL_FRAME_MAX);
  void *state = calloc(1, ops->state_size);
  assert(state);
  ops->initialize(state);
  if (!is_b) {
    memcpy(ops->data(state), expected, animal.length);
    assert(ops->encode(state));
  }
  for (size_t i = 0; i < samples; ++i) {
    if (is_b) {
      int v = reference_fdxb[i % period];
      buffer[i].level = v > 0;
      buffer[i].duration_us = abs(v) * RFID_CARRIER_CYCLE_US;
    } else {
      rfid_symbol_t v = ops->next(state);
      buffer[i].level = v.level;
      buffer[i].duration_us = v.cycles * RFID_CARRIER_CYCLE_US;
    }
  }
  uint64_t positions = ANIMAL_CHECK_START;
  size_t accepted = 0;
  for (size_t i = 0; i < sizeof(durations) / sizeof(durations[0]); ++i) {
    for (size_t offset = 0; offset < period; offset += step) {
      ops->reset(state);
      memset(ops->data(state), 0x5a, ops->info.data_size);
      for (size_t j = 0; j < samples; ++j) {
        uint32_t us = j % period == offset ? durations[i] : buffer[j].duration_us;
        if (ops->feed(state, buffer[j].level, us)) {
          assert(!memcmp(ops->data(state), expected, ops->info.data_size));
          positions = accumulate_animal_value(positions, j + 1);
          ++accepted;
        }
      }
      positions = accumulate_animal_value(positions, 0);
    }
  }
  assert(accepted == (is_b ? 296U : 1264U));
  assert(positions == (is_b ? UINT64_C(0x8547fbd55e0e823d) : UINT64_C(0xd35b918720351a65)));
  free(state);
}

static void animal_frame_boundaries(void) {
  const rfid_protocol_ops_t *ops = &rfid_ops_fdx_b;
  void *state = calloc(1, ops->state_size);
  assert(state);
  ops->initialize(state);
  const size_t first = 235;
  const size_t period = sizeof(reference_fdxb);
  for (unsigned fault = 0; fault < 4; ++fault) {
    ops->reset(state);
    memset(ops->data(state), 0x5a, ops->info.data_size);
    for (size_t i = 0; i < first; ++i) {
      int sample = reference_fdxb[i % period];
      uint32_t duration = abs(sample) * RFID_CARRIER_CYCLE_US;
      if (fault == 0 && i == first - 1) break;
      if (fault == 1 && i == 2) duration = 256; // Incomplete short pair.
      if (fault == 2 && i == 21) {
        assert(!ops->feed(state, false, 128)); // Missing group marker.
        duration = 128;
      }
      if (fault == 3 && i == 22) {
        duration = 256; // One data bit changes, without changing the check bytes.
        ++i;
      }
      assert(!ops->feed(state, sample > 0, duration));
    }
    for (size_t i = 0; i < ops->info.data_size; ++i) assert(ops->data(state)[i] == 0x5a);
    ops->reset(state);
    for (size_t i = 0; i < 7 * period; ++i) {
      int sample = reference_fdxb[i % period];
      bool found = ops->feed(state, sample > 0, abs(sample) * RFID_CARRIER_CYCLE_US);
      assert(found == (i + 1 >= first && (i + 1 - first) % (2 * period) == 0));
      if (found) assert(!memcmp(ops->data(state), reference_fdxb_data, ops->info.data_size));
    }
  }
  free(state);
}

static void animal_report_fields(void) {
  char report[RFID_PROTOCOL_REPORT_SIZE], expected[180], brief[RFID_PROTOCOL_BRIEF_SIZE];
  rfid_protocol_record_t pet = {.protocol = RFID_PROTOCOL_FDX_A, .length = 5};
  for (unsigned i = 0; i < pet.length; ++i) {
    memset(pet.data, 0x80, pet.length);
    for (unsigned value = 0; value <= UINT8_MAX; ++value) {
      pet.data[i] = (uint8_t)value;
      unsigned long long id = (unsigned long long)(value % 128U) << (8U * (4U - i));
      const char *status = __builtin_parity(value) ? "OK" : "Invalid";
      snprintf(expected, sizeof(expected), "\nID  %010llX\nOdd parity  %s", id, status);
      assert(rfid_protocol_describe_record(&pet, report, sizeof(report)) == ESP_OK);
      assert(strstr(report, expected) && pet.data[i] == value);
      assert(rfid_protocol_brief(&pet, brief, sizeof(brief)) == ESP_OK);
      assert(strstr(brief, status) && !strstr(brief, "ID"));
      snprintf(expected, sizeof(expected), "ID %010llX  Odd parity %s", id, status);
      assert(rfid_protocol_summary(&pet, brief, sizeof(brief)) == ESP_OK);
      assert(!strcmp(brief, expected) && pet.data[i] == value);
      assert(rfid_protocol_display_summary(&pet, brief, sizeof(brief)) == ESP_OK);
      assert(!strcmp(brief, expected) && pet.data[i] == value);
    }
  }

  pet = (rfid_protocol_record_t){.protocol = RFID_PROTOCOL_FDX_B, .length = 11};
  pet.data[9] = 0x80;
  for (unsigned flags = 0; flags <= UINT16_MAX; ++flags) {
    // Generate the 16 metadata bits in display order, outside the codec.
    pet.data[6] = pet.data[7] = 0;
    for (unsigned bit = 0; bit < 16; ++bit) {
      if (flags & (1U << bit)) pet.data[6 + bit / 8] |= 0x80U >> (bit % 8);
    }
    snprintf(expected, sizeof(expected),
             "\nAnimal  %s\nExtra data  %s\n%s  23.33 C / 74.00 F\nVisual digit  %u\nReplacement  %u"
             "\nUser info  %02X\nRUDI  %u   RFU  %u",
             (flags & 0x8000U) ? "Yes" : "No", (flags & 1U) ? "Yes" : "No",
             (flags & 1U) ? "Temp" : "Temp code",
             (flags >> 2) & 7U, (flags >> 12) & 7U, (flags >> 7) & 31U,
             (flags >> 1) & 1U, (flags >> 5) & 3U);
    assert(rfid_protocol_describe_record(&pet, report, sizeof(report)) == ESP_OK);
    assert(strstr(report, expected));
    assert(rfid_protocol_summary(&pet, brief, sizeof(brief)) == ESP_OK);
    const char *number = flags & 1U ? "000-000000000000 No ISO 23.33C/74.00F"
                                    : "000-000000000000 N/A 23.33C/74.00F?";
    const char *legacy = flags & 1U ? "000 Unknown  23.33 C / 74.00 F"
                                    : "000 Unknown  23.33 C / 74.00 F?";
    assert(!strcmp(brief, (flags & 0x8000U) ? number : legacy));
    rfid_protocol_record_t before = pet;
    assert(rfid_protocol_display_summary(&pet, brief, sizeof(brief)) == ESP_OK);
    assert(!strcmp(brief, number) && !memcmp(pet.data, before.data, pet.length));
  }

  for (unsigned bit = 0; bit < 38; ++bit) {
    memset(pet.data, 0, pet.length);
    pet.data[bit / 8] |= 0x80U >> (bit % 8);
    snprintf(expected, sizeof(expected), "\nID  000-%012llu\n", 1ULL << bit);
    assert(rfid_protocol_describe_record(&pet, report, sizeof(report)) == ESP_OK);
    assert(strstr(report, expected));
    snprintf(expected, sizeof(expected), "000-%012llu No ISO Unavailable", 1ULL << bit);
    assert(rfid_protocol_display_summary(&pet, brief, sizeof(brief)) == ESP_OK);
    assert(!strcmp(brief, expected));
    pet.data[7] = 1;
    assert(rfid_protocol_summary(&pet, brief, sizeof(brief)) == ESP_OK && !strcmp(brief, expected));
  }
  memset(pet.data, 0xff, 6);
  pet.data[6] = pet.data[9] = 0x80;
  pet.data[7] = 1;
  pet.data[8] = 0xff;
  const char longest[] = "1023-274877906943 No ISO 51.67C/125.00F";
  assert(sizeof(longest) == sizeof(brief));
  for (size_t n = 1; n < sizeof(longest); ++n) {
    memset(brief, '*', sizeof(brief));
    assert(rfid_protocol_summary(&pet, brief, n) == ESP_ERR_INVALID_SIZE);
    assert(!brief[0] && brief[n] == '*');
  }
  assert(rfid_protocol_summary(&pet, brief, sizeof(brief)) == ESP_OK && !strcmp(brief, longest));
  pet.data[7] = 0;
  for (size_t n = 1; n < sizeof(longest); ++n) {
    memset(brief, '*', sizeof(brief));
    assert(rfid_protocol_display_summary(&pet, brief, n) == ESP_ERR_INVALID_SIZE);
    assert(!brief[0] && brief[n] == '*');
  }
  assert(rfid_protocol_display_summary(&pet, brief, sizeof(brief)) == ESP_OK);
  assert(!strcmp(brief, longest));
  assert(rfid_protocol_display_summary(&pet, NULL, sizeof(brief)) == ESP_ERR_INVALID_ARG);
  assert(rfid_protocol_display_summary(&pet, brief, 0) == ESP_ERR_INVALID_ARG);
  assert(rfid_protocol_display_summary(NULL, brief, sizeof(brief)) == ESP_ERR_INVALID_ARG && !*brief);
  assert(rfid_protocol_summary(&pet, NULL, sizeof(brief)) == ESP_ERR_INVALID_ARG);
  assert(rfid_protocol_summary(&pet, brief, 0) == ESP_ERR_INVALID_ARG);
  assert(rfid_protocol_summary(NULL, brief, sizeof(brief)) == ESP_ERR_INVALID_ARG && !*brief);
  pet.length--;
  assert(rfid_protocol_summary(&pet, brief, sizeof(brief)) == ESP_ERR_INVALID_ARG && !*brief);
  assert(rfid_protocol_display_summary(&pet, brief, sizeof(brief)) == ESP_ERR_INVALID_ARG && !*brief);
}
int main(void){
  animal_reference_output();
  animal_report_fields();
  configuration_vectors();
  report_variants();
  lf_rfid_rmt_pulse_t *p=calloc(RFID_PROTOCOL_FRAME_MAX,sizeof(*p));assert(p);
  animal_zero_reference(p);
  puts("PASS: independent zero-ID FDX-A animal fixture, startup and stable cycle");
  compare_animal_cases(false, p);
  compare_animal_cases(true, p);
  animal_timing_edges(false, p);
  animal_timing_edges(true, p);
  animal_frame_boundaries();
  puts("PASS: 1312 animal timing variations, incomplete frames, CRC and reset");
  puts("PASS: independent checksums for 1280 FDX-A and 1024 FDX-B synthetic animal cases");
  assert(!rfid_protocol_info(RFID_PROTOCOL_COUNT) && !rfid_protocol_info(-1));
  assert(rfid_protocol_find(NULL,NULL)==ESP_ERR_INVALID_ARG);
  rfid_protocol_id_t id;
  assert(rfid_protocol_find("unknown",&id)==ESP_ERR_NOT_FOUND);
  rfid_protocol_decoder_t *decoder=NULL;
  assert(rfid_protocol_decoder_create(RFID_PROTOCOL_COUNT,&decoder)==ESP_ERR_INVALID_ARG);
  assert(rfid_protocol_decoder_create(RFID_PROTOCOL_AUTO,&decoder)==ESP_OK);
  assert(rfid_protocol_decoder_reset(decoder)==ESP_OK);
  assert(!rfid_protocol_decoder_has_candidate(decoder));rfid_protocol_decoder_free(decoder);
  for(unsigned group=RFID_PROTOCOL_ASK;group<=RFID_PROTOCOL_PSK;group++){
    assert(rfid_protocol_decoder_create(group,&decoder)==ESP_OK);
    assert(rfid_protocol_decoder_reset(decoder)==ESP_OK);
  assert(!rfid_protocol_decoder_has_candidate(decoder));
    rfid_protocol_decoder_free(decoder);
  }
  char report[RFID_PROTOCOL_REPORT_SIZE];
  assert(rfid_protocol_describe(NULL,report,sizeof(report))==ESP_ERR_INVALID_ARG);
  char brief[RFID_PROTOCOL_BRIEF_SIZE]="unset";
  assert(rfid_protocol_brief(NULL,brief,sizeof(brief))==ESP_ERR_INVALID_ARG&&!*brief);
  assert(rfid_protocol_brief(NULL,NULL,sizeof(brief))==ESP_ERR_INVALID_ARG);
  assert(rfid_protocol_brief(NULL,brief,0)==ESP_ERR_INVALID_ARG);
  rfid_protocol_record_t bad={.protocol=RFID_PROTOCOL_AUTO};
  assert(rfid_protocol_brief(&bad,brief,sizeof(brief))==ESP_ERR_INVALID_ARG&&!*brief);
  bad.protocol=RFID_PROTOCOL_FDX_B;
  assert(rfid_protocol_brief(&bad,brief,sizeof(brief))==ESP_ERR_INVALID_ARG&&!*brief);
  assert(rfid_protocol_describe_record(&bad,report,sizeof(report))==ESP_ERR_INVALID_ARG&&!*report);
  assert(rfid_protocol_describe_record(&bad,NULL,0)==ESP_ERR_INVALID_ARG);
  assert(rfid_protocol_describe_layout(RFID_PROTOCOL_AUTO,report,sizeof(report))==ESP_ERR_INVALID_ARG&&!report[0]);
  assert(rfid_protocol_describe_layout(RFID_PROTOCOL_COUNT,NULL,0)==ESP_ERR_INVALID_ARG);
  for(unsigned protocol=0;protocol<RFID_PROTOCOL_COUNT;protocol++) {
    const rfid_protocol_info_t *info=rfid_protocol_info(protocol);
    assert(info && info->data_size>0 && info->data_size<=RFID_PROTOCOL_DATA_MAX);
    assert(rfid_protocol_find(info->name,&id)==ESP_OK && id==protocol);
    rfid_protocol_record_t r={.protocol=protocol,.length=info->data_size};
    if(protocol==RFID_PROTOCOL_PAC_STANLEY)memcpy(r.data,"01234567",8);
    if(protocol==RFID_PROTOCOL_AWID || protocol==RFID_PROTOCOL_PYRAMID)r.data[0]=26;
    if(protocol==RFID_PROTOCOL_FDX_A)memset(r.data,0x80,r.length);
    if(protocol==RFID_PROTOCOL_INSTA_FOB){r.data[1]=0x10;r.data[2]=0x70;r.data[3]=0x60;}
    if(protocol==RFID_PROTOCOL_KERI)r.data[0]=0x80;
    if(protocol==RFID_PROTOCOL_NORALSY)r.data[0]=0xBB;
    if(protocol==RFID_PROTOCOL_GPROXII){
      const uint8_t decoded[9]={0,0x68,0,0,0,0,0,0x40,0};
      r.data[0]=0xF8;
      for(unsigned bit=0;bit<72;bit++){
        unsigned wire=6+(bit/4)*5+bit%4;
        bool value=(decoded[bit/8]>>(bit%8))&1;
        if(value)r.data[wire/8]|=1U<<(7-wire%8);
      }
    }
    if(protocol==RFID_PROTOCOL_IDTECK)memcpy(r.data,"IDTK",4);
    if(protocol==RFID_PROTOCOL_INDALA224){const uint8_t v[]={0x80,0,0,1,0xB2,0x35,0x23,0xA6,0xC2,0xE3,0x1E,0xBA,0x3C,0xBE,0xE4,0xAF,0xB3,0xC6,0xAD,0x1F,0xCF,0x64,0x93,0x93,0x92,0x8C,0x14,0xE5};memcpy(r.data,v,sizeof(v));}
    size_t count=0;
    char label[RFID_PROTOCOL_LABEL_SIZE];
    assert(rfid_protocol_label(protocol,NULL,1)==ESP_ERR_INVALID_ARG);
    assert(rfid_protocol_label(protocol,label,0)==ESP_ERR_INVALID_ARG);
    assert(rfid_protocol_label(RFID_PROTOCOL_AUTO,label,sizeof(label))==ESP_ERR_INVALID_ARG&&!*label);
    assert(rfid_protocol_label(protocol,label,sizeof(label))==ESP_OK&&strstr(label,info->name));
    size_t label_length=strlen(label);
    assert(rfid_protocol_label(protocol,label,label_length)==ESP_ERR_INVALID_SIZE&&!*label);
    assert(rfid_protocol_label(protocol,label,label_length+1)==ESP_OK&&strlen(label)==label_length);
    assert(rfid_protocol_describe(&r,report,4)==ESP_ERR_INVALID_SIZE && !*report);
    assert(rfid_protocol_describe(&r,report,sizeof(report))==ESP_OK);
    char details[RFID_PROTOCOL_REPORT_SIZE];
    const char *layout_start=strstr(report,"\nCalculated layout");
    assert(layout_start);
    size_t prefix=(size_t)(layout_start-report);
    assert(rfid_protocol_describe_record(&r,details,prefix)==ESP_ERR_INVALID_SIZE&&!*details);
    assert(rfid_protocol_describe_record(&r,details,prefix+1)==ESP_OK);
    assert(strlen(details)==prefix&&!memcmp(details,report,prefix));
    assert(!strstr(details,"Calculated layout"));
    static const char *fields[]={
      "Variant  EM4100/64","Variant  EM4100/32","Variant  EM4100/16","Epilogue  24",
      "Format  26 bits","IDTECK header  OK","Format  26 bits","Variant  Extended",
      "Version  0","Format  26 bits","Odd parity  OK","Country  000",
      "Format  37 bits","Variant  HID Extended","Format  26 bits","Frame check  XOR",
      "Frame check  Checksum","Format  Paradox Prox","Check  Parity and XOR","Payload  28 bits",
      "Frame check  CRC-8","Mode  0","Format  RKKTH","Payload  90 framed bits",
      "Year  2000","Block header  OK"
    };
    _Static_assert(sizeof(fields)/sizeof(*fields)==RFID_PROTOCOL_COUNT,"missing format");
    assert(strstr(report,fields[protocol])&&strstr(report,"Stored  ")&&strstr(report,"Frame  "));
    assert(strstr(report,"Calculated layout"));
    unsigned before=allocations;
    fail_allocation=true;
    assert(rfid_protocol_brief(&r,brief,sizeof(brief))==ESP_OK&&*brief);
    char summary[RFID_PROTOCOL_BRIEF_SIZE];
    assert(rfid_protocol_summary(&r,summary,sizeof(summary))==ESP_OK);
    if(protocol!=RFID_PROTOCOL_FDX_A)assert(!strcmp(summary,brief));
    else assert(!strcmp(summary,"ID 0000000000  Odd parity OK"));
    char current[RFID_PROTOCOL_BRIEF_SIZE];
    assert(rfid_protocol_display_summary(&r,current,sizeof(current))==ESP_OK);
    assert(!strcmp(current,protocol==RFID_PROTOCOL_FDX_B?"000-000000000000 No ISO Unavailable":summary));
    size_t short_size=strlen(brief);
    assert(short_size<sizeof(brief)&&!strpbrk(brief,"\r\n")&&!strstr(brief,"ID  "));
    if(protocol==RFID_PROTOCOL_FDX_B)assert(!strcmp(brief,"000 Unknown  Unavailable"));
    else assert(strstr(brief,fields[protocol])&&strstr(report,brief));
    assert(rfid_protocol_brief(&r,brief,short_size)==ESP_ERR_INVALID_SIZE&&!*brief);
    assert(rfid_protocol_brief(&r,brief,short_size+1)==ESP_OK&&strlen(brief)==short_size);
    fail_allocation=false;assert(allocations==before);
    unsigned rows=1;
    for(const char *q=report;*q;q++)if(*q=='\n')rows++;
    assert(rows<=20);
    assert(strstr(report,info->name)&&strstr(report,"T5577")&&strstr(report,"EM4305"));
    assert(strstr(report,"Coding  ")&&!strstr(report,"Coding  Unknown")&&strstr(report,"Rate  RF/"));
    if(protocol==RFID_PROTOCOL_FDX_A){
      assert(strstr(report,"Odd parity  OK"));
      rfid_protocol_record_t invalid=r;invalid.data[0]=0;
      assert(rfid_protocol_describe(&invalid,report,sizeof(report))==ESP_OK);
      assert(strstr(report,"Odd parity  Invalid"));
    }
    if(protocol==RFID_PROTOCOL_AWID||protocol==RFID_PROTOCOL_PYRAMID)assert(strstr(report,"Format  26 bits"));
    if(protocol==RFID_PROTOCOL_IO_PROX_XSF)assert(strstr(report,"Version  0"));
    if(protocol==RFID_PROTOCOL_FDX_B){
      rfid_protocol_record_t animal=r;
      animal.data[0]=0x80;animal.data[4]=2;animal.data[7]=1;
      assert(rfid_protocol_describe(&animal,report,sizeof(report))==ESP_OK);
      assert(strstr(report,"Country  001  Unknown")&&strstr(report,"ID  001-000000000001")&&strstr(report,"Animal  Yes"));
      assert(strstr(report,"Temp  Unavailable"));
      animal.data[6]=0x80;animal.data[8]=0x80;
      assert(rfid_protocol_describe(&animal,report,sizeof(report))==ESP_OK&&strstr(report,"Temp  23.44 C"));
      animal.data[9]=0x80;
      assert(rfid_protocol_describe(&animal,report,sizeof(report))==ESP_OK&&strstr(report,"Temp  Unavailable"));
      for(unsigned sample=0;sample<256;sample++){
        rfid_protocol_record_t pet={.protocol=RFID_PROTOCOL_FDX_B,.length=11};
        pet.data[4]=0x01;pet.data[5]=0x73;pet.data[6]=0x80;pet.data[7]=1;
        for(unsigned bit=0;bit<8;bit++)if(sample&(1U<<bit))pet.data[8]|=0x80U>>bit;
        pet.data[9]=__builtin_parity(sample)?0:0x80;
        char expected[40];
        double fahrenheit=74.0+sample/5.0;
        snprintf(expected,sizeof(expected),"%.2f C / %.2f F",(fahrenheit-32.0)/1.8,fahrenheit);
        assert(rfid_protocol_brief(&pet,brief,sizeof(brief))==ESP_OK);
        assert(!strncmp(brief,"826 GB/GBR  ",12)&&!strcmp(brief+12,expected));
        char full[80];
        snprintf(full,sizeof(full),"826-000000000000 GB/GBR %.2fC/%.2fF",(fahrenheit-32.0)/1.8,fahrenheit);
        assert(rfid_protocol_summary(&pet,summary,sizeof(summary))==ESP_OK&&!strcmp(summary,full));
        assert(rfid_protocol_describe(&pet,report,sizeof(report))==ESP_OK&&strstr(report,expected));
        assert(strstr(report,"EM4305  5 words"));
        uint8_t valid=pet.data[9];
        for(unsigned flags=0;flags<4;flags++){
          rfid_protocol_record_t iso=pet;
          iso.data[6]=(flags&1U)?0x80:0;
          iso.data[7]=(flags>>1)&1U;
          for(unsigned nibble=0;nibble<16;nibble++){
            iso.data[9]=(uint8_t)(nibble<<4);
            assert(rfid_protocol_display_summary(&iso,current,sizeof(current))==ESP_OK);
            if(iso.data[9]!=valid){
              assert(!strcmp(current,"826-000000000000 GB/GBR Unavailable"));
            }else{
              assert(!strncmp(current,full,strlen(full)));
              assert(!strcmp(current+strlen(full),iso.data[6]?"":"?"));
            }
          }
        }
        for(unsigned shift=0;shift<4;shift++){
          pet.data[9]=valid^(0x80U>>shift);
          assert(rfid_protocol_brief(&pet,brief,sizeof(brief))==ESP_OK&&strstr(brief,"Unavailable"));
          assert(rfid_protocol_summary(&pet,summary,sizeof(summary))==ESP_OK);
          assert(!strcmp(summary,"826-000000000000 GB/GBR Unavailable"));
          assert(rfid_protocol_describe(&pet,report,sizeof(report))==ESP_OK&&strstr(report,"Temp  Unavailable"));
        }
        pet.data[9]=valid;pet.data[6]=0;
        assert(rfid_protocol_brief(&pet,brief,sizeof(brief))==ESP_OK&&strstr(brief,"Unavailable"));
        snprintf(full,sizeof(full),"826-000000000000 GB/GBR %.2fC/%.2fF?",
                 (fahrenheit-32.0)/1.8,fahrenheit);
        assert(rfid_protocol_summary(&pet,summary,sizeof(summary))==ESP_OK&&!strcmp(summary,full));
        snprintf(full,sizeof(full),"Extra data  No\nTemp code  %s",expected);
        assert(rfid_protocol_describe(&pet,report,sizeof(report))==ESP_OK&&strstr(report,full));
        for(unsigned shift=0;shift<4;shift++){
          pet.data[9]=valid^(0x80U>>shift);
          assert(rfid_protocol_summary(&pet,summary,sizeof(summary))==ESP_OK);
          assert(!strcmp(summary,"826-000000000000 GB/GBR Unavailable"));
          assert(rfid_protocol_describe(&pet,report,sizeof(report))==ESP_OK);
          assert(strstr(report,"Temp  Unavailable")&&!strstr(report,"Temp code"));
        }
      }
      unsigned assigned=0;
      for(unsigned code=0;code<1024;code++){
        animal.data[4]=0;animal.data[5]=0;
        for(unsigned bit=0;bit<10;bit++){
          unsigned pos=38+bit;
          if(code&(1U<<bit))animal.data[pos/8]|=0x80U>>(pos%8);
        }
        assert(rfid_protocol_describe(&animal,report,sizeof(report))==ESP_OK);
        char prefix[32];
        snprintf(prefix,sizeof(prefix),"\nCountry  %03u  ",code);
        assert(rfid_protocol_brief(&animal,brief,sizeof(brief))==ESP_OK);
        assert(strstr(brief,"Unavailable")&&!strstr(brief,"000000000001"));
        char identifier[32];
        snprintf(identifier,sizeof(identifier),"\nID  %03u-000000000001\n",code);
        assert(strstr(report,identifier));
        const char *field=strstr(report,prefix);
        assert(field);
        field+=strlen(prefix);
        assert(rfid_protocol_summary(&animal,summary,sizeof(summary))==ESP_OK);
        char display[64];
        snprintf(display,sizeof(display),"%03u-000000000001 %.6s Unavailable",code,
                 strncmp(field,"Unknown\n",8)?field:"No ISO");
        assert(!strcmp(display,summary));
        rfid_protocol_record_t unmarked=animal;
        unmarked.data[6]=0;unmarked.data[8]=0xff;unmarked.data[9]=0x80;
        snprintf(display,sizeof(display),"%03u-000000000001 %.6s 51.67C/125.00F?",code,
                 strncmp(field,"Unknown\n",8)?field:"N/A");
        assert(rfid_protocol_summary(&unmarked,summary,sizeof(summary))==ESP_OK);
        assert(!strcmp(display,summary)&&strlen(display)<RFID_PROTOCOL_BRIEF_SIZE);
        unmarked.data[7]=0;
        assert(rfid_protocol_display_summary(&unmarked,summary,sizeof(summary))==ESP_OK);
        assert(!strcmp(display,summary));
        assert(rfid_protocol_brief(&unmarked,brief,sizeof(brief))==ESP_OK&&strstr(brief,"Unavailable"));
        if(strncmp(field,"Unknown\n",8)){
          assigned++;
          assert(!strncmp(field,brief+4,6));
          assert(strspn(field,"ABCDEFGHIJKLMNOPQRSTUVWXYZ")==2&&field[2]=='/');
          assert(strspn(field+3,"ABCDEFGHIJKLMNOPQRSTUVWXYZ")==3&&field[6]==' ');
          assert(field[7]&&field[7]!='\n');
        }
        if(code==4)assert(strstr(report,"AF/AFG Afghanistan\n"));
        if(code==76)assert(strstr(report,"Country  076  BR/BRA Brazil\n"));
        if(code==248)assert(strstr(report,"AX/ALA Åland Islands\n"));
        if(code==531)assert(strstr(report,"CW/CUW Curaçao\n"));
        if(code==826){
          assert(strstr(report,"GB/GBR United Kingdom of Great Britain and Northern Ireland\n"));
          size_t used=strlen(report);
          assert(rfid_protocol_describe(&animal,report,used)==ESP_ERR_INVALID_SIZE&&!*report);
          assert(rfid_protocol_describe(&animal,report,used+1)==ESP_OK&&strlen(report)==used);
        }
        if(code==894)assert(strstr(report,"ZM/ZMB Zambia\n"));
        if(code>894)assert(strstr(report,"Unknown")&&strstr(brief,"Unknown"));
      }
      assert(assigned==249);
      memset(animal.data,0xff,animal.length);
      assert(rfid_protocol_describe(&animal,report,sizeof(report))==ESP_OK&&strstr(report,"Country  1023  Unknown"));
      assert(strstr(report,"ID  1023-274877906943\n"));
      animal.data[4]=0xfd;animal.data[5]=0x73;animal.data[9]=0x80;
      assert(!rfid_protocol_describe(&animal,report,sizeof(report)));
      assert(strstr(report,"ID  826-274877906943\n")&&strstr(report,"Temp  51.67 C / 125.00 F"));
      assert(strstr(report,"Visual digit  7\nReplacement  7\nUser info  1F\nRUDI  1   RFU  3"));
      assert(strlen(report)<RFID_PROTOCOL_REPORT_SIZE);
    }
    assert(rfid_protocol_encode(&r,p,RFID_PROTOCOL_FRAME_MAX,&count)==ESP_OK && count>0);
    for(size_t n=0;n<count;n++)assert(p[n].duration_us>0 && p[n].duration_us<=200000);
    if(info->has_psk && !info->has_ask){printf("PSK demod model %s\n",info->name);fflush(stdout);assert(psk_roundtrip(&r,p,count)>0);}
    if(protocol==RFID_PROTOCOL_GPROXII || protocol==RFID_PROTOCOL_NORALSY || protocol==RFID_PROTOCOL_FDX_B || protocol<=RFID_PROTOCOL_H10301 || protocol==RFID_PROTOCOL_IO_PROX_XSF ||
       protocol==RFID_PROTOCOL_AWID || protocol==RFID_PROTOCOL_FDX_A ||
       protocol==RFID_PROTOCOL_HID_GENERIC || protocol==RFID_PROTOCOL_HID_EX_GENERIC ||
       protocol==RFID_PROTOCOL_PYRAMID || protocol==RFID_PROTOCOL_VIKING ||
       protocol==RFID_PROTOCOL_JABLOTRON || protocol==RFID_PROTOCOL_PARADOX ||
       protocol==RFID_PROTOCOL_PAC_STANLEY || protocol==RFID_PROTOCOL_GALLAGHER ||
       protocol==RFID_PROTOCOL_SECURAKEY || protocol==RFID_PROTOCOL_INSTA_FOB) {
      printf("roundtrip %s\n",info->name);fflush(stdout);assert(roundtrip(&r,p,count)>0);
    }
    size_t short_count=123;
    assert(rfid_protocol_encode(&r,p,1,&short_count)==ESP_ERR_INVALID_SIZE && short_count==0);
    rfid_program_plan_t plan;
    assert(rfid_protocol_program(&r,RFID_PROGRAM_T5577,&plan)==ESP_OK && plan.t5577.count<=8);
    lf_rfid_rmt_pulse_t program[RFID_PROGRAM_PULSE_MAX];
    rfid_program_wave_t wave={.pulses=program,.capacity=RFID_PROGRAM_PULSE_MAX};
    assert(rfid_program_build(&plan,&wave)==ESP_OK && wave.count>0);
    int result=rfid_protocol_program(&r,RFID_PROGRAM_EM4305,&plan);
    bool supports_em4305 = protocol == RFID_PROTOCOL_EM4100 || protocol == RFID_PROTOCOL_EM4100_32 ||
      protocol == RFID_PROTOCOL_EM4100_16 || protocol == RFID_PROTOCOL_ELECTRA || protocol == RFID_PROTOCOL_FDX_B ||
      protocol == RFID_PROTOCOL_GALLAGHER || protocol == RFID_PROTOCOL_GPROXII || protocol == RFID_PROTOCOL_JABLOTRON ||
      protocol == RFID_PROTOCOL_SECURAKEY || protocol == RFID_PROTOCOL_VIKING;
    assert(result == (supports_em4305 ? ESP_OK : ESP_ERR_NOT_SUPPORTED));
    assert(rfid_protocol_describe_layout(r.protocol,report,sizeof(report))==ESP_OK);
    assert(strstr(report,"No tag accessed")&&strstr(report,"Locks  Unknown"));
    assert(strstr(report,"Password  Unsupported")&&strstr(report,"Config  Block 0"));
    bool conflict=protocol==RFID_PROTOCOL_INDALA224||protocol==RFID_PROTOCOL_INSTA_FOB;
    if(protocol==RFID_PROTOCOL_SECURAKEY){
      assert(strstr(report,"RF/40  330 pF only"));
      assert(strstr(report,"RKKTH  Blocks 1-2")&&strstr(report,"RKKT  Blocks 1-3"));
      assert(strstr(report,"RKKTH  Words 5-6")&&strstr(report,"RKKT  Words 5-7"));
    }else assert(strstr(report,conflict?"Password slot  Conflict":"Password slot  Not used"));
    if(conflict)assert(strstr(report,"Used  224 of 224 bits"));
    if(protocol==RFID_PROTOCOL_KERI)assert(strstr(report,"PSK1  RF/32"));
    if(supports_em4305){
      assert(strstr(report,"Config  Word 4")&&strstr(report,"W14-15  Untouched"));
      if(protocol==RFID_PROTOCOL_FDX_B)assert(strstr(report,"Data  Words 5-8\nUsed  128 of 288 bits\nBiphase  RF/32"));
    }else assert(strstr(report,"EM4305  Unsupported")&&!strstr(report,"Config  Word"));
    size_t used=strlen(report);
    assert(rfid_protocol_describe_layout(r.protocol,report,used+1)==ESP_OK);
    assert(rfid_protocol_describe_layout(r.protocol,report,used)==ESP_ERR_INVALID_SIZE&&!report[0]);
    assert(rfid_protocol_describe_layout(r.protocol,report,2)==ESP_ERR_INVALID_SIZE&&!report[0]);
    if(result==ESP_OK)assert(rfid_program_build(&plan,&wave)==ESP_OK);
    fail_allocation=true;
    assert(rfid_protocol_encode(&r,p,RFID_PROTOCOL_FRAME_MAX,&count)==ESP_ERR_NO_MEM && !count);
    assert(rfid_protocol_program(&r,RFID_PROGRAM_T5577,&plan)==ESP_ERR_NO_MEM);
    assert(rfid_protocol_describe(&r,report,sizeof(report))==ESP_ERR_NO_MEM && !*report);
    assert(rfid_protocol_describe_layout(r.protocol,report,sizeof(report))==ESP_ERR_NO_MEM && !*report);
    assert(rfid_protocol_decoder_create(protocol,&decoder)==ESP_ERR_NO_MEM && !decoder);
    fail_allocation=false;r.length++;
    assert(rfid_protocol_validate(&r)==ESP_ERR_INVALID_ARG);
  }
  unsigned checks=0;size_t cancelled_count=123;
  rfid_protocol_record_t cancel_record={.protocol=RFID_PROTOCOL_INDALA224,.length=28};
  rfid_protocol_encode_request_t cancel_request={.record=&cancel_record,.pulses=p,.capacity=RFID_PROTOCOL_FRAME_MAX,.is_cancelled=cancel_encoding,.context=&checks};
  assert(rfid_protocol_encode_controlled(&cancel_request,&cancelled_count)==ESP_ERR_INVALID_STATE && !cancelled_count && checks==2);
  reference_vectors();malformed_stream();assert(yields>0 && allocations==releases);free(p);program_vectors();
  puts("PASS: native 26-protocol catalog, bounded waveforms, decoder round-trips, allocation failures and independent T5577/EM4305 waveform parsing");
}
