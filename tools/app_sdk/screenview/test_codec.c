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

#include "screenview_codec.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t s_first[SCREENVIEW_MAX_PIXELS], s_second[SCREENVIEW_MAX_PIXELS];
static uint8_t s_payload[SCREENVIEW_TILE_HEADER_BYTES + SCREENVIEW_TILE_PIXELS + 8U];
static uint8_t s_reply[SCREENVIEW_REPLY_BYTES];
static screenview_receiver_t s_state;
static unsigned s_cases;

static uint8_t request(uint8_t operation, size_t length) {
  s_cases++;
  return screenview_receive(&s_state, operation, s_payload, length, s_reply);
}
static void header(uint32_t token) {
  memset(s_payload, 0, sizeof(s_payload));
  screenview_write32(s_payload, token);
}
static void begin(uint32_t id, uint32_t base, uint16_t width, uint16_t height) {
  header(0x12345678U);
  screenview_write32(s_payload + 4, id);
  screenview_write32(s_payload + 8, base);
  screenview_write16(s_payload + 12, width);
  screenview_write16(s_payload + 14, height);
}
static void tile(uint32_t id, uint16_t x, uint16_t y, uint16_t width, uint16_t height) {
  header(42U);
  screenview_write32(s_payload + 4, id);
  screenview_write16(s_payload + 8, x);
  screenview_write16(s_payload + 10, y);
  screenview_write16(s_payload + 12, width);
  screenview_write16(s_payload + 14, height);
}
static void commit(uint32_t id, uint32_t crc) {
  header(13U);
  screenview_write32(s_payload + 4, id);
  screenview_write32(s_payload + 8, crc);
}
int main(void) {
  s_state = (screenview_receiver_t){.committed=s_first,.candidate=s_second};
  assert(screenview_crc32((const uint8_t *)"123456789", 9) == 0xCBF43926U);
  header(5U);
  assert(request(SCREENVIEW_OP_INFO, 4) == SCREENVIEW_OK);
  assert(screenview_read32(s_reply) == 5U && s_reply[4] == 1 && s_reply[7] == 0);
  for (size_t length = 0; length < 4; length++)
    assert(request(SCREENVIEW_OP_INFO, length) == SCREENVIEW_INVALID_ARG);
  assert(request(SCREENVIEW_OP_INFO, 5) == SCREENVIEW_INVALID_ARG);
  header(0);
  assert(request(SCREENVIEW_OP_INFO, 4) == SCREENVIEW_INVALID_ARG);
  begin(1, 0, 160, 96);
  for (size_t length = 0; length <= 17; length++)
    if (length != 16) assert(request(SCREENVIEW_OP_BEGIN, length) == SCREENVIEW_INVALID_ARG);
  assert(request(SCREENVIEW_OP_BEGIN, 16) == SCREENVIEW_OK);
  assert(s_state.assembling_id == 1 && s_state.committed_id == 0);
  for (unsigned index = 0; index < 4; index++) {
    begin(index == 0 ? 0 : 2, index == 1 ? 9 : 0,
          index == 2 ? 159 : 160, index == 3 ? 97 : 96);
    assert(request(SCREENVIEW_OP_BEGIN, 16) == SCREENVIEW_INVALID_ARG);
    assert(s_state.assembling_id == 1);
  }
  tile(1, 0, 0, 32, 16);
  for (unsigned i = 0; i < SCREENVIEW_TILE_PIXELS; i++) s_payload[20 + i] = (uint8_t)i;
  assert(request(SCREENVIEW_OP_TILE, 532) == SCREENVIEW_OK);
  assert(s_state.candidate[0] == 0 && s_state.candidate[31] == 31 && s_state.candidate[160] == 32);
  uint32_t expected = screenview_crc32(s_state.candidate, 160U * 96U);
  for (size_t length = 0; length < 532; length++)
    assert(request(SCREENVIEW_OP_TILE, length) == SCREENVIEW_INVALID_ARG);
  assert(request(SCREENVIEW_OP_TILE, 533) == SCREENVIEW_INVALID_ARG);
  for (unsigned offset = 16; offset < 20; offset++) {
    uint8_t saved = s_payload[offset];
    s_payload[offset] = 2;
    assert(request(SCREENVIEW_OP_TILE, 532) == SCREENVIEW_INVALID_ARG);
    s_payload[offset] = saved;
  }
  assert(screenview_crc32(s_state.candidate, 160U * 96U) == expected);
  const uint16_t bad_bounds[][4] = {{160,0,1,1},{0,96,1,1},{159,0,2,1},{0,95,1,2},
                                    {0,0,33,1},{0,0,1,17},{0,0,0,1},{0,0,1,0},{65535,65535,32,16}};
  for (size_t i = 0; i < sizeof(bad_bounds)/sizeof(bad_bounds[0]); i++) {
    tile(1,bad_bounds[i][0],bad_bounds[i][1],bad_bounds[i][2],bad_bounds[i][3]);
    assert(request(SCREENVIEW_OP_TILE,532) == SCREENVIEW_INVALID_ARG);
  }
  tile(2,0,0,1,1);
  assert(request(SCREENVIEW_OP_TILE,21) == SCREENVIEW_INVALID_ARG);
  commit(1,expected ^ 1U);
  assert(request(SCREENVIEW_OP_COMMIT,12) == SCREENVIEW_INVALID_ARG && s_state.committed_id == 0);
  commit(2,expected);
  assert(request(SCREENVIEW_OP_COMMIT,12) == SCREENVIEW_INVALID_ARG);
  commit(1,expected);
  assert(request(SCREENVIEW_OP_COMMIT,12) == SCREENVIEW_OK);
  assert(s_state.committed_id == 1 && s_state.assembling_id == 0 && s_state.width == 160);
  assert(s_state.committed == s_second && screenview_read32(s_reply+12) == 1);
  begin(1,1,160,96);
  assert(request(SCREENVIEW_OP_BEGIN,16) == SCREENVIEW_INVALID_ARG);
  begin(2,9,160,96);
  assert(request(SCREENVIEW_OP_BEGIN,16) == SCREENVIEW_INVALID_ARG);
  begin(2,1,320,192);
  assert(request(SCREENVIEW_OP_BEGIN,16) == SCREENVIEW_INVALID_ARG);
  begin(2,1,160,96);
  assert(request(SCREENVIEW_OP_BEGIN,16) == SCREENVIEW_OK);
  assert(memcmp(s_state.candidate,s_state.committed,160U*96U)==0);
  tile(2,2,2,4,1);
  s_payload[16]=1;
  s_payload[20]=0x83;
  s_payload[21]=0xEC;
  assert(request(SCREENVIEW_OP_TILE,22) == SCREENVIEW_OK);
  assert(s_state.candidate[322]==0xEC && s_state.candidate[325]==0xEC);
  expected=screenview_crc32(s_state.candidate,160U*96U);
  const uint8_t bad_rle[][4]={{0x84,7,0,0},{0x82,7,0,0},{0x83,0,0,0},{3,1,2,3},
                              {0x83,1,0,0},{255,7,0,0}};
  const size_t lengths[]={2,2,1,4,4,2};
  for(unsigned i=0;i<6;i++) {
    memcpy(s_payload+20,bad_rle[i],lengths[i]);
    assert(request(SCREENVIEW_OP_TILE,20+lengths[i]) == SCREENVIEW_INVALID_ARG);
    assert(screenview_crc32(s_state.candidate,160U*96U)==expected);
  }
  s_payload[20]=3;
  s_payload[21]=1;s_payload[22]=2;s_payload[23]=3;s_payload[24]=4;
  assert(request(SCREENVIEW_OP_TILE,25) == SCREENVIEW_OK);
  assert(s_state.candidate[322]==1 && s_state.candidate[325]==4);
  header(44); screenview_write32(s_payload+4,3);
  assert(request(SCREENVIEW_OP_ABORT,8)==SCREENVIEW_INVALID_ARG);
  screenview_write32(s_payload+4,2);
  assert(request(SCREENVIEW_OP_ABORT,8)==SCREENVIEW_OK && s_state.assembling_id==0);
  begin(3,0,320,192);
  assert(request(SCREENVIEW_OP_BEGIN,16)==SCREENVIEW_OK);
  expected=screenview_crc32(s_state.candidate,SCREENVIEW_MAX_PIXELS);
  commit(3,expected);
  assert(request(SCREENVIEW_OP_COMMIT,12)==SCREENVIEW_OK && s_state.width==320);
  s_state.is_paused=true;
  begin(4,3,320,192);
  assert(request(SCREENVIEW_OP_BEGIN,16)==SCREENVIEW_BUSY);
  header(54);s_state.pan_x=-1000;s_state.pan_y=1000;s_state.zoom_index=2;s_state.revision=7;
  assert(request(SCREENVIEW_OP_INFO,4)==SCREENVIEW_OK && s_reply[5]==1 && s_reply[6]==2);
  assert((int16_t)screenview_read16(s_reply+8)==-1000 && screenview_read32(s_reply+20)==7);
  s_state.is_paused=false;
  uint32_t random=0x5D42U;
  for (unsigned i=0;i<20000;i++) {
    random=random*1664525U+1013904223U;
    size_t length=random%sizeof(s_payload);
    for(size_t j=0;j<length;j++) {random=random*1664525U+1013904223U;s_payload[j]=(uint8_t)(random>>24);}
    (void)request((uint8_t)(random%8U),length);
    assert(s_state.committed_id==3);
  }
  printf("PASS codec: %u bounded requests, CRC vector, malformed lengths/bounds/RLE/base, atomic commit\n",s_cases);
  return 0;
}
