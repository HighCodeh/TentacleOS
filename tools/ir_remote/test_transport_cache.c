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

/* Included by the existing real IR/RMT fixture; only wire delivery is simulated. */
/* CLASSIFIER */
static uint8_t command_cache[SPI_TRANSPORT_FRAME_SIZE], tx_wire[SPI_TRANSPORT_FRAME_SIZE];
static uint8_t *last_request=command_cache, *packet_cache;
static size_t cached_size;
static uint64_t master_session=11, slave_session=12;
static uint32_t last_sequence, delivery_sequence;
static unsigned dispatches, cache_hits;
static bool drop_wire;

static spi_transport_action_t deliver_ir(const uint8_t *rx_wire) {
  if(drop_wire){drop_wire=false;return SPI_TRANSPORT_DROP;}
  assert(transport_can_classify(rx_wire,SPI_TRANSPORT_FRAME_SIZE,false));
  spi_transport_header_t request;
  spi_transport_action_t action=transport_classify(rx_wire,SPI_TRANSPORT_FRAME_SIZE,
      master_session,slave_session,last_sequence,last_request,cached_size,&request);
  if(action==SPI_TRANSPORT_CACHED){cache_hits++;return action;}
  if(action!=SPI_TRANSPORT_EXECUTE)return action;
  last_sequence=request.sequence;
  const spi_header_t *header=(const spi_header_t *)(rx_wire+SPI_TRANSPORT_HEADER_SIZE);
  assert(spi_header_cmd(header)==SPI_ID_IR_REMOTE);
  uint8_t resp_payload[SPI_MAX_PAYLOAD],resp_len=0;
  spi_status_t status=ir_remote_dispatch((const uint8_t *)header+sizeof(*header),header->length,resp_payload,&resp_len);
  dispatches++;
  bool tx_ready=false;size_t tx_size=SPI_FRAME_SIZE;
  uint8_t *tx_buf=tx_wire+SPI_TRANSPORT_HEADER_SIZE;
  /* PUBLICATION */
  return action;
}
static void encode_ir_request(uint8_t *packet,spi_ir_request_t request,const uint8_t *chunk) {
  memset(packet,0,SPI_TRANSPORT_FRAME_SIZE);
  spi_header_t *header=(spi_header_t *)(packet+SPI_TRANSPORT_HEADER_SIZE);
  uint8_t length=sizeof(request)+(request.action==SPI_IR_UPLOAD?request.count*SPI_IR_SYMBOL_BYTES:0);
  *header=(spi_header_t){.sync=SPI_SYNC_BYTE,.type=SPI_TYPE_CMD,.category=SPI_CMD_CAT(SPI_ID_IR_REMOTE),.op=SPI_CMD_OP(SPI_ID_IR_REMOTE),.length=length};
  memcpy((uint8_t *)header+sizeof(*header),&request,sizeof(request));
  if(length>sizeof(request))memcpy((uint8_t *)header+sizeof(*header)+sizeof(request),chunk,length-sizeof(request));
  spi_frame_seal(header,length);
  spi_transport_seal(packet,SPI_FRAME_SIZE,SPI_TRANSPORT_REQUEST,master_session,slave_session,++delivery_sequence);
}
static spi_ir_reply_t replay_ir(spi_ir_request_t request,const uint8_t *chunk,uint8_t *out_packet) {
  uint8_t packet[SPI_TRANSPORT_FRAME_SIZE],reply[SPI_TRANSPORT_FRAME_SIZE];
  encode_ir_request(packet,request,chunk);
  // A lost request performs no admission; deliver the same packet afterward.
  unsigned before=dispatches;drop_wire=true;
  assert(deliver_ir(packet)==SPI_TRANSPORT_DROP && dispatches==before);
  assert(deliver_ir(packet)==SPI_TRANSPORT_EXECUTE);
  memcpy(reply,tx_wire,sizeof(reply));
  for(unsigned i=0;i<3;i++)assert(deliver_ir(packet)==SPI_TRANSPORT_CACHED);
  assert(dispatches==before+1 && memcmp(reply,tx_wire,sizeof(reply))==0);
  assert(tx_wire[SPI_TRANSPORT_HEADER_SIZE+sizeof(spi_header_t)]==SPI_STATUS_OK);
  spi_ir_reply_t result;memcpy(&result,tx_wire+SPI_TRANSPORT_HEADER_SIZE+sizeof(spi_header_t)+SPI_RESP_STATUS_SIZE,sizeof(result));
  if(out_packet)memcpy(out_packet,packet,sizeof(packet));
  return result;
}
static void test_transport_cache(void) {
  uint8_t packet[SPI_TRANSPORT_FRAME_SIZE];
  spi_ir_reply_t opened=replay_ir(req(SPI_IR_OPEN,700,0),NULL,NULL);
  spi_ir_request_t begin=req(SPI_IR_BEGIN,opened.epoch,1);begin.count=1;begin.value=38000;
  replay_ir(begin,NULL,NULL);
  uint8_t symbol[]={50,128,50,0};
  spi_ir_request_t upload=req(SPI_IR_UPLOAD,opened.epoch,1);upload.count=1;
  spi_ir_reply_t uploaded=replay_ir(upload,symbol,NULL);assert(uploaded.offset==1);
  unsigned transmitted=s_transmits;
  replay_ir(req(SPI_IR_COMMIT,opened.epoch,1),NULL,packet);
  vTaskDelay(20);assert(s_transmits==transmitted+1);
  assert(deliver_ir(packet)==SPI_TRANSPORT_CACHED);vTaskDelay(20);assert(s_transmits==transmitted+1);
  unsigned before=dispatches;cached_size=0;
  assert(deliver_ir(packet)==SPI_TRANSPORT_DROP && dispatches==before);
  replay_ir(req(SPI_IR_CANCEL,opened.epoch,1),NULL,NULL);vTaskDelay(20);
  assert(deliver_ir(packet)==SPI_TRANSPORT_DROP && s_transmits==transmitted+1);
  spi_ir_request_t capture=req(SPI_IR_CAPTURE,opened.epoch,2);capture.value=100;
  replay_ir(capture,NULL,packet);vTaskDelay(1);assert(s_rx_pending);
  before=dispatches;assert(deliver_ir(packet)==SPI_TRANSPORT_CACHED && dispatches==before);
  assert(s_rx_pending);
  replay_ir(req(SPI_IR_CANCEL,opened.epoch,2),NULL,packet);vTaskDelay(20);assert(!s_rx_pending);
  assert(deliver_ir(packet)==SPI_TRANSPORT_CACHED);vTaskDelay(20);assert(!s_rx_pending);
  // Bridge recovery generates a new slave session; old request cannot revive work.
  slave_session++;master_session=0;last_sequence=0;cached_size=0;ir_remote_disconnect();vTaskDelay(20);
  before=dispatches;assert(deliver_ir(packet)==SPI_TRANSPORT_DROP && dispatches==before);
  master_session=99;assert(deliver_ir(packet)==SPI_TRANSPORT_DROP && dispatches==before);
  assert(cache_hits>=3*7);
  puts("PASS: production C5 classifier/cache publication + IR dispatcher preserve single TX/upload/capture/cancel across duplicate delivery, cache expiry and session changes");
}
