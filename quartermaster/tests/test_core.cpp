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
#include <cstdlib>
#include <ctime>
static qm_core_t core;
static unsigned records, alerts, located;
static bool accept_records=true;
static bool record(const qm_observation_t *, const wardrive_fix_t *fix, void *) {
  records++; if (fix) located++; return accept_records;
}
static bool alert(const qm_alert_t *, void *) { alerts++; return true; }
static void nmea(const char *body, uint32_t now) {
  unsigned char crc = 0; for (const char *p = body; *p; p++) crc ^= *p;
  char sentence[180]; snprintf(sentence,sizeof(sentence),"$%s*%02X\r\n",body,crc);
  qm_core_nmea(&core,sentence,strlen(sentence),now);
}
int main() {
  qm_config_t config; qm_config_defaults(&config); strcpy(config.patterns[0],"Test*");
  qm_core_init(&core,&config); core.record=record; core.alert=alert; core.view.storage_ok=true;
  qm_core_start(&core,100);
  qm_observation_t observation={}; observation.source=QM_WIFI; observation.rssi=-50;
  observation.mac[0]=2; observation.channel=36; observation.auth=3;
  strcpy(observation.name,"Test,\"cafe\""); observation.received_ms=500;
  assert(qm_core_observe(&core,&observation)); assert(records==1 && located==0 && alerts==1);
  nmea("GNGGA,120000.00,4000.0000,N,07400.0000,W,1,09,0.8,12.0,M,0.0,M,,",1000);
  nmea("GNRMC,120000.00,A,4000.0000,N,07400.0000,W,8.0,0.0,181226,,,A",1000);
  assert(core.view.has_fix);
  observation.received_ms=1100; assert(qm_core_observe(&core,&observation));
  assert(located==1 && alerts==1 && core.view.wifi_unique==1);
  observation.received_ms=1200; qm_core_observe(&core,&observation); assert(located==1);
  observation.mac[5]=1; observation.received_ms=900; qm_core_observe(&core,&observation);
  assert(core.view.unlocated==2); // Never geotag an older observation with a later fix.
  qm_core_tick(&core,4001); assert(!core.view.has_fix);
  observation.mac[5]=2; observation.received_ms=4001; qm_core_observe(&core,&observation); assert(located==1);
  core.view.paused=true; assert(!qm_core_observe(&core,&observation)); core.view.paused=false;
  observation.adv_length=65; assert(!qm_core_observe(&core,&observation)); observation.adv_length=0;
  qm_wire_t wire={}; qm_wire_seal(&wire); assert(qm_wire_valid(&wire));
  wire.padding[0]=1; assert(!qm_wire_valid(&wire));
  assert(qm_crc32("123456789",9)==0xcbf43926UL);
  char row[768]; wardrive_fix_t fix=core.fixes[0]; observation.received_ms=1100;
  assert(qm_csv_row(&observation,&fix,row,sizeof(row)));
  assert(strstr(row,"\"Test,\"\"cafe\"\"\"") && strstr(row,",5180,"));
  assert(!qm_csv_row(&observation,nullptr,row,sizeof(row)));
  qm_storage_t storage; assert(qm_storage_open(&storage,"test-sessions",(uint32_t)time(nullptr)));
  assert(qm_storage_observation(&observation,&fix,&storage));
  assert(qm_storage_alert(&core.view.alerts[0],&storage));
  assert(qm_storage_close(&storage));
  char partial[280], recovered[280]; snprintf(partial,sizeof(partial),"%s/torn.part",storage.directory);
  snprintf(recovered,sizeof(recovered),"%s/torn.recovered",storage.directory);
  FILE *file=fopen(partial,"wb"); assert(file); fputs("complete\npartial",file); fclose(file);
  assert(qm_storage_recover_file(partial,recovered));
  file=fopen(recovered,"rb"); assert(file); char buffer[32]={}; assert(fread(buffer,1,sizeof(buffer),file)==9); fclose(file);
  assert(!strcmp(buffer,"complete\n"));
  file=fopen(partial,"wb"); assert(file); fputs("do not overwrite",file); fclose(file);
  assert(!qm_storage_recover_file(partial,recovered));
  qm_observation_t fixture={}; fixture.source=QM_WIFI; fixture.rssi=-50;
  fixture.mac[0]=2; fixture.mac[3]=0xab; fixture.mac[4]=0xcd; fixture.mac[5]=0xef;
  strcpy(fixture.name,"Flock-ABCDEF");
  qm_match_t hit=qm_classify(&fixture,&config); assert(hit.category==1 && hit.confidence==1);
  strcpy(fixture.name,"Flock-any-name"); hit=qm_classify(&fixture,&config); assert(hit.confidence==0);
  fixture.source=QM_BLE; fixture.name[0]=0;
  const uint8_t axon[]={3,0xff,0x4d,0x03,3,3,0x81,0xfc};
  memcpy(fixture.adv,axon,sizeof(axon)); fixture.adv_length=sizeof(axon);
  hit=qm_classify(&fixture,&config); assert(hit.category==2 && hit.confidence==2);
  for (unsigned size=0;size<=QM_BLE_BYTES;size++) {
    memset(fixture.adv,0xff,sizeof(fixture.adv)); fixture.adv_length=(uint8_t)size;
    qm_classify(&fixture,&config);
  }
  nmea("GNGGA,120001.00,4000.0000,N,07400.0000,W,0,00,99.9,12.0,M,0.0,M,,",5000);
  qm_core_tick(&core,5000); assert(!core.view.has_fix);
  const char bad[]="$GNRMC,120000.00,A,4000.0000,N,07400.0000,W,8.0,0.0,181226,,,A*00\r\n";
  qm_core_nmea(&core,bad,sizeof(bad)-1,5001); assert(core.view.gps_errors>0);
  qm_core_init(&core,&config); qm_core_start(&core,10);
  observation.received_ms=20; observation.adv_length=0;
  for (unsigned i=0;i<QM_DEVICE_CAPACITY+1;i++) {
    observation.mac[4]=(uint8_t)(i>>8); observation.mac[5]=(uint8_t)i;
    qm_core_observe(&core,&observation);
  }
  assert(core.device_count==QM_DEVICE_CAPACITY && core.view.saturated);
  qm_core_init(&core,&config); qm_core_start(&core,UINT32_MAX-2000);
  nmea("GNGGA,120000.00,4000.0000,N,07400.0000,W,1,09,0.8,12.0,M,0.0,M,,",UINT32_MAX-1000);
  nmea("GNRMC,120000.00,A,4000.0000,N,07400.0000,W,8.0,0.0,181226,,,A",UINT32_MAX-1000);
  qm_core_tick(&core,100); assert(core.view.has_fix);
  nmea("GNGGA,120001.00,4000.0000,N,07400.0000,W,0,00,99.9,12.0,M,0.0,M,,",200);
  observation.received_ms=201; observation.mac[5]=90; qm_core_observe(&core,&observation);
  assert(core.view.unlocated==1);
  qm_core_tick(&core,3001); assert(!core.view.has_fix);
  qm_core_init(&core,&config); core.record=record; core.view.storage_ok=true;
  qm_core_start(&core,10); accept_records=false; observation.received_ms=20;
  qm_core_observe(&core,&observation);
  assert(!core.view.storage_ok && core.view.storage_errors==1 && core.view.rows_saved==0);
  accept_records=true;
  qm_core_init(&core,&config); core.record=record; core.view.storage_ok=true;
  qm_core_start(&core,1); records=located=0;
  observation.received_ms=100; qm_core_observe(&core,&observation);
  for (uint32_t t=101;t<30000;t+=10) { observation.received_ms=t; qm_core_observe(&core,&observation); }
  assert(records==1 && located==0);
  observation.received_ms=30100; qm_core_observe(&core,&observation); assert(records==2);
  nmea("GNGGA,120000.00,4000.0000,N,07400.0000,W,1,09,0.8,12.0,M,0.0,M,,",30200);
  nmea("GNRMC,120000.00,A,4000.0000,N,07400.0000,W,8.0,0.0,181226,,,A",30200);
  observation.received_ms=30300; qm_core_observe(&core,&observation); assert(records==3 && located==1);
  fix.date=311226; fix.epoch_ms=86399000; fix.received_ms=1000;
  observation.received_ms=3000; assert(qm_csv_row(&observation,&fix,row,sizeof(row)));
  assert(strstr(row,"2027-01-01 00:00:01"));
  qm_core_stop(&core); assert(!core.view.running);
  qm_core_init(&core,&config); core.record=record; core.view.storage_ok=true;
  qm_core_start(&core,1); records=located=0;
  observation.received_ms=5000;
  fix.valid=true; fix.received_ms=5000; fix.latitude=40.0; fix.longitude=-74.0;
  qm_core_observe_with_fix(&core,&observation,&fix); assert(records==1&&located==1);
  observation.mac[5]++; fix.latitude=91.0;
  qm_core_observe_with_fix(&core,&observation,&fix); assert(records==2&&located==1);
  observation.mac[5]++; fix.latitude=40.0; fix.received_ms=1;
  qm_core_observe_with_fix(&core,&observation,&fix); assert(records==3&&located==1);
  observation.mac[5]++; fix.received_ms=9000;
  qm_core_observe_with_fix(&core,&observation,&fix); assert(records==4&&located==1);
  observation.mac[5]++; fix.received_ms=5000; fix.valid=false;
  qm_core_observe_with_fix(&core,&observation,&fix); assert(records==5&&located==1);
  puts("PASS: GPS freshness/history/checksum/rollover, alert evidence/dedup, pause, malformed BLE, wire CRC, CSV escaping, storage recovery/no-overwrite, bounded device cache");
  return 0;
}
