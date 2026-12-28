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
#include <stdio.h>
#include <string.h>
#define QM_NODE_TEXT_BYTES 200U
#define QM_NODE_TEXT_FRAME 212U
#define QM_NODE_RETRY_MS 1500U
#define QM_NODE_MAX_ATTEMPTS 4U
/* Native JCMK channel indices are a wire contract, not the SDK channel table. */
static const uint8_t CHANNELS[QM_NODE_CHANNELS] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,
 36,40,44,48,52,56,60,64,100,112,116,120,124,128,132,136,140,144,149,153,157,161,165,169,173,177};
static const uint8_t BROADCAST[6]={255,255,255,255,255,255};
static uint64_t get(const uint8_t *p,unsigned n){uint64_t v=0;for(unsigned i=0;i<n;i++)v|=(uint64_t)p[i]<<(8*i);return v;}
static void put(uint8_t *p,uint64_t v,unsigned n){for(unsigned i=0;i<n;i++)p[i]=(uint8_t)(v>>(8*i));}
static void note(qm_node_t *n,unsigned state,const char *message){n->view.state=state;snprintf(n->view.message,sizeof(n->view.message),"%s",message);}
const char *qm_node_state_name(unsigned state){
 static const char *const names[]={"Off","Searching","Choose core","Awaiting assignment","Scanning","Stopping","Error","Unavailable"};
 return state<sizeof(names)/sizeof(names[0])?names[state]:"Unknown";
}
bool qm_node_mac_valid(const uint8_t mac[6]){return mac && !(mac[0]&1) && (mac[0]|mac[1]|mac[2]|mac[3]|mac[4]|mac[5]);}

/* Biscuit wire facts: Dragon-Detector cc08da2e, node_link.h (MIT), and
 * Quartermaster's Pager integration. This adapter uses legacy text observations.
 * See THEMES-NODES.md for compatibility and receipt semantics. */
