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
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "spi_protocol.h"
#define EXT_RAM_BSS_ATTR
#define DMA_ATTR
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_TIMEOUT -2
#define ESP_ERR_INVALID_STATE -3
#define SPI_POLL_SLOW_MS 2
#define SPI_POLL_FAST_TRIES 4
#define SPI_POLL_FAST_US 150
#define SPI_POLL_PREWAIT_US 400
#define SPI_CACHED_REQUEST_RETRY_US 20000
#define SPI_BRIDGE_MODE_IRQ 1
static int s_bridge_mode;
static unsigned last_wrong_id, stream_pops;
static unsigned blank_reads, short_stream_reads, cache_fetches;
static bool stream_reply, wrong_stream_id;
static uint16_t stream_bytes;
#define pdMS_TO_TICKS(x) (x)
typedef int esp_err_t;
static int64_t clock_us;
static uint64_t random_value=100, peer_boot=200, peer_master;
static uint32_t peer_seq;
static unsigned executions, commands_sent, syncs;
static unsigned wake_clocks;
static int64_t rx_ready_at;
static unsigned next_tx_rx_gap_us,lost_gap_requests,future_fetch_drops;
#define MODEL_TX_RX_GAP_US 1000

static size_t peer_cached_size;
static uint8_t peer_cache[SPI_TRANSPORT_STREAM_SIZE], peer_response[SPI_TRANSPORT_STREAM_SIZE];
static bool pending, drop_request, corrupt_reply, stale_reply, suppress_peer, recover_reply;
static int64_t esp_timer_get_time(void) {return clock_us;}
static void esp_fill_random(void *out,size_t n) {assert(n==8);random_value++;memcpy(out,&random_value,n);}
static void vTaskDelay(uint32_t ms) {clock_us+=(int64_t)ms*1000;}
static esp_err_t spi_bridge_phy_transmit(const uint8_t *,uint8_t *,size_t);

static void esp_rom_delay_us(unsigned us){clock_us+=us;}
static esp_err_t spi_bridge_phy_wait_irq(uint32_t ms){(void)ms;return ESP_FAIL;}
static bool muse_response_realign(uint8_t *p,size_t n,uint16_t cmd){(void)p;(void)n;(void)cmd;return false;}
static uint16_t stream_pop_into(uint8_t *out,uint16_t used,uint16_t cap){
  if(used || !stream_bytes)return 0;
  assert(stream_bytes<=cap);memset(out,0x42,stream_bytes);stream_pops++;return stream_bytes;
}
uint16_t esp_rom_crc16_le(uint16_t crc,const uint8_t *bytes,uint32_t length) {
  crc=(uint16_t)~crc;
  for(uint32_t i=0;i<length;i++) {
    crc^=bytes[i];
    for(unsigned bit=0;bit<8;bit++)crc=(uint16_t)((crc>>1)^((crc&1)?0x8408:0));
  }
  return (uint16_t)~crc;
}

