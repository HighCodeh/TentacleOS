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
#include <cstdio>
#include <cstring>
#include <cassert>
struct vector_t { const char *name,*mac,*ad; unsigned source,type,category,confidence; };
static const vector_t VECTORS[]={
#include "alert_vectors.inc"
};
static unsigned unhex(const char *text,uint8_t *output) {
  unsigned count=0; while (*text) { unsigned value; assert(sscanf(text,"%2x",&value)==1); output[count++]=(uint8_t)value; text+=2; } return count;
}
int main() {
  qm_config_t config; qm_config_defaults(&config); unsigned failed=0;
  for (unsigned i=0;i<sizeof(VECTORS)/sizeof(VECTORS[0]);i++) {
    const vector_t &v=VECTORS[i]; qm_observation_t o={};
    o.source=v.source; o.address_type=v.type; o.rssi=-45; unhex(v.mac,o.mac);
    o.adv_length=unhex(v.ad,o.adv); snprintf(o.name,sizeof(o.name),"%s",v.name);
    qm_match_t m=qm_classify(&o,&config);
    if (m.category!=v.category || (m.category && m.confidence!=v.confidence)) {
      printf("vector %u %s %s %s: got %u/%u expected %u/%u (%s)\n",i,v.name,v.mac,v.ad,m.category,m.confidence,v.category,v.confidence,m.reason); failed++;
    }
  }
  printf("Reference vectors: %u, failures: %u\n",(unsigned)(sizeof(VECTORS)/sizeof(VECTORS[0])),failed);
  return failed ? 1 : 0;
}