enum { BSC_ID=1, BSC_ROLE_ACK=2, BSC_CONFIG_ACK=4, BSC_STOP_ACK=8 };
static void biscuit_clear(qm_node_t *n){
 n->assigned=false;n->view.dropped+=n->view.pending;n->view.pending=0;
 memset(n->seen,0,sizeof(n->seen));n->seen_cursor=0;
}
static void biscuit_state(qm_node_t *n){
 n->assigned=n->role==1&&n->configured&&!(n->controls&(BSC_ROLE_ACK|BSC_CONFIG_ACK));
 if(n->role>1)note(n,QM_NODE_UNSUPPORTED,"Wi-Fi role only / waiting for manager");
 else if(n->assigned)note(n,QM_NODE_SCANNING,"Passive scan / manager supplies GPS");
 else note(n,QM_NODE_WAITING,n->role?"Waiting for channel plan":"Waiting for Biscuit wardrive");
}
static void biscuit_control(qm_node_t *n,unsigned bit,uint32_t now){
 n->controls|=bit;n->control_tries=0;n->next_control=now;
}
static bool biscuit_plain(const uint8_t *p,size_t length){
 /* Require an explicit mode advertisement. Never request a mode change. */
 for(size_t i=0;i+9<=length;i++)if((!i||p[i-1]==';'||p[i-1]==' '||p[i-1]==',')&&
   !memcmp(p+i,"encrypt=0",9)&&(i+9==length||p[i+9]==';'||p[i+9]==' '||!p[i+9]))return true;
 return false;
}
static bool biscuit_channel(unsigned ch){
 if(ch==104||ch==108)return true;
 for(unsigned i=0;i<QM_NODE_CHANNELS;i++)if(CHANNELS[i]==ch)return true;
 return false;
}
static bool biscuit_plan(qm_node_t *n,const uint8_t *p,size_t length){
 uint8_t plan[QM_NODE_PLAN];unsigned count=0,listed=0;size_t i=9;
 uint16_t dwell=120;
 while(length&&p[length-1]==0)length--;
 if(length<=9||memcmp(p,"channels=",9))return false;
 while(i<length&&p[i]!=';'){
   while(i<length&&(p[i]==' '||(p[i]>='\t'&&p[i]<='\r')))i++;
   if(i<length&&p[i]=='+')i++;
   unsigned ch=0,digits=0;
   while(i<length&&p[i]>='0'&&p[i]<='9'){if(ch>255)return false;ch=ch*10+p[i++]-'0';digits++;}
   if(!digits||!ch||ch>255||++listed>QM_NODE_PLAN)return false;
   if(biscuit_channel(ch)){
     bool duplicate=false;for(unsigned j=0;j<count;j++)if(plan[j]==ch)duplicate=true;
     if(!duplicate)plan[count++]=(uint8_t)ch;
   }
   if(i<length&&p[i]==',')i++;
   else if(i<length&&p[i]!=';')return false;
 }
 if(i<length){
   if(length-i<8||memcmp(p+i,";dwell=",7))return false;
   i+=7;unsigned value=0,digits=0;
   while(i<length&&p[i]>='0'&&p[i]<='9'){if(value>10000)return false;value=value*10+p[i++]-'0';digits++;}
   if(i!=length||!digits||!value)return false;
   dwell=value<40?40:value>300?300:(uint16_t)value;
 }
 if(!count)return false;
 memcpy(n->plan,plan,count);n->plan_count=count;n->plan_cursor=0;n->dwell_ms=dwell;
 n->configured=true;return true;
}
static void biscuit_receive(qm_node_t *n,const uint8_t *source,int8_t rssi,const uint8_t *p,size_t size,uint32_t now){
 if(!qm_node_mac_valid(source)||!p||size<5||memcmp(p,"ENOW",4)||
    (n->paired&&memcmp(n->view.core,source,6)))return;
 unsigned type=p[4];size_t length=0;uint32_t counter=0;
 if(size==QM_NODE_TEXT_FRAME){length=(size_t)get(p+9,2);counter=(uint32_t)get(p+5,4);if(length>200){n->view.invalid++;return;}}
 else if(size!=5||(type!=8&&type!=26)){n->view.invalid++;return;}
 const uint8_t *text=size==QM_NODE_TEXT_FRAME?p+11:NULL;
 if(type==2){
   if(!biscuit_plain(text,length)){
     if(n->paired){biscuit_clear(n);n->paired=false;n->controls=0;n->role=0;n->configured=false;n->view.count=0;memset(n->view.core,0,6);}
     if(!n->view.count)note(n,QM_NODE_UNSUPPORTED,"Manager protocol unsupported / no mode change");
     return;
   }
   if(n->paired){n->last_contact=now;biscuit_control(n,BSC_ID,now);return;}
   unsigned i=0;while(i<n->view.count&&memcmp(n->view.candidates[i],source,6))i++;
   if(i==QM_NODE_CORES)return;
   if(i==n->view.count)n->view.count++;
   memcpy(n->view.candidates[i],source,6);n->view.rssi[i]=rssi;n->candidate_ms[i]=now;
   note(n,QM_NODE_CHOOSE,"Select your Biscuit manager");return;
 }
 if(!n->paired)return;
 if(type==5){
   if((length!=0&&length!=1&&length!=5)||(!length&&counter>255)){n->view.invalid++;return;}
   unsigned role=length?text[0]:counter;
   if(role!=n->role)biscuit_clear(n);
   if(!role)n->configured=false;
   n->role=(uint8_t)role;n->role_ms=n->last_contact=now;
   n->role_token_length=length==5?4:0;if(length==5)memcpy(n->role_token,text+1,4);
   biscuit_control(n,BSC_ROLE_ACK,now);biscuit_state(n);return;
 }
 if(type==10){
   biscuit_clear(n);n->configured=false;n->controls&=(uint8_t)~BSC_CONFIG_ACK;
   if(!biscuit_plan(n,text,length)){n->view.invalid++;note(n,QM_NODE_WAITING,"Invalid channel plan / waiting for manager");return;}
   n->last_contact=now;biscuit_control(n,BSC_CONFIG_ACK,now);biscuit_state(n);return;
 }
 if(type==8||type==26){
   biscuit_clear(n);n->role=0;n->configured=false;n->controls=0;n->last_contact=now;
   if(type==8){biscuit_control(n,BSC_STOP_ACK,now);biscuit_state(n);}
   else {n->paired=false;n->view.count=0;memset(n->view.core,0,6);n->next_hello=now;note(n,QM_NODE_SEARCHING,"Released by manager / select to reconnect");}
   return;
 }
 if(type==3||type==6)n->last_contact=now; /* Receipt does not prove SD persistence. */
}
static bool biscuit_send(unsigned type,uint32_t counter,const void *payload,size_t length,
                         const uint8_t *to,qm_node_send_t send,void *ctx){
 uint8_t frame[QM_NODE_TEXT_FRAME]={0};
 memcpy(frame,"ENOW",4);frame[4]=type;put(frame+5,counter,4);put(frame+9,length,2);
 if(length)memcpy(frame+11,payload,length);
 return send(to,frame,sizeof(frame),ctx);
}
static void biscuit_tick(qm_node_t *n,uint32_t now,qm_node_send_t send,void *ctx){
 if(n->paired&&now-n->last_contact>QM_NODE_LEASE_MS){
   biscuit_clear(n);n->paired=false;n->configured=false;n->role=n->controls=n->view.count=0;
   memset(n->view.core,0,6);n->next_hello=now;note(n,QM_NODE_SEARCHING,"Manager timed out / select to reconnect");
 }
 if(n->paired&&n->role&&now-n->role_ms>45000U){
   biscuit_clear(n);n->role=0;n->configured=false;biscuit_state(n); /* Heartbeats alone cannot renew a scan role. */
 }
 if((int32_t)(now-n->next_hello)>=0){
   if(!biscuit_send(1,0,"bsc=1",5,n->paired?n->view.core:BROADCAST,send,ctx))n->view.radio_errors++;
   n->next_hello=now+(n->paired?15000U:1000U);return;
 }
 if(!n->paired)return;
 if(!n->role&&(int32_t)(now-n->next_identity)>=0&&!n->controls)biscuit_control(n,BSC_ID,now);
 if(n->controls){
   if((int32_t)(now-n->next_control)<0)return;
   unsigned bit=(n->controls&BSC_STOP_ACK)?BSC_STOP_ACK:(n->controls&BSC_ROLE_ACK)?BSC_ROLE_ACK:(n->controls&BSC_CONFIG_ACK)?BSC_CONFIG_ACK:BSC_ID;
   unsigned type=bit==BSC_STOP_ACK?9:bit==BSC_ROLE_ACK?15:bit==BSC_CONFIG_ACK?11:7;
   const char identity[]="Quartermaster:1.0.0";
   const void *payload=bit==BSC_ID?(const void *)identity:(const void *)n->role_token;
   size_t length=bit==BSC_ID?sizeof(identity)-1:bit==BSC_ROLE_ACK?n->role_token_length:0;
   bool ok=biscuit_send(type,bit==BSC_ROLE_ACK?n->role:0,payload,length,n->view.core,send,ctx);
   if(ok){n->controls&=(uint8_t)~bit;n->control_tries=0;biscuit_state(n);}
   else {n->view.radio_errors++;if(++n->control_tries>=3){n->controls&=(uint8_t)~bit;n->control_tries=0;biscuit_clear(n);n->role=0;note(n,QM_NODE_WAITING,"Registration failed / retrying manager");}}
   n->next_control=now+200U;if(bit==BSC_ID)n->next_identity=now+2000U;return;
 }
 if((int32_t)(now-n->next_heartbeat)>=0){
   if(!biscuit_send(3,0,NULL,0,n->view.core,send,ctx))n->view.radio_errors++;
   n->next_heartbeat=now+3000U;return;
 }
 if(!n->assigned||!n->view.pending)return;
 qm_node_packet_t *packet=&n->pending[0];if((int32_t)(now-packet->next_ms)<0)return;
 if(send(n->view.core,packet->bytes,packet->length,ctx)){n->view.sent++;}
 else {n->view.radio_errors++;if(++packet->attempts<3){packet->next_ms=now+200U;return;}n->view.dropped++;}
 if(n->view.pending>1)memmove(n->pending,n->pending+1,(n->view.pending-1)*sizeof(n->pending[0]));
 n->view.pending--;
}
void qm_node_init(qm_node_t *n,unsigned kind,uint64_t session,uint32_t now){
 memset(n,0,sizeof(*n));n->session=session?session:1;n->now=now;n->next_hello=now;
 n->view.version=1;n->view.kind=kind;n->view.owner=2;
 n->dwell_ms=120;
 if(kind==QM_NODE_BISCUIT){note(n,QM_NODE_SEARCHING,"Searching for Biscuit managers");return;}
 if(kind!=QM_NODE_JCMK){note(n,QM_NODE_UNSUPPORTED,"Unknown node protocol");return;}
 note(n,QM_NODE_SEARCHING,"Searching for JCMK cores");
}
bool qm_node_pair(qm_node_t *n,unsigned index,uint32_t now){
 if(n->paired||index>=n->view.count||now-n->candidate_ms[index]>15000U)return false;
 memcpy(n->view.core,n->view.candidates[index],6);n->paired=true;n->last_contact=now;
 if(n->view.kind==QM_NODE_BISCUIT){n->next_identity=now;biscuit_control(n,BSC_ID,now);}
 n->next_hello=n->next_heartbeat=now;note(n,QM_NODE_WAITING,"Waiting for channel assignment");return true;
}
static void remove_pending(qm_node_t *n,unsigned index){
 if(index+1<n->view.pending)memmove(n->pending+index,n->pending+index+1,(n->view.pending-index-1)*sizeof(n->pending[0]));
 n->view.pending--;
}
void qm_node_receive(qm_node_t *n,const uint8_t source[6],int8_t rssi,const uint8_t *p,size_t size,uint32_t now){
 if(n->view.kind==QM_NODE_BISCUIT){biscuit_receive(n,source,rssi,p,size,now);return;}
 if(n->view.kind!=QM_NODE_JCMK||!qm_node_mac_valid(source)||!p||size<5||size>QM_NODE_FRAME_BYTES||memcmp(p,"ENOW",4))return;
 if(n->paired&&memcmp(n->view.core,source,6))return;
 if(p[4]==2){
   if(size!=QM_NODE_TEXT_FRAME||get(p+9,2)!=10||memcmp(p+11,"DELIVERY=2",10)){n->view.invalid++;return;}
   if(n->paired){n->last_contact=now;return;}
   unsigned i=0;while(i<n->view.count&&memcmp(n->view.candidates[i],source,6))i++;
   if(i==QM_NODE_CORES)return;
   if(i==n->view.count)n->view.count++;
   memcpy(n->view.candidates[i],source,6);n->view.rssi[i]=rssi;n->candidate_ms[i]=now;
   note(n,QM_NODE_CHOOSE,"Select the core to pair");return;
 }
 if(!n->paired)return;
 if(p[4]==5){
   if(size!=10||!p[7]||p[7]>24||p[6]>=p[7]||p[8]>p[9]||p[9]>=QM_NODE_CHANNELS){n->view.invalid++;return;}
   n->last_contact=now;n->first=p[8];n->last=p[9];
   if(!n->assigned||n->cursor<n->first||n->cursor>n->last)n->cursor=n->first;
   n->assigned=true;note(n,QM_NODE_SCANNING,"Passive scan / core supplies GPS");return;
 }
 if(p[4]==17){
   if(size!=22||p[5]!=2||p[7]||get(p+20,2)||get(p+8,8)!=n->session||p[6]<1||p[6]>9){n->view.invalid++;return;}
   uint32_t sequence=(uint32_t)get(p+16,4);
   for(unsigned i=0;i<n->view.pending;i++)if(n->pending[i].sequence==sequence){
     n->last_contact=now;
     if(p[6]==1)return; /* Transport receipt is not SD persistence. */
     if(p[6]==2||p[6]==3)n->view.persisted++;else n->view.rejected++;
     remove_pending(n,i);return;
   }
 }
}
static bool text_send(qm_node_t *n,unsigned type,const uint8_t *destination,qm_node_send_t send,void *ctx){
 uint8_t frame[QM_NODE_TEXT_FRAME]={0};memcpy(frame,"ENOW",4);frame[4]=type;put(frame+5,n->sequence,4);
 return send(destination,frame,sizeof(frame),ctx);
}
void qm_node_tick(qm_node_t *n,uint32_t now,qm_node_send_t send,void *ctx){
 n->now=now;if(!send)return;
 if(n->view.kind==QM_NODE_BISCUIT){biscuit_tick(n,now,send,ctx);return;}
 if(n->view.kind!=QM_NODE_JCMK)return;
 if(n->paired&&now-n->last_contact>QM_NODE_LEASE_MS){
   n->paired=n->assigned=false;n->view.dropped+=n->view.pending;n->view.pending=0;
   n->view.count=0;memset(n->view.core,0,6);note(n,QM_NODE_SEARCHING,"Core timed out / select to reconnect");n->next_hello=now;
 }
 if((int32_t)(now-n->next_hello)>=0){
   if(!text_send(n,1,n->paired?n->view.core:BROADCAST,send,ctx))n->view.radio_errors++;
   n->next_hello=now+(n->paired?10000U:1000U);
 }
 if(!n->paired)return;
 if((int32_t)(now-n->next_heartbeat)>=0){
   if(!text_send(n,3,n->view.core,send,ctx))n->view.radio_errors++;
   n->next_heartbeat=now+3000U;
 }
 if(!n->assigned)return;
 for(unsigned i=0;i<n->view.pending;i++){
   qm_node_packet_t *packet=&n->pending[i];if((int32_t)(now-packet->next_ms)<0)continue;
   if(packet->attempts>=QM_NODE_MAX_ATTEMPTS){n->view.dropped++;remove_pending(n,i);return;}
   if(send(n->view.core,packet->bytes,packet->length,ctx))n->view.sent++;else n->view.radio_errors++;
   packet->attempts++;packet->next_ms=now+QM_NODE_RETRY_MS;return;
 }
}
bool qm_node_observe(qm_node_t *n,const uint8_t bssid[6],const char *ssid,uint8_t channel,int8_t rssi,unsigned auth){
 if(!n->assigned||!qm_node_mac_valid(bssid)||!ssid)return false;
 bool biscuit=n->view.kind==QM_NODE_BISCUIT;
 bool allowed=false;
 if(biscuit){for(unsigned i=0;i<n->plan_count;i++)if(n->plan[i]==channel)allowed=true;}
 else for(unsigned i=n->first;i<=n->last;i++)if(CHANNELS[i]==channel)allowed=true;
 if(!allowed)return false;
 n->view.observed++;
 unsigned seen=QM_NODE_SEEN;
 if(biscuit){
   for(unsigned i=0;i<QM_NODE_SEEN;i++)if(n->seen[i].used&&!memcmp(n->seen[i].mac,bssid,6)){
     if(n->now-n->seen[i].ms<60000U&&rssi<n->seen[i].rssi+8)return false;
     seen=i;break;
   }
 }
 if(n->view.pending>=QM_NODE_PENDING){n->view.dropped++;return false;}
 /* Observation fields are CSV-like. Replace control bytes and commas in names. */
 char name[33];unsigned len=0;while(len<32&&ssid[len]){unsigned char c=(unsigned char)ssid[len];name[len]=(c<32||c==127||c==',')?' ':c;len++;}name[len]=0;
 static const char *const security[]={"[OPEN]","[WEP]","[WPA_PSK]","[WPA2_PSK]","[WPA_WPA2_PSK]","[WPA2_ENTERPRISE]","[WPA3_PSK]","[WPA2_WPA3_PSK]"};
 const char *sec=auth<sizeof(security)/sizeof(security[0])?security[auth]:"[UNDEFINED]";
 qm_node_packet_t *packet=&n->pending[n->view.pending];memset(packet,0,sizeof(*packet));
 unsigned offset=biscuit?11:22;
 int count=snprintf((char *)packet->bytes+offset,QM_NODE_TEXT_BYTES,"%02X:%02X:%02X:%02X:%02X:%02X,%s,%s,%u,%d,W",bssid[0],bssid[1],bssid[2],bssid[3],bssid[4],bssid[5],name,sec,channel,rssi);
 if(count<=0||count>=(int)QM_NODE_TEXT_BYTES)return false;
 if(++n->sequence==0)++n->sequence;
 packet->sequence=n->sequence;packet->length=22+count;packet->next_ms=n->now;
 memcpy(packet->bytes,"ENOW",4);packet->bytes[4]=16;packet->bytes[5]=2;
 if(!biscuit){put(packet->bytes+8,n->session,8);put(packet->bytes+16,n->sequence,4);put(packet->bytes+20,count,2);}
 if(biscuit){
   packet->length=QM_NODE_TEXT_FRAME;packet->bytes[4]=4;
   put(packet->bytes+5,n->sequence,4);put(packet->bytes+9,count,2);
   if(seen==QM_NODE_SEEN){seen=n->seen_cursor;n->seen_cursor=(n->seen_cursor+1)%QM_NODE_SEEN;}
   memcpy(n->seen[seen].mac,bssid,6);n->seen[seen].used=true;n->seen[seen].ms=n->now;n->seen[seen].rssi=rssi;
 }
 n->view.pending++;return true;
}
uint8_t qm_node_next_channel(qm_node_t *n){
 if(!n->assigned||n->view.pending)return 0;
 if(n->view.kind==QM_NODE_BISCUIT){
   if(n->controls||!n->plan_count)return 0;
   uint8_t ch=n->plan[n->plan_cursor];n->plan_cursor=(n->plan_cursor+1)%n->plan_count;n->view.channel=ch;return ch;
 }
 uint8_t ch=CHANNELS[n->cursor];n->cursor=n->cursor==n->last?n->first:n->cursor+1;
 n->view.channel=ch;return ch;
}
