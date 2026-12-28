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

#include "qm_node.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint8_t sent[QM_NODE_FRAME_BYTES],destination[6];static size_t sent_length;static bool send_fail;
static bool send(const uint8_t *to,const uint8_t *p,size_t length,void *ctx){(void)ctx;memcpy(sent,p,length);memcpy(destination,to,6);sent_length=length;return !send_fail;}
static const uint8_t core[6]={2,0,0,0,0,1},other[6]={2,0,0,0,0,2};
static void reply(qm_node_t *n,uint32_t now){uint8_t p[212]={0};memcpy(p,"ENOW",4);p[4]=2;p[9]=10;memcpy(p+11,"DELIVERY=2",10);qm_node_receive(n,core,-45,p,sizeof(p),now);}
static void assignment(qm_node_t *n,uint32_t now){const uint8_t p[]={69,78,79,87,5,1,0,1,0,39};qm_node_receive(n,core,-45,p,sizeof(p),now);}

static void bframe(qm_node_t *n,const uint8_t *mac,unsigned type,uint32_t counter,const void *text,size_t length,uint32_t now){
 uint8_t p[212]={0};memcpy(p,"ENOW",4);p[4]=type;
 for(unsigned i=0;i<4;i++)p[5+i]=(uint8_t)(counter>>(8*i));
 p[9]=length;p[10]=length>>8;if(length)memcpy(p+11,text,length);
 qm_node_receive(n,mac,-42,p,sizeof(p),now);
}
static void btext(qm_node_t *n,unsigned type,const char *text,uint32_t now){bframe(n,core,type,0,text,strlen(text),now);}
static void drain(qm_node_t *n,uint32_t *now){for(unsigned i=0;i<12;i++){*now+=200;qm_node_tick(n,*now,send,NULL);}}
static void bjoin(qm_node_t *n,uint32_t *now){
 qm_node_init(n,QM_NODE_BISCUIT,1,*now);
 btext(n,2,"encrypt=0;nodecfg=1;wdbatch=1",*now);
 assert(n->view.count==1&&n->view.state==QM_NODE_CHOOSE);
 assert(qm_node_pair(n,0,*now));drain(n,now);
 assert(!n->assigned&&n->paired&&!qm_node_next_channel(n));
}
static void bassign(qm_node_t *n,uint32_t *now,const char *plan){
 const uint8_t role[]={1,0x12,0x34,0x56,0x78};
 bframe(n,core,5,0,role,sizeof(role),*now);
 assert(!n->assigned);btext(n,10,plan,*now);drain(n,now);
 assert(n->assigned&&n->view.state==QM_NODE_SCANNING);
}
static void biscuit_tests(void){
 qm_node_t n;uint32_t now=100;send_fail=false;
 qm_node_init(&n,QM_NODE_BISCUIT,1,now);qm_node_tick(&n,now,send,NULL);
 assert(sent_length==212&&sent[4]==1&&sent[9]==5&&!memcmp(sent+11,"bsc=1",5));
 btext(&n,2,"encrypt=1;nodecfg=1",now);assert(!n.view.count&&!n.paired&&n.view.state==QM_NODE_UNSUPPORTED);
 btext(&n,2,"xencrypt=0",now);assert(!n.view.count);
 btext(&n,2,"encrypt=00",now);assert(!n.view.count);
 bjoin(&n,&now);
 uint8_t role[]={1,0x12,0x34,0x56,0x78};
 bframe(&n,other,5,0,role,5,now);assert(!n.role);
 bframe(&n,core,5,0,role,5,now);
 qm_node_tick(&n,now+200,send,NULL);now+=200;
 assert(sent[4]==15&&sent[5]==1&&sent[9]==4&&!memcmp(sent+11,role+1,4));
 btext(&n,10,"channels=1,6,11,36,104,108,149;dwell=80",now);drain(&n,&now);
 assert(n.assigned&&n.dwell_ms==80&&n.plan_count==7);
 const unsigned plan[]={1,6,11,36,104,108,149};
 for(unsigned i=0;i<7;i++)assert(qm_node_next_channel(&n)==plan[i]);
 assert(qm_node_next_channel(&n)==1);
 assert(!qm_node_observe(&n,other,"outside",40,-40,3));
 assert(qm_node_observe(&n,other,"Biscuit,fixture\n",104,-42,3));
 assert(!qm_node_next_channel(&n));
 n.next_heartbeat=n.next_hello=now+10000;n.controls=0;
 qm_node_tick(&n,now,send,NULL);
 const char *line="02:00:00:00:00:02,Biscuit fixture ,[WPA2_PSK],104,-42,W";
 assert(sent_length==212&&sent[4]==4&&sent[9]==strlen(line)&&!memcmp(sent+11,line,strlen(line)));
 assert(n.view.sent==1&&!n.view.pending&&!n.view.persisted);
 bframe(&n,core,6,1,NULL,0,now);assert(!n.view.persisted);
 assert(!qm_node_observe(&n,other,"duplicate",104,-42,3));
 assert(qm_node_observe(&n,other,"stronger",104,-32,3));
 bframe(&n,other,8,0,NULL,0,now);assert(n.assigned&&n.view.pending);
 bframe(&n,core,8,0,NULL,0,now);assert(!n.assigned&&!n.view.pending&&!n.role&&n.paired);
 drain(&n,&now);assert(n.view.state==QM_NODE_WAITING&&!qm_node_next_channel(&n));
 bassign(&n,&now,"channels=36,104,108,149;dwell=999");
 assert(n.dwell_ms==300&&qm_node_next_channel(&n)==36);
 assert(qm_node_observe(&n,other,"new drive",104,-42,3));
 btext(&n,10,"channels=1,,36;dwell=80",now);assert(!n.assigned&&!n.configured&&!n.view.pending);
 const char *bad[]={"channels=0","channels=256","channels=-1","channels=1x","channels=1;dwell=x","channels=1;dwell=0","channels=200","channels=1;dwell=80;garbage"};
 for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++){btext(&n,10,bad[i],now);assert(!n.assigned&&!n.configured);}
 bassign(&n,&now,"channels=+1, 6,11,36,36,;dwell=1");assert(n.plan_count==4&&n.dwell_ms==40);
 role[0]=2;bframe(&n,core,5,0,role,1,now);drain(&n,&now);assert(!n.assigned&&n.view.state==QM_NODE_UNSUPPORTED);
 role[0]=1;bframe(&n,core,5,0,role,1,now);drain(&n,&now);assert(n.assigned);
 /* A live manager without a renewed role cannot leave the node scanning forever. */
 bframe(&n,core,3,0,NULL,0,now+46000);now+=46000;qm_node_tick(&n,now,send,NULL);assert(!n.assigned&&n.role==0&&n.paired);
 bassign(&n,&now,"channels=1,36;dwell=120");
 btext(&n,2,"encrypt=1",now);assert(!n.assigned&&!n.paired&&!n.view.count&&!qm_node_next_channel(&n));
 bjoin(&n,&now);bassign(&n,&now,"channels=1,36;dwell=120");
 const uint8_t released[]={'E','N','O','W',26};qm_node_receive(&n,core,-42,released,5,now);
 assert(!n.assigned&&!n.paired&&n.view.state==QM_NODE_SEARCHING);
 bjoin(&n,&now);bassign(&n,&now,"channels=1,36;dwell=120");
 assert(qm_node_observe(&n,other,"failure",1,-42,0));
 send_fail=true;n.next_heartbeat=n.next_hello=now+10000;unsigned dropped=n.view.dropped;
 for(unsigned i=0;i<3;i++){now+=250;qm_node_tick(&n,now,send,NULL);}
 assert(!n.view.pending&&n.view.dropped==dropped+1&&n.view.radio_errors>=3);
 send_fail=false;now+=31000;qm_node_tick(&n,now,send,NULL);assert(!n.paired&&!n.assigned);
 /* Invalid lengths never mutate role or read outside the supplied buffer. */
 bjoin(&n,&now);
 uint8_t invalid[222]={0};memcpy(invalid,"ENOW",4);invalid[4]=5;invalid[9]=201;
 for(size_t size=5;size<=222;size++)qm_node_receive(&n,core,-40,invalid,size,now);
 assert(!n.role&&!n.assigned);
 now=0xffffe000U;bjoin(&n,&now);bassign(&n,&now,"channels=1,36;dwell=120");
 now+=9000U;bframe(&n,core,3,0,NULL,0,now);qm_node_tick(&n,now,send,NULL);assert(n.paired&&n.assigned);
 puts("PASS: Biscuit discovery, identity/role token, native channel plan, 5 GHz, text records, dedup, no invented persistence, stop/release, lease expiry, unsupported modes, malformed frames and wrap");
}