/* PRODUCTION */
static esp_err_t spi_bridge_phy_transmit(const uint8_t *tx,uint8_t *rx,size_t n) {
  clock_us+=100;
  if(rx)memset(rx,0,n);
  if(suppress_peer)return ESP_OK;
  if(wake_clocks){wake_clocks--;return ESP_OK;}
  if(pending) {
    if(blank_reads){blank_reads--;return ESP_OK;}
    if(n<SPI_TRANSPORT_HEADER_SIZE+peer_cached_size)short_stream_reads++;
    if(rx) {
      size_t count=SPI_TRANSPORT_HEADER_SIZE+peer_cached_size;
      memcpy(rx,peer_response,count<n?count:n);
      if(recover_reply) {
        spi_transport_seal(rx,SPI_FRAME_SIZE,SPI_TRANSPORT_RECOVER,s_master_session,0,UINT32_MAX);
        recover_reply=false;
      }
      if(corrupt_reply){rx[0]^=1;corrupt_reply=false;}
      if(stale_reply) {
        spi_transport_header_t old;memcpy(&old,rx,sizeof(old));
        spi_transport_seal(rx,old.frame_size,SPI_TRANSPORT_RESPONSE,old.master_session,
                           old.slave_session,old.sequence-1);
        stale_reply=false;
      }
    }
    pending=false;
    if(next_tx_rx_gap_us){rx_ready_at=clock_us+next_tx_rx_gap_us;next_tx_rx_gap_us=0;}
    return ESP_OK;
  }
  // Model an ISR that has not promoted queued RX yet; the clocks reach no RX descriptor.
  if(clock_us<rx_ready_at){
    spi_transport_header_t missed;
    if(spi_transport_valid(tx,n,&missed)&&missed.kind==SPI_TRANSPORT_REQUEST)lost_gap_requests++;
    return ESP_OK;
  }
  if(n!=SPI_TRANSPORT_FRAME_SIZE && n!=SPI_TRANSPORT_STREAM_SIZE)return ESP_OK;
  spi_transport_header_t request;
  spi_transport_action_t action=transport_classify(tx,n,peer_master,peer_boot,peer_seq,
                                                   peer_cache,peer_cached_size,&request);
  if(action==SPI_TRANSPORT_DROP){
    if(s_drop_reason==SPI_DROP_SEQUENCE && request.kind==SPI_TRANSPORT_FETCH && request.sequence>peer_seq)future_fetch_drops++;
    return ESP_OK;
  }
  if(action==SPI_TRANSPORT_CACHED){cache_fetches++;pending=true;return ESP_OK;}
  if(action==SPI_TRANSPORT_EXECUTE) {
    commands_sent++;
    if(drop_request){drop_request=false;return ESP_OK;}
    executions++;
  } else {peer_master=request.master_session;syncs++;}
  peer_seq=request.sequence;
  memcpy(peer_cache,tx,request.frame_size+SPI_TRANSPORT_HEADER_SIZE);
  peer_cached_size=SPI_FRAME_SIZE;
  memset(peer_response,0,sizeof(peer_response));
  memcpy(peer_response+SPI_TRANSPORT_HEADER_SIZE,tx+SPI_TRANSPORT_HEADER_SIZE,SPI_FRAME_SIZE);
  spi_header_t *reply=(spi_header_t *)(peer_response+SPI_TRANSPORT_HEADER_SIZE);
  reply->type=SPI_TYPE_RESP;reply->length=1;
  peer_response[SPI_TRANSPORT_HEADER_SIZE+sizeof(*reply)]=0;
  spi_frame_seal(reply,1);
  if(request.frame_size==SPI_STREAM_FRAME_SIZE && action==SPI_TRANSPORT_EXECUTE) {
    uint16_t length;
    const uint8_t *input=tx+SPI_TRANSPORT_HEADER_SIZE+sizeof(*reply);
    memcpy(&length,input,sizeof(length));
    assert(length>=SPI_ETHERNET_REQUEST_META_SIZE);
    uint16_t response_length=length+1;
    reply->type=SPI_TYPE_STREAM;reply->length=0;
    uint8_t *output=(uint8_t *)reply+sizeof(*reply);
    memcpy(output,&response_length,sizeof(response_length));output+=sizeof(response_length);
    memcpy(output,input+sizeof(length),SPI_ETHERNET_REQUEST_META_SIZE);
    output[SPI_ETHERNET_REQUEST_META_SIZE]=SPI_STATUS_OK;
    memcpy(output+SPI_ETHERNET_REPLY_META_SIZE,input+sizeof(length)+SPI_ETHERNET_REQUEST_META_SIZE,
           length-SPI_ETHERNET_REQUEST_META_SIZE);
    spi_frame_seal(reply,sizeof(response_length)+response_length);
    peer_cached_size=SPI_STREAM_FRAME_SIZE;
  }
  if(stream_reply && action==SPI_TRANSPORT_EXECUTE) {
    produce_stream(peer_response+SPI_TRANSPORT_HEADER_SIZE);
    peer_cached_size=SPI_STREAM_FRAME_SIZE;
    if(wrong_stream_id){reply->op=0;spi_frame_seal(reply,(uint16_t)(2+stream_bytes));}
  }
  spi_transport_seal(peer_response,(uint16_t)peer_cached_size,SPI_TRANSPORT_RESPONSE,peer_master,peer_boot,peer_seq);
  pending=true;
  return ESP_OK;
}
static void command(uint8_t *frame) {
  memset(frame,0,SPI_FRAME_SIZE);
  spi_header_t *h=(spi_header_t *)frame;
  h->sync=SPI_SYNC_BYTE;h->type=SPI_TYPE_CMD;h->category=0;h->op=1;
  spi_frame_seal(h,0);
}
static void transition_cases(void) {
  const spi_id_t ids[]={SPI_ID_HOST_WEB_TX,SPI_ID_SYSTEM_PING,SPI_ID_SYSTEM_STREAM,SPI_ID_IR_REMOTE};
  uint8_t frame[SPI_FRAME_SIZE],dummy[SPI_STREAM_FRAME_SIZE],reply[SPI_STREAM_FRAME_SIZE];
  for(size_t i=0;i<sizeof(ids)/sizeof(ids[0]);i++) {
    assert(!pending);stream_reply=false;stream_bytes=0;
    // Prime a known response n, then delay only its TX-to-next-RX promotion.
    command(frame);spi_header_t *header=(spi_header_t *)frame;
    header->op=SPI_CMD_OP(SPI_ID_SYSTEM_STATUS);spi_frame_seal(header,0);
    assert(transport_send(frame,clock_us+100000)==ESP_OK);
    next_tx_rx_gap_us=MODEL_TX_RX_GAP_US;
    assert(recv_frame(dummy,reply,SPI_FRAME_SIZE,SPI_ID_SYSTEM_STATUS,true,clock_us+100000)==ESP_OK);
    uint32_t previous=peer_seq;
    unsigned before=executions,pops=stream_pops,lost=lost_gap_requests,rejected=future_fetch_drops;
    header->category=SPI_CMD_CAT(ids[i]);header->op=SPI_CMD_OP(ids[i]);spi_frame_seal(header,0);
    stream_reply=ids[i]==SPI_ID_SYSTEM_STREAM;stream_bytes=stream_reply?12:0;
    int64_t started=clock_us,deadline=started+(ids[i]==SPI_ID_IR_REMOTE?250000:100000);
    assert(transport_send(frame,deadline)==ESP_OK);
    assert(s_transaction==previous+1 && peer_seq==previous && lost_gap_requests==lost+1);
    bool retryable=ids[i]!=SPI_ID_IR_REMOTE;
    assert(s_can_retry_request==retryable);
    uint32_t sequence=s_transaction;
    int result=recv_frame(dummy,reply,stream_reply?SPI_STREAM_FRAME_SIZE:SPI_FRAME_SIZE,ids[i],true,deadline);
    assert(future_fetch_drops>rejected && s_transaction==sequence);
    if(retryable){
      assert(result==ESP_OK && executions==before+1 && peer_seq==sequence);
      assert(clock_us<deadline && clock_us-started>=SPI_CACHED_REQUEST_RETRY_US);
      assert(stream_pops==pops+(stream_reply?1:0));
    }else{
      assert(result==ESP_ERR_TIMEOUT && executions==before && peer_seq==previous);
      assert(stream_pops==pops && clock_us>=deadline && clock_us<deadline+3000);
    }
    stream_reply=false;stream_bytes=0;
  }
  puts("PASS: modeled delayed TX-to-RX promotion drops next REQUEST; protected retry including STREAM recovers once; IR retains bounded timeout without effects");
}
static void delayed_admission_cases(void) {
  const unsigned gaps[]={85000,150000};
  uint8_t frame[SPI_FRAME_SIZE],dummy[SPI_FRAME_SIZE],reply[SPI_FRAME_SIZE];
  for(size_t i=0;i<sizeof(gaps)/sizeof(gaps[0]);i++) {
    assert(!pending);
    command(frame);
    assert(transport_send(frame,clock_us+100000)==ESP_OK);
    next_tx_rx_gap_us=gaps[i];
    assert(recv_frame(dummy,reply,sizeof(reply),SPI_ID_SYSTEM_PING,true,clock_us+100000)==ESP_OK);
    spi_header_t *header=(spi_header_t *)frame;
    header->category=SPI_CMD_CAT(SPI_ID_HOST_WEB_RX);
    header->op=SPI_CMD_OP(SPI_ID_HOST_WEB_RX);spi_frame_seal(header,0);
    unsigned before=executions;
    int64_t started=clock_us,deadline=started+120000;
    assert(transport_send(frame,deadline)==ESP_OK);
    uint32_t sequence=s_transaction;
    int result=recv_frame(dummy,reply,sizeof(reply),SPI_ID_HOST_WEB_RX,true,deadline);
    assert(s_transaction==sequence);
    if(i==0) {
      assert(result==ESP_OK && executions==before+1);
      assert(clock_us-started>=gaps[i] && clock_us<deadline);
    }else {
      assert(result==ESP_ERR_TIMEOUT && executions==before);
      assert(clock_us>=deadline && clock_us<deadline+3000);
    }
    rx_ready_at=0;
  }
  puts("PASS: delayed request admission recovers once after 85 ms; unavailable peer keeps original deadline");
}
static void diagnostic_cases(void) {
  uint8_t packet[SPI_TRANSPORT_STREAM_SIZE]={0}, cache[SPI_TRANSPORT_FRAME_SIZE]={0};
  spi_transport_header_t h;
  const uint64_t master=11,slave=12;
  const uint32_t sequence=10;
  assert(transport_classify(packet,sizeof(cache),master,slave,sequence,cache,0,&h)==SPI_TRANSPORT_DROP);
  assert(s_drop_reason==SPI_DROP_ENVELOPE);
  assert(!transport_can_classify(packet,sizeof(packet),false));
  assert(transport_can_classify(packet,sizeof(cache),false));
  spi_transport_seal(packet,SPI_FRAME_SIZE,SPI_TRANSPORT_REQUEST,master,slave,sequence);
  assert(!transport_can_classify(packet,sizeof(packet),false));
  assert(transport_can_classify(packet,sizeof(packet),true));
  spi_transport_seal(packet,SPI_FRAME_SIZE,SPI_TRANSPORT_FETCH,master,slave,sequence);
  assert(transport_can_classify(packet,sizeof(packet),false));
  assert(transport_classify(packet,sizeof(packet),master,slave,sequence,cache,sizeof(cache),&h)==SPI_TRANSPORT_DROP);
  assert(s_drop_reason==SPI_DROP_LONG_FETCH);
  assert(transport_classify(packet,sizeof(cache),master,slave,sequence,cache,0,&h)==SPI_TRANSPORT_DROP);
  assert(s_drop_reason==SPI_DROP_FETCH_EMPTY);
  assert(transport_classify(packet,sizeof(cache),master,slave,sequence,cache,sizeof(cache),&h)==SPI_TRANSPORT_CACHED);
  assert(s_drop_reason==SPI_DROP_NONE);
  spi_transport_seal(packet,SPI_FRAME_SIZE,SPI_TRANSPORT_FETCH,master,slave,sequence-1);
  assert(transport_classify(packet,sizeof(cache),master,slave,sequence,cache,sizeof(cache),&h)==SPI_TRANSPORT_DROP);
  assert(s_drop_reason==SPI_DROP_SEQUENCE);
  assert(s_sequence_drop_reason==SPI_SEQUENCE_DROP_FETCH_BEHIND);
  spi_transport_seal(packet,SPI_FRAME_SIZE,SPI_TRANSPORT_FETCH,master,slave,sequence+1);
  assert(transport_classify(packet,sizeof(cache),master,slave,sequence,cache,sizeof(cache),&h)==SPI_TRANSPORT_DROP);
  assert(s_sequence_drop_reason==SPI_SEQUENCE_DROP_FETCH_AHEAD);
  spi_transport_seal(packet,SPI_FRAME_SIZE,SPI_TRANSPORT_REQUEST,master,slave,sequence-1);
  assert(transport_classify(packet,sizeof(cache),master,slave,sequence,cache,sizeof(cache),&h)==SPI_TRANSPORT_DROP);
  assert(s_sequence_drop_reason==SPI_SEQUENCE_DROP_REQUEST_BEHIND);
  spi_transport_seal(packet,SPI_FRAME_SIZE,SPI_TRANSPORT_REQUEST,master,slave,sequence);
  assert(transport_classify(packet,sizeof(cache),master,slave,sequence,cache,sizeof(cache),&h)==SPI_TRANSPORT_DROP);
  assert(s_sequence_drop_reason==SPI_SEQUENCE_DROP_REQUEST_SAME);
  memcpy(cache,packet,sizeof(cache));
  assert(transport_classify(packet,sizeof(cache),master,slave,sequence,cache,sizeof(cache),&h)==SPI_TRANSPORT_CACHED);
  assert(s_sequence_drop_reason==SPI_SEQUENCE_DROP_NONE);
  spi_transport_seal(packet,SPI_FRAME_SIZE,SPI_TRANSPORT_RESPONSE,master,slave,sequence+1);
  assert(transport_classify(packet,sizeof(cache),master,slave,sequence,cache,sizeof(cache),&h)==SPI_TRANSPORT_DROP);
  assert(s_sequence_drop_reason==SPI_SEQUENCE_DROP_OTHER);
  spi_transport_seal(packet,SPI_FRAME_SIZE,SPI_TRANSPORT_FETCH,master,slave+1,sequence);
  assert(transport_classify(packet,sizeof(cache),master,slave,sequence,cache,sizeof(cache),&h)==SPI_TRANSPORT_DROP);
  assert(s_drop_reason==SPI_DROP_SESSION);
  assert(s_sequence_drop_reason==SPI_SEQUENCE_DROP_NONE);
  spi_transport_seal(packet,SPI_FRAME_SIZE,SPI_TRANSPORT_REQUEST,master,slave,sequence+1);
  assert(transport_classify(packet,sizeof(packet),master,slave,sequence,cache,sizeof(cache),&h)==SPI_TRANSPORT_DROP);
  assert(s_drop_reason==SPI_DROP_LENGTH);
  spi_transport_seal(packet,SPI_STREAM_FRAME_SIZE,SPI_TRANSPORT_REQUEST,master,slave,sequence+1);
  assert(transport_classify(packet,sizeof(packet),master,slave,sequence,cache,sizeof(cache),&h)==SPI_TRANSPORT_DROP);
  assert(s_drop_reason==SPI_DROP_INNER);
  spi_transport_seal(packet,SPI_FRAME_SIZE,SPI_TRANSPORT_RESPONSE,master,slave,sequence);
  assert(transport_classify(packet,sizeof(cache),master,slave,sequence,cache,sizeof(cache),&h)==SPI_TRANSPORT_DROP);
  assert(s_drop_reason==SPI_DROP_KIND);

  s_master_session=master;s_slave_session=slave;s_transaction=sequence;
  memset(&s_wire_diag,0,sizeof(s_wire_diag));
  memset(packet,0,sizeof(packet));record_wire_reply(packet,sizeof(packet),&h,false,SPI_FRAME_SIZE);
  memset(packet,0xff,sizeof(packet));record_wire_reply(packet,sizeof(packet),&h,false,SPI_FRAME_SIZE);
  packet[0]=0;record_wire_reply(packet,sizeof(packet),&h,false,SPI_FRAME_SIZE);
  h=(spi_transport_header_t){.kind=SPI_TRANSPORT_RESPONSE,.master_session=master,.slave_session=slave,.sequence=sequence,.frame_size=SPI_FRAME_SIZE};
  record_wire_reply(packet,sizeof(packet),&h,true,SPI_FRAME_SIZE);
  h.sequence--;record_wire_reply(packet,sizeof(packet),&h,true,SPI_FRAME_SIZE);h.sequence++;
  h.slave_session++;record_wire_reply(packet,sizeof(packet),&h,true,SPI_FRAME_SIZE);h.slave_session--;
  h.kind=SPI_TRANSPORT_FETCH;record_wire_reply(packet,sizeof(packet),&h,true,SPI_FRAME_SIZE);h.kind=SPI_TRANSPORT_RESPONSE;
  h.frame_size=SPI_STREAM_FRAME_SIZE;record_wire_reply(packet,sizeof(packet),&h,true,SPI_FRAME_SIZE);
  assert(s_wire_diag.raw_zero==1 && s_wire_diag.raw_ones==1 && s_wire_diag.invalid_envelope==1);
  assert(s_wire_diag.accepted==1 && s_wire_diag.other_sequence==1 && s_wire_diag.other_session==1);
  assert(s_wire_diag.other_kind==1 && s_wire_diag.oversized==1);
  s_wire_diag.oversized=UINT32_MAX;record_wire_reply(packet,sizeof(packet),&h,true,SPI_FRAME_SIZE);
  assert(s_wire_diag.oversized==UINT32_MAX);
  s_master_session=s_slave_session=s_transaction=0;
}
int main(void) {
  diagnostic_cases();
  _Static_assert(sizeof(spi_transport_header_t)==SPI_TRANSPORT_HEADER_SIZE,"envelope size");
  _Static_assert(!(SPI_TRANSPORT_FRAME_SIZE%4),"DMA command alignment");
  _Static_assert(!(SPI_TRANSPORT_STREAM_SIZE%4),"DMA stream alignment");
  uint8_t frame[SPI_FRAME_SIZE], reply[SPI_FRAME_SIZE], saved[SPI_TRANSPORT_FRAME_SIZE];
  command(frame);
  assert(transport_send(frame,clock_us+100000)==ESP_OK);
  assert(executions==1 && syncs==1);
  memcpy(saved,peer_cache,sizeof(saved));
  assert(transport_read(reply,sizeof(reply))==ESP_OK && reply[0]==SPI_SYNC_BYTE);
  // Exact duplicate returns the cache without dispatching twice.
  spi_bridge_phy_transmit(saved,NULL,sizeof(saved));
  transport_read(reply,sizeof(reply));assert(reply[0]==SPI_SYNC_BYTE && executions==1);
  // A late response to the same command cannot satisfy a new transaction.
  spi_bridge_phy_transmit(saved,NULL,sizeof(saved));
  assert(transport_send(frame,clock_us+100000)==ESP_OK);
  assert(transport_read(reply,sizeof(reply))==ESP_OK && reply[0]==0 && executions==1);
  // Timeout recovery is a HELLO, never a replay of that command.
  s_transport_ready=false;
  assert(transport_send(frame,clock_us+100000)==ESP_OK);
  assert(executions==2 && syncs==2);transport_read(reply,sizeof(reply));
  // Reusing a sequence with changed request bytes is rejected.
  spi_transport_header_t h;memcpy(saved,peer_cache,sizeof(saved));
  assert(spi_transport_valid(saved,sizeof(saved),&h));
  saved[SPI_TRANSPORT_HEADER_SIZE+3]^=1;
  spi_transport_seal(saved,SPI_FRAME_SIZE,SPI_TRANSPORT_REQUEST,h.master_session,h.slave_session,h.sequence);
  assert(transport_classify(saved,sizeof(saved),peer_master,peer_boot,peer_seq,peer_cache,peer_cached_size,&h)==SPI_TRANSPORT_DROP);
  // Restarting the C5 rejects the old session before any side effects.
  peer_boot++;peer_master=0;peer_seq=0;peer_cached_size=0;pending=false;
  assert(transport_send(frame,clock_us+100000)==ESP_OK);transport_read(reply,sizeof(reply));
  assert(!reply[0] && executions==2);
  s_transport_ready=false;assert(transport_send(frame,clock_us+100000)==ESP_OK);
  transport_read(reply,sizeof(reply));assert(reply[0]==SPI_SYNC_BYTE && executions==3);
  // P4 restart and sequence exhaustion both negotiate new sessions.
  uint64_t old=s_master_session;s_master_session=0;s_transport_ready=false;
  assert(transport_send(frame,clock_us+100000)==ESP_OK && s_master_session!=old);
  transport_read(reply,sizeof(reply));old=s_master_session;s_transaction=UINT32_MAX;
  assert(transport_send(frame,clock_us+100000)==ESP_OK && s_master_session!=old);
  transport_read(reply,sizeof(reply));
  // Recovery notification pauses the master without extending a caller deadline.
  assert(transport_send(frame,clock_us+100000)==ESP_OK);
  recover_reply=true;
  assert(transport_read(reply,sizeof(reply))==ESP_ERR_INVALID_STATE && !s_transport_ready);
  int64_t quiet_start=clock_us;
  assert(transport_send(frame,clock_us+10000)==ESP_ERR_TIMEOUT);
  assert(clock_us==quiet_start);
  assert(transport_send(frame,clock_us+100000)==ESP_OK);
  assert(clock_us>=quiet_start+SPI_TRANSPORT_RECOVERY_PAUSE_MS*1000);
  transport_read(reply,sizeof(reply));
  // Execute the actual C5 stream encoder and P4 receive loop, including empty batches.
  uint8_t stream_rx[SPI_STREAM_FRAME_SIZE], stream_tx[SPI_STREAM_FRAME_SIZE];
  spi_header_t *cmd_header=(spi_header_t *)frame;
  cmd_header->category=SPI_CMD_CAT(SPI_ID_SYSTEM_STREAM);cmd_header->op=SPI_CMD_OP(SPI_ID_SYSTEM_STREAM);
  spi_frame_seal(cmd_header,0);stream_reply=true;
  for(unsigned batch=0;batch<2;batch++) {
    stream_bytes=batch?12:0;
    assert(transport_send(frame,clock_us+100000)==ESP_OK);
    assert(recv_frame(stream_tx,stream_rx,sizeof(stream_rx),SPI_ID_SYSTEM_STREAM,true,clock_us+100000)==ESP_OK);
    assert(spi_header_cmd((spi_header_t *)stream_rx)==SPI_ID_SYSTEM_STREAM);
    assert(stream_rx[sizeof(spi_header_t)]==stream_bytes);
  }
  // A damaged stream response must be fetched from cache without consuming another batch.
  corrupt_reply=true;unsigned pops=stream_pops, before_executions=executions, fetches=cache_fetches;
  assert(transport_send(frame,clock_us+100000)==ESP_OK);
  assert(recv_frame(stream_tx,stream_rx,sizeof(stream_rx),SPI_ID_SYSTEM_STREAM,true,clock_us+100000)==ESP_OK);
  assert(stream_pops==pops+1 && executions==before_executions+1 && cache_fetches>fetches);
  // A delayed TX can be consumed by the short FETCH. Its cache must still recover.
  for(unsigned batch=0;batch<2;batch++) {
    stream_bytes=batch?12:0;
    pops=stream_pops;before_executions=executions;fetches=cache_fetches;
    unsigned truncated=short_stream_reads;
    assert(transport_send(frame,clock_us+100000)==ESP_OK);
    blank_reads=1;
    assert(recv_frame(stream_tx,stream_rx,sizeof(stream_rx),SPI_ID_SYSTEM_STREAM,true,clock_us+100000)==ESP_OK);
    assert(executions==before_executions+1 && stream_pops==pops+(batch?1:0));
    assert(short_stream_reads==truncated+1 && cache_fetches>fetches);
    assert(stream_rx[sizeof(spi_header_t)]==stream_bytes);
  }
  // Duplicate wire requests must retain the same batch with automatic recovery enabled.
  // A short duplicate can clock away a pending long response; cache must recover it.
  for(unsigned lost=0;lost<2;lost++) {
    uint8_t exact[SPI_TRANSPORT_FRAME_SIZE];
    stream_bytes=12;drop_request=lost!=0;
    pops=stream_pops;before_executions=executions;
    assert(transport_send(frame,clock_us+100000)==ESP_OK);
    assert(s_can_retry_request);
    memcpy(exact,s_wire_tx,sizeof(exact));uint32_t original_sequence=s_transaction;
    assert(spi_bridge_phy_transmit(exact,NULL,sizeof(exact))==ESP_OK);
    assert(spi_bridge_phy_transmit(exact,NULL,sizeof(exact))==ESP_OK);
    assert(recv_frame(stream_tx,stream_rx,sizeof(stream_rx),SPI_ID_SYSTEM_STREAM,true,clock_us+100000)==ESP_OK);
    assert(executions==before_executions+1 && stream_pops==pops+1);
    assert(s_transaction==original_sequence && stream_rx[sizeof(spi_header_t)]==12);
    // Expired cache cannot redispatch an admitted request; nor can a new session.
    spi_transport_header_t rejected;
    assert(transport_classify(exact,sizeof(exact),peer_master,peer_boot,peer_seq,peer_cache,0,&rejected)==SPI_TRANSPORT_DROP);
    assert(transport_classify(exact,sizeof(exact),peer_master,peer_boot,peer_seq+1,peer_cache,0,&rejected)==SPI_TRANSPORT_DROP);
    assert(transport_classify(exact,sizeof(exact),0,peer_boot+1,0,NULL,0,&rejected)==SPI_TRANSPORT_DROP);
    // An expired receive budget issues neither FETCH nor an automatic retry.
    unsigned before_sent=commands_sent;int64_t before_clock=clock_us;
    assert(recv_frame(stream_tx,stream_rx,sizeof(stream_rx),SPI_ID_SYSTEM_STREAM,true,clock_us)==ESP_ERR_TIMEOUT);
    assert(commands_sent==before_sent && executions==before_executions+1);
    assert(clock_us==before_clock+SPI_POLL_PREWAIT_US);
  }
  // Exercise automatic recovery of the real long stream, including an unread reply.
  for(unsigned fault=0;fault<3;fault++) {
    stream_bytes=12;
    drop_request=fault==0;
    pops=stream_pops;before_executions=executions;
    assert(transport_send(frame,clock_us+100000)==ESP_OK);
    uint32_t original_sequence=s_transaction;
    unsigned admitted=executions;
    if(fault==1)blank_reads=60;
    if(fault==2) {
      pending=false;peer_boot++;peer_master=0;peer_seq=0;peer_cached_size=0;
    }
    int64_t deadline=clock_us+100000;
    int result=recv_frame(stream_tx,stream_rx,sizeof(stream_rx),SPI_ID_SYSTEM_STREAM,true,deadline);
    assert(s_transaction==original_sequence);
    if(fault==2) {
      assert(result==ESP_ERR_TIMEOUT && executions==admitted);
      assert(clock_us>=deadline && clock_us<deadline+3000);
    }else {
      assert(result==ESP_OK && executions==before_executions+1);
      assert(stream_pops==pops+1 && clock_us<deadline);
      assert(stream_rx[sizeof(spi_header_t)]==12);
    }
  }
  // Preserve strict command matching: reproduce the previous zero-ID regression.
  wrong_stream_id=true;
  assert(transport_send(frame,clock_us+100000)==ESP_OK);
  assert(recv_frame(stream_tx,stream_rx,sizeof(stream_rx),SPI_ID_SYSTEM_STREAM,true,clock_us+100000)==ESP_ERR_TIMEOUT);
  assert(last_wrong_id>0);
  wrong_stream_id=false;stream_reply=false;stream_bytes=0;command(frame);
  assert(transport_send(frame,clock_us+100000)==ESP_OK);transport_read(reply,sizeof(reply));
  // Corrupt and truncated packets cannot pass CRC/bounds validation.
  memcpy(saved,peer_cache,sizeof(saved));
  for(size_t i=0;i<sizeof(saved);i++) {
    saved[i]^=1;assert(!spi_transport_valid(saved,sizeof(saved),&h));saved[i]^=1;
  }
  for(size_t i=0;i<sizeof(saved);i++)assert(!spi_transport_valid(saved,i,&h));
  corrupt_reply=true;assert(transport_send(frame,clock_us+100000)==ESP_OK);
  unsigned once=executions;
  uint32_t invalid_before=s_wire_diag.invalid_envelope;
  transport_read(reply,sizeof(reply));assert(!reply[0]);
  assert(s_wire_diag.invalid_envelope==invalid_before+1);
  transport_read(reply,sizeof(reply));assert(!reply[0]);
  transport_read(reply,sizeof(reply));assert(reply[0]==SPI_SYNC_BYTE && executions==once);
  // A CRC-valid reply for the previous transaction is rejected during RX.
  stale_reply=true;assert(transport_send(frame,clock_us+100000)==ESP_OK);once=executions;
  uint32_t stale_before=s_wire_diag.other_sequence;
  transport_read(reply,sizeof(reply));assert(!reply[0]);
  assert(s_wire_diag.other_sequence==stale_before+1);
  transport_read(reply,sizeof(reply));assert(!reply[0]);
  transport_read(reply,sizeof(reply));assert(reply[0]==SPI_SYNC_BYTE && executions==once);
  // Losing command delivery does not turn FETCH into a command retry.
  drop_request=true;assert(transport_send(frame,clock_us+100000)==ESP_OK);once=executions;
  for(unsigned i=0;i<5;i++){transport_read(reply,sizeof(reply));assert(!reply[0]);}
  assert(executions==once);s_transport_ready=false;
  assert(transport_send(frame,clock_us+100000)==ESP_OK);transport_read(reply,sizeof(reply));
  assert(executions==once+1);
  // An older HELLO cannot rewind this master's duplicate protection.
  memcpy(saved,peer_cache,sizeof(saved));
  spi_transport_seal(saved,SPI_FRAME_SIZE,SPI_TRANSPORT_HELLO,peer_master,0,peer_seq-1);
  assert(transport_classify(saved,sizeof(saved),peer_master,peer_boot,peer_seq,peer_cache,peer_cached_size,&h)==SPI_TRANSPORT_DROP);
  // A sync can drain a pending response, including a truncated stream frame.
  peer_cached_size=SPI_STREAM_FRAME_SIZE;pending=true;s_transport_ready=false;
  assert(transport_send(frame,clock_us+100000)==ESP_OK);transport_read(reply,sizeof(reply));
  // A sleeping peer can ignore clocks until its ISR and task restore SPI.
  // The next mutating command must wait for a HELLO response, exactly once.
  uint8_t power[SPI_FRAME_SIZE]={0};
  spi_header_t *power_header=(spi_header_t *)power;
  *power_header=(spi_header_t){.sync=SPI_SYNC_BYTE,.type=SPI_TYPE_CMD,
      .category=SPI_CMD_CAT(SPI_ID_SYSTEM_POWER_STATE),.op=SPI_CMD_OP(SPI_ID_SYSTEM_POWER_STATE),
      .length=SPI_POWER_REQUEST_SIZE};
  power[sizeof(*power_header)]=SPI_POWER_SLEEP;
  power[sizeof(*power_header)+1]=SPI_POWER_REVISION;
  spi_frame_seal(power_header,SPI_POWER_REQUEST_SIZE);
  assert(transport_send(power,clock_us+100000)==ESP_OK);
  transport_read(reply,sizeof(reply));assert(s_peer_may_sleep);
  unsigned awake_commands=commands_sent, awake_syncs=syncs;
  wake_clocks=7;
  assert(transport_send(frame,clock_us+100000)==ESP_OK);
  assert(commands_sent==awake_commands+1 && syncs>awake_syncs && !s_peer_may_sleep);
  transport_read(reply,sizeof(reply));
  assert(transport_send(power,clock_us+100000)==ESP_OK);
  transport_read(reply,sizeof(reply));assert(s_peer_may_sleep);
  suppress_peer=true;s_transport_ready=false;unsigned before=commands_sent;
  int64_t deadline=clock_us+10000;
  assert(transport_send(frame,deadline)==ESP_ERR_TIMEOUT);
  assert(clock_us<deadline+3000 && commands_sent==before);
  assert(transport_send(frame,clock_us)==ESP_ERR_TIMEOUT);
  // Lost requests, delayed responses and peer reboot for every protected command.
  const spi_id_t retry_commands[] = {SPI_ID_ETHERNET_START, SPI_ID_ETHERNET_STOP,
    SPI_ID_ETHERNET_STATUS, SPI_ID_ETHERNET_RX, SPI_ID_ETHERNET_TX,
    SPI_ID_BOARD_NEGOTIATE, SPI_ID_BOARD_STATE, SPI_ID_BOARD_SET,
    SPI_ID_HOST_TX, SPI_ID_HOST_STATUS, SPI_ID_HOST_WEB_STATUS,
    SPI_ID_HOST_WEB_TX, SPI_ID_HOST_WEB_RX, SPI_ID_SYSTEM_STATUS, SPI_ID_SYSTEM_PING,
    SPI_ID_WIFI_SCAN_STATUS, SPI_ID_WIFI_APP_EVIL_TWIN,
    SPI_ID_WIFI_EVIL_TWIN_TEMPLATE, SPI_ID_WIFI_EVIL_TWIN_GET_SUBMISSION_COUNT,
    SPI_ID_WIFI_EVIL_TWIN_GET_SUBMISSION, SPI_ID_WIFI_EVIL_TWIN_RESET_SUBMISSIONS,
    SPI_ID_WIFI_GET_AP_CLIENT_COUNT,
    SPI_ID_WIFI_GET_AP_CLIENTS,
    SPI_ID_WIFI_EVIL_TWIN_TMPL_BEGIN, SPI_ID_WIFI_EVIL_TWIN_TMPL_CHUNK,
    SPI_ID_WIFI_EVIL_TWIN_TMPL_CLEAR};
  for (size_t i=0;i<sizeof(retry_commands)/sizeof(retry_commands[0]);++i) {
    spi_id_t id=retry_commands[i];
    suppress_peer=false;s_transport_ready=false;s_peer_may_sleep=false;
    command(frame);
    spi_header_t *eth=(spi_header_t*)frame;
    eth->category=SPI_CMD_CAT(id);eth->op=SPI_CMD_OP(id);
    spi_frame_seal(eth,0);
    drop_request=true;once=executions;
    assert(transport_send(frame,clock_us+100000)==ESP_OK);
    uint32_t retry_sequence=s_transaction;
    uint8_t dummy[SPI_FRAME_SIZE];
    assert(recv_frame(dummy,reply,sizeof(reply),id,true,clock_us+100000)==ESP_OK);
    assert(executions==once+1 && s_transaction==retry_sequence);
    assert(transport_send(frame,clock_us+100000)==ESP_OK);once=executions;
    blank_reads=20;
    assert(recv_frame(dummy,reply,sizeof(reply),id,true,clock_us+100000)==ESP_OK);
    assert(executions==once);
    // An admitted transaction cannot execute again if its response cache is lost.
    spi_transport_header_t expired_request;
    assert(transport_classify(s_cached_request, s_cached_request_size, peer_master,
        peer_boot, peer_seq, peer_cache, 0, &expired_request)==SPI_TRANSPORT_DROP);
    // A newer transaction also retires this request even with the same sessions.
    assert(transport_classify(s_cached_request, s_cached_request_size, peer_master,
        peer_boot, peer_seq+1, peer_cache, 0, &expired_request)==SPI_TRANSPORT_DROP);
    // No retry may execute in a different peer session.
    assert(transport_send(frame,clock_us+100000)==ESP_OK);once=executions;
    pending=false;peer_boot++;peer_master=0;peer_seq=0;peer_cached_size=0;
    deadline=clock_us+100000;
    assert(recv_frame(dummy,reply,sizeof(reply),id,true,deadline)==ESP_ERR_TIMEOUT);
    assert(executions==once && clock_us<deadline+3000);
  }
  // Sustained mixed data/control traffic with deterministic delivery/response faults.
  suppress_peer=false;s_transport_ready=false;s_peer_may_sleep=false;
  for (unsigned i=0;i<5000;i++) {
    spi_id_t id=retry_commands[i%(sizeof(retry_commands)/sizeof(retry_commands[0]))];
    command(frame);
    spi_header_t *h=(spi_header_t*)frame;
    h->category=SPI_CMD_CAT(id);h->op=SPI_CMD_OP(id);spi_frame_seal(h,0);
    drop_request=(i%31)==0;corrupt_reply=(i%17)==0;
    once=executions;
    int64_t started=clock_us;
    assert(transport_send(frame,started+250000)==ESP_OK);
    if(i%103==0)blank_reads=20;
    uint8_t dummy[SPI_FRAME_SIZE];
    assert(recv_frame(dummy,reply,sizeof(reply),id,true,started+250000)==ESP_OK);
    assert(executions==once+1 && clock_us<started+250000);
  }
  // Whole Ethernet packets share cache/deadline semantics with normal commands.
  uint8_t packet[SPI_STREAM_FRAME_SIZE], packet_reply[SPI_STREAM_FRAME_SIZE];
  uint8_t bulk_saved[SPI_TRANSPORT_STREAM_SIZE];
  const uint16_t sizes[]={0,14,64,SPI_ETHERNET_MTU};
  for(unsigned i=0;i<1000;i++) {
    memset(packet,0,sizeof(packet));
    spi_header_t *ph=(spi_header_t*)packet;
    *ph=(spi_header_t){.sync=SPI_SYNC_BYTE,.type=SPI_TYPE_CMD,
       .category=SPI_CAT_ETHERNET,.op=SPI_CMD_OP(SPI_ID_ETHERNET_EXCHANGE)};
    uint16_t length=SPI_ETHERNET_REQUEST_META_SIZE+sizes[i%4];
    uint32_t token=0x12345678;
    memcpy(packet+sizeof(*ph),&length,sizeof(length));
    memcpy(packet+sizeof(*ph)+sizeof(length),&token,sizeof(token));
    for(unsigned j=0;j<sizes[i%4];j++)packet[sizeof(*ph)+sizeof(length)+sizeof(token)+j]=(uint8_t)(i+j);
    spi_frame_seal(ph,sizeof(length)+length);
    once=executions;drop_request=i%31==0;corrupt_reply=i%17==0;
    deadline=clock_us+250000;
    assert(transport_send_frame(packet,sizeof(packet),deadline)==ESP_OK);
    if(i%103==0)blank_reads=20;
    assert(recv_frame(stream_tx,packet_reply,sizeof(packet_reply),SPI_ID_ETHERNET_EXCHANGE,true,deadline)==ESP_OK);
    assert(executions==once+1 && clock_us<deadline);
    assert(!memcmp(packet_reply+sizeof(*ph)+2,&(uint32_t){0x12345678},4));
    for(unsigned j=0;j<sizes[i%4];j++)
      assert(packet_reply[sizeof(*ph)+2+SPI_ETHERNET_REPLY_META_SIZE+j]==(uint8_t)(i+j));
    memcpy(bulk_saved,peer_cache,sizeof(bulk_saved));
    assert(transport_classify(bulk_saved,sizeof(bulk_saved),peer_master,peer_boot,peer_seq,
      peer_cache,peer_cached_size,&h)==SPI_TRANSPORT_CACHED);
    assert(transport_classify(bulk_saved,SPI_TRANSPORT_FRAME_SIZE,peer_master,peer_boot,peer_seq,
      peer_cache,peer_cached_size,&h)==SPI_TRANSPORT_DROP);
    // Corrupted inner bounds stay invalid even after the envelope is resealed.
    bulk_saved[SPI_TRANSPORT_HEADER_SIZE+sizeof(*ph)]=0xff;
    bulk_saved[SPI_TRANSPORT_HEADER_SIZE+sizeof(*ph)+1]=0xff;
    spi_transport_seal(bulk_saved,SPI_STREAM_FRAME_SIZE,SPI_TRANSPORT_REQUEST,
                       peer_master,peer_boot,peer_seq+1);
    assert(transport_classify(bulk_saved,sizeof(bulk_saved),peer_master,peer_boot,peer_seq,
      peer_cache,peer_cached_size,&h)==SPI_TRANSPORT_DROP);
    if(i%29==0) {
      assert(transport_send_frame(packet,sizeof(packet),clock_us+100000)==ESP_OK);
      once=executions;pending=false;peer_boot++;peer_master=0;peer_seq=0;peer_cached_size=0;
      deadline=clock_us+100000;
      assert(recv_frame(stream_tx,packet_reply,sizeof(packet_reply),SPI_ID_ETHERNET_EXCHANGE,true,deadline)==ESP_ERR_TIMEOUT);
      assert(executions==once && clock_us<deadline+3000);s_transport_ready=false;
    }
    // Alternate a short control request after each long transaction.
    command(frame);assert(transport_send(frame,clock_us+100000)==ESP_OK);
    assert(recv_frame(stream_tx,reply,sizeof(reply),SPI_ID_SYSTEM_PING,true,clock_us+100000)==ESP_OK);
    // Companion records must survive switching between bulk Ethernet and stream replies.
    spi_header_t *sh=(spi_header_t *)frame;
    sh->op=SPI_CMD_OP(SPI_ID_SYSTEM_STREAM);spi_frame_seal(sh,0);
    stream_reply=true;stream_bytes=i%2?SPI_MESH_CHUNK_PAYLOAD_MAX:0;
    pops=stream_pops;once=executions;corrupt_reply=i%11==0;
    assert(transport_send(frame,clock_us+100000)==ESP_OK);
    if(i%13==0)blank_reads=1;
    assert(recv_frame(stream_tx,stream_rx,sizeof(stream_rx),SPI_ID_SYSTEM_STREAM,true,clock_us+100000)==ESP_OK);
    assert(executions==once+1 && stream_pops==pops+(stream_bytes?1:0));
    uint16_t received_bytes;
    memcpy(&received_bytes,stream_rx+sizeof(*sh),sizeof(received_bytes));
    assert(received_bytes==stream_bytes);
    for(unsigned j=0;j<stream_bytes;j++)assert(stream_rx[sizeof(*sh)+2+j]==0x42);
    stream_reply=false;stream_bytes=0;
  }
  transition_cases();
  delayed_admission_cases();
  puts("PASS: actual SPI codec/master helpers/slave admission; late replies, duplicates, restarts, wrap, CRC, bounds and bounded resync");
  return 0;
}