int main(void){
 biscuit_tests();
 qm_node_t n;qm_node_init(&n,QM_NODE_JCMK,0x0102030405060708ULL,100);
 qm_node_tick(&n,100,send,NULL);assert(sent_length==212&&!memcmp(sent,"ENOW",4)&&sent[4]==1&&destination[0]==255);
 uint8_t bad[222]={0};memcpy(bad,"ENOW",4);bad[4]=2;bad[9]=255;qm_node_receive(&n,core,-45,bad,212,200);assert(!n.view.count);
 reply(&n,200);assert(n.view.state==QM_NODE_CHOOSE&&n.view.count==1);
 assert(!qm_node_pair(&n,1,201));assert(!qm_node_pair(&n,0,15201));assert(qm_node_pair(&n,0,201));
 const uint8_t range[]={69,78,79,87,5,1,0,1,0,40};qm_node_receive(&n,core,-40,range,sizeof(range),210);assert(!n.assigned);
 qm_node_receive(&n,other,-40,range,sizeof(range),210);assert(!n.assigned);
 assignment(&n,220);assert(n.assigned&&n.view.state==QM_NODE_SCANNING&&qm_node_next_channel(&n)==1);
 assert(!qm_node_observe(&n,core,"outside",200,-45,0));
 assert(qm_node_observe(&n,other,"Test,SSID\n",36,-45,3));assert(n.view.pending==1);
 qm_node_tick(&n,230,send,NULL);assert(sent[4]==16&&sent[5]==2&&sent[6]==0&&sent[7]==0);
 const char *record="02:00:00:00:00:02,Test SSID ,[WPA2_PSK],36,-45,W";
 assert(sent_length==22+strlen(record)&&!memcmp(sent+22,record,strlen(record)));
 assert(sent[8]==8&&sent[15]==1&&sent[16]==1&&sent[20]==strlen(record));
 uint8_t ack[22];memcpy(ack,sent,22);ack[4]=17;ack[6]=1;ack[20]=ack[21]=0;
 qm_node_receive(&n,core,-45,ack,22,240);assert(n.view.pending==1&&!n.view.persisted);
 ack[6]=2;qm_node_receive(&n,other,-45,ack,22,250);assert(n.view.pending==1);
 ack[8]^=1;qm_node_receive(&n,core,-45,ack,22,250);assert(n.view.pending==1);ack[8]^=1;
 qm_node_receive(&n,core,-45,ack,22,250);assert(!n.view.pending&&n.view.persisted==1);
 qm_node_receive(&n,core,-45,ack,22,250);assert(n.view.persisted==1);
 for(unsigned i=0;i<QM_NODE_PENDING;i++)assert(qm_node_observe(&n,other,"bounded",1,-60,0));
 assert(!qm_node_observe(&n,other,"overflow",1,-60,0)&&n.view.dropped==1);
 send_fail=true;qm_node_tick(&n,2000,send,NULL);assert(n.view.radio_errors);
 qm_node_tick(&n,31000,send,NULL);assert(!n.assigned&&!n.paired&&!n.view.pending&&n.view.state==QM_NODE_SEARCHING);
 qm_node_init(&n,QM_NODE_BISCUIT,1,0);assert(n.view.state==QM_NODE_SEARCHING&&!n.assigned);
 qm_node_init(&n,QM_NODE_JCMK,1,0xfffffff0U);send_fail=false;qm_node_tick(&n,0xfffffff0U,send,NULL);reply(&n,0xfffffff1U);assert(qm_node_pair(&n,0,0xfffffff2U));assignment(&n,0xfffffff3U);qm_node_tick(&n,10,send,NULL);assert(n.paired);
 puts("PASS: native JCMK discovery, explicit pairing, assigned ranges, receipt framing, persistence ACKs, bounds, foreign/stale replies, loss and timer wrap; Biscuit starts in discovery");
}
