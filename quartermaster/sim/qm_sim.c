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

#include "qm_ui.h"
#include "qm_storage.h"
#include "qm_tones.h"
#include "qm_logbook.h"
#include <SDL.h>
#include "qm_console.h"
#include "quartermaster_commands.h"
#include "quartermaster_radio.h"
#include "quartermaster_node.h"
#include "quartermaster_upload.h"
#include "quartermaster_preferences.h"
#include "spi_protocol.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <conio.h>
#else
#include <sys/select.h>
#include <unistd.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <assert.h>
/* Keep headless Windows exercises diagnostic instead of opening an assert dialog. */
#ifdef _WIN32
static void sim_assertion(const char *condition,unsigned line){
 fprintf(stderr,"Simulator assertion at line %u: %s\n",line,condition);fflush(stderr);exit(3);
}
#undef assert
#define assert(condition) ((condition)?(void)0:sim_assertion(#condition,__LINE__))
#endif
#define QM_SIM_WIDTH 240
#define QM_SIM_HEIGHT 320
static qm_core_t s_core;
static qm_storage_t s_store;
static uint16_t s_pixels[QM_SIM_WIDTH * QM_SIM_HEIGHT];
static uint16_t s_buffer[QM_SIM_WIDTH * 40];
static bool s_dirty, s_gps_lost;
static const char *s_output = "sim-sessions";
static SDL_AudioDeviceID s_audio;
static qm_sdr_decoder_t s_decoder;
static unsigned s_radio_step;
static quartermaster_owner_t s_caller=QUARTERMASTER_OWNER_NATIVE,s_drive_owner=QUARTERMASTER_OWNER_NATIVE,s_node_owner=QUARTERMASTER_OWNER_NATIVE,s_receiver_owner[2]={QUARTERMASTER_OWNER_NONE,QUARTERMASTER_OWNER_NONE};
static unsigned s_saved_theme,s_console_companion_polls;
static qm_credentials_status_t s_keys = {.available = true};
static qm_upload_view_t s_upload;
static FILE *s_upload_file;
static qm_log_entry_t s_upload_log;
static uint32_t s_upload_tick;
static unsigned s_upload_fixture, s_upload_job_fixture;
static void upload_finish(unsigned state, unsigned error) {
  if (s_upload_file != NULL) { if (fclose(s_upload_file)) error = QM_UPLOAD_STORAGE; s_upload_file = NULL; }
  s_upload.upload.state = state; s_upload.upload.error = error;
  s_upload.upload.active = s_upload.busy = false;
  qm_ui_upload_status(&s_upload);
}
static bool upload_action(qm_upload_action_t action, uint32_t id, unsigned site) {
  if(s_upload.busy&&s_upload.owner!=s_caller)return false;
  if(!s_upload.busy)s_upload.owner=s_caller;
  if (action == QM_UPLOAD_CANCEL_ACTION) { upload_finish(QM_UPLOAD_CANCELLED, QM_UPLOAD_OK); return true; }
  if (s_upload.busy || site >= QM_SITE_COUNT) return false;
  if (action == QM_UPLOAD_LIST_ACTION) {
    s_upload.list_error = qm_logbook_list(s_output, id, &s_upload) ? QM_UPLOAD_OK : QM_UPLOAD_STORAGE;
    qm_ui_upload_status(&s_upload); return true;
  }
  s_upload.file_id = id; s_upload.site = site; s_upload.total = 0;
  s_upload.upload = (qm_upload_wire_t){.state = QM_UPLOAD_PREPARING, .active = true};
  if (site == QM_SITE_WIGLE ? (s_keys.present & 3U) != 3U : !(s_keys.present & (1U << (site + 1)))) { upload_finish(QM_UPLOAD_FAILED, QM_UPLOAD_KEYS); return true; }
  s_upload_file = qm_logbook_open(s_output, id, &s_upload_log);
  if (s_upload_file == NULL) { upload_finish(QM_UPLOAD_FAILED, QM_UPLOAD_STORAGE); return true; }
  s_upload.total = s_upload_log.bytes; s_upload.busy = true;
  s_upload_tick = SDL_GetTicks(); s_upload_job_fixture = s_upload_fixture;
  qm_ui_upload_status(&s_upload); return true;
}
static void upload_tick(uint32_t now) {
  if (!s_upload.busy || now - s_upload_tick < 80) return;
  s_upload_tick = now;
  if (s_upload.upload.state == QM_UPLOAD_PREPARING) s_upload.upload.state = QM_UPLOAD_CONNECTING;
  else if (s_upload.upload.state == QM_UPLOAD_CONNECTING) {
    if (s_upload_job_fixture == 3) { upload_finish(QM_UPLOAD_FAILED, QM_UPLOAD_NETWORK); return; }
    s_upload.upload.state = QM_UPLOAD_SENDING;
  } else if (s_upload.upload.sent < s_upload.total) {
    unsigned char bytes[QM_UPLOAD_CHUNK];
    size_t n = fread(bytes, 1, sizeof(bytes), s_upload_file);
    if (!n) { upload_finish(QM_UPLOAD_FAILED, QM_UPLOAD_STORAGE); return; }
    s_upload.upload.sent += (uint32_t)n; s_upload.upload.accepted = s_upload.upload.sent;
  } else if (s_upload.upload.state != QM_UPLOAD_RECEIPT) s_upload.upload.state = QM_UPLOAD_RECEIPT;
  else {
    const char *replies[] = {"{\"success\":true,\"results\":{\"transids\":[{\"transId\":\"simulated-001\"}]}}", "{\"ok\":true,\"job_id\":\"simulated-002\"}", "{\"accepted\":true,\"item_count\":5}"};
    const char *body = s_upload_job_fixture == 4 ? "<html>unavailable</html>" : replies[s_upload.site];
    unsigned http = s_upload_job_fixture == 1 ? 401 : s_upload_job_fixture == 2 ? 429 : 200;
    qm_upload_reply(s_upload.site, http, body, strlen(body), &s_upload.upload);
    if (s_upload.upload.state == QM_UPLOAD_ACCEPTED && !qm_logbook_receipt(s_output, &s_upload_log, s_upload.site, &s_upload.upload)) s_upload.upload.error = QM_UPLOAD_STORAGE;
    upload_finish(s_upload.upload.state, s_upload.upload.error); return;
  }
  qm_ui_upload_status(&s_upload);
}
static bool save_key(qm_credential_t field, const char *value, size_t length) {
  if (!qm_credentials_valid(field, value, length)) return false;
  if (length) s_keys.present |= (uint8_t)(1U << field);
  else s_keys.present &= (uint8_t)~(1U << field);
  qm_ui_credentials(&s_keys);
  return true;
}
static bool alert(const qm_alert_t *entry,void *context) {
  bool saved=qm_storage_alert(entry,context);
  if (s_audio && !s_core.view.quiet && SDL_GetQueuedAudioSize(s_audio)<QM_TONES_RATE*2*6) {
    size_t count; const int16_t *samples=qm_tones_samples(entry->match.category,&count);
    SDL_QueueAudio(s_audio,samples,(uint32_t)(count*sizeof(*samples)));
  }
  return saved;
}
static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels) {
  const uint16_t *source = (const uint16_t *)pixels;
  for (int y = area->y1; y <= area->y2; y++) {
    memcpy(&s_pixels[y * QM_SIM_WIDTH + area->x1], source,
           (size_t)(area->x2 - area->x1 + 1) * sizeof(uint16_t));
    source += area->x2 - area->x1 + 1;
  }
  s_dirty = true;
  lv_display_flush_ready(display);
}
static qm_node_view_t s_node_view={.version=1,.owner=2};
static qm_node_t s_biscuit;
static bool s_manager_running=false,s_manager_secure=false;
static uint32_t s_node_scan,s_node_time;
static const uint8_t SIM_MANAGER[6]={2,0,0,0,0,1};
static void sim_manager_frame(unsigned type,const void *text,size_t length){
 uint8_t p[212]={0};memcpy(p,"ENOW",4);p[4]=type;p[9]=length;
 if(length)memcpy(p+11,text,length);
 qm_node_receive(&s_biscuit,SIM_MANAGER,-42,p,sizeof(p),s_node_time);
}
static void sim_manager_role(void){
 if(!s_biscuit.paired)return;
 uint8_t role=1;
 if(s_manager_running){
   sim_manager_frame(5,&role,1);
   const char plan[]="channels=1,6,11,36,104,108,149;dwell=120";
   sim_manager_frame(10,plan,sizeof(plan)-1);
 }else sim_manager_frame(8,NULL,0);
}
static bool sim_node_send(const uint8_t *to,const uint8_t *p,size_t length,void *context){
 (void)to;(void)context;assert(length==212&&!memcmp(p,"ENOW",4));
 if(p[4]==1){const char *reply=s_manager_secure?"encrypt=1;nodecfg=1":"encrypt=0;nodecfg=1";sim_manager_frame(2,reply,strlen(reply));}
 if(p[4]==7&&s_manager_running)sim_manager_role();
 return true; /* Synthetic manager, never a computer radio. */
}
static void sim_node_tick(uint32_t now){
 s_node_time=now;
 if(!s_node_view.active||s_node_view.kind!=QM_NODE_BISCUIT)return;
 qm_node_tick(&s_biscuit,now,sim_node_send,NULL);
 if(now-s_node_scan>=1000){
   uint8_t channel=qm_node_next_channel(&s_biscuit);
   if(channel){
     uint8_t bssid[6]={2,0x51,0,0,0,channel};
     qm_node_observe(&s_biscuit,bssid,"SIMULATED survey",channel,-48,3);s_node_scan=now;
   }
 }
 s_node_view=s_biscuit.view;s_node_view.active=1;s_node_view.owner=s_node_owner;
 qm_ui_node_status(&s_node_view);
}
static bool node_action(unsigned action,unsigned value) {
 if(s_node_view.active&&s_node_owner!=s_caller)return false;
 if(action==QM_NODE_START)s_node_owner=s_caller;
 s_node_time=SDL_GetTicks();
 if(action==QM_NODE_STOP){s_node_view.active=0;s_node_view.state=QM_NODE_OFF;s_biscuit.view.active=0;}
 else if(action==QM_NODE_PAIR&&value<s_node_view.count){
   if(s_node_view.kind==QM_NODE_BISCUIT){if(!qm_node_pair(&s_biscuit,value,SDL_GetTicks()))return false;sim_node_tick(SDL_GetTicks());}
   else {s_node_view.state=QM_NODE_SCANNING;s_node_view.persisted=12;s_node_view.sent=12;s_node_view.observed=12;snprintf(s_node_view.message,sizeof(s_node_view.message),"Synthetic node / no radio");}
 }else if(action==QM_NODE_START){
   if(s_node_view.active)return false;
   if(s_core.view.running){s_node_view.kind=value;s_node_view.state=QM_NODE_ERROR;snprintf(s_node_view.message,sizeof(s_node_view.message),"Save drive before node mode");}
   else if(value==QM_NODE_BISCUIT){qm_node_init(&s_biscuit,value,1,SDL_GetTicks());s_biscuit.view.active=1;s_node_view=s_biscuit.view;sim_node_tick(SDL_GetTicks());}
   else {memset(&s_node_view,0,sizeof(s_node_view));s_node_view.version=1;s_node_view.active=1;s_node_view.owner=0;s_node_view.state=QM_NODE_CHOOSE;s_node_view.count=1;s_node_view.candidates[0][0]=2;s_node_view.candidates[0][5]=1;s_node_view.rssi[0]=-42;}
 }
 qm_ui_node_status(&s_node_view);return s_node_view.state<QM_NODE_ERROR;
}
static bool save_theme(unsigned theme) {
 qm_ui_palette_t colors = {0x080808,0x191814,0xf5b301,0xf7edce,0xb6b3a9,0x4b4030,0xff8c42};
 if (theme >= QM_THEME_COUNT) return false;
 s_saved_theme=theme;qm_ui_theme_status(theme);
 qm_theme_palette(theme,&colors); qm_ui_retheme(&colors); return true;
}
static void action(qm_action_t action) {
  if((action==QM_ACTION_STOP||action==QM_ACTION_PAUSE||action==QM_ACTION_QUIET||action==QM_ACTION_START||action==QM_ACTION_BAUD)&&s_core.view.running&&s_drive_owner!=s_caller){snprintf(s_core.view.message,sizeof(s_core.view.message),"Console controls this drive");return;}
  bool radio=action==QM_ACTION_LORA||action==QM_ACTION_LORA_PROFILE||action==QM_ACTION_SDR||action==QM_ACTION_SDR_MODE||action==QM_ACTION_SDR_TUNE||(action>=QM_ACTION_SDR_DOWN&&action<=QM_ACTION_SDR_GAIN);
  bool sdr=radio&&action!=QM_ACTION_LORA&&action!=QM_ACTION_LORA_PROFILE;
  if(radio&&(sdr?s_core.view.sdr.state:s_core.view.lora.state)!=QM_RECEIVER_OFF&&s_receiver_owner[sdr]!=s_caller)return;
  if(action==QM_ACTION_LORA||action==QM_ACTION_SDR)s_receiver_owner[sdr]=s_caller;

  if(action==QM_ACTION_START&&s_node_view.active){snprintf(s_core.view.message,sizeof(s_core.view.message),"Stop node before local drive");return;}
  if (action == QM_ACTION_KEYS_REFRESH) { qm_ui_credentials(&s_keys); return; }
  if (action==QM_ACTION_LORA) {
    s_core.view.lora.state=s_core.view.lora.state==QM_RECEIVER_LISTENING ? QM_RECEIVER_OFF : QM_RECEIVER_LISTENING;
    snprintf(s_core.view.lora.message,sizeof(s_core.view.lora.message),"Synthetic LoRa input");
  } else if (action==QM_ACTION_LORA_PROFILE && s_core.view.lora.state!=QM_RECEIVER_LISTENING) {
    s_core.view.lora.profile=(s_core.view.lora.profile+1)%qm_lora_profile_count();
  } else if (action==QM_ACTION_SDR) {
    s_core.view.sdr.state=s_core.view.sdr.state==QM_RECEIVER_LISTENING ? QM_RECEIVER_OFF : QM_RECEIVER_LISTENING;
    uint8_t state=s_core.view.sdr.state;
    memset(&s_decoder,0,sizeof(s_decoder));
    if(state==QM_RECEIVER_LISTENING)qm_sdr_prepare(&s_core.view.sdr);
    s_core.view.sdr.state=state;
    snprintf(s_core.view.sdr.message,sizeof(s_core.view.sdr.message),"Synthetic IQ / no USB receiver");
  } else if ((action==QM_ACTION_SDR_MODE||action==QM_ACTION_SDR_TUNE||
              (action>=QM_ACTION_SDR_DOWN&&action<=QM_ACTION_SDR_GAIN))&&s_core.view.sdr.state!=QM_RECEIVER_LISTENING) {
    qm_sdr_config_action_t setting=action==QM_ACTION_SDR_MODE?QM_SDR_CONFIG_MODE:
      action==QM_ACTION_SDR_TUNE?QM_SDR_CONFIG_PRESET:(qm_sdr_config_action_t)(QM_SDR_CONFIG_DOWN+action-QM_ACTION_SDR_DOWN);
    qm_sdr_configure(&s_core.view.sdr,setting);
  } else if (action == QM_ACTION_START && !s_core.view.running) {
    if (!qm_storage_open(&s_store, s_output, (uint32_t)time(NULL) ^ SDL_GetTicks())) {
      s_core.view.storage_ok = false;
      snprintf(s_core.view.message, sizeof(s_core.view.message), "Cannot create session folder");
      return;
    }
    s_core.view.storage_ok = true;
    s_drive_owner=s_caller;qm_core_start(&s_core, SDL_GetTicks());
  } else if (action == QM_ACTION_STOP && s_core.view.running) {
    s_core.view.storage_ok = qm_storage_finish(&s_store,&s_core.view);
    qm_core_stop(&s_core);
  } else if (action == QM_ACTION_PAUSE) s_core.view.paused = !s_core.view.paused;
  else if (action == QM_ACTION_QUIET) { qm_core_quiet(&s_core,SDL_GetTicks()); if (s_audio && s_core.view.quiet) SDL_ClearQueuedAudio(s_audio); }
  else if (action == QM_ACTION_BAUD) {
    const uint32_t bauds[] = {4800,9600,19200,38400,57600,115200};
    for (size_t i = 0; i < sizeof(bauds)/sizeof(bauds[0]); i++)
      if (s_core.config.gps_baud == bauds[i]) { s_core.config.gps_baud = bauds[(i+1)%6]; break; }
  }
}
static void sentence(const char *body, uint32_t now) {
  unsigned char sum = 0;
  for (const char *p = body; *p; p++) sum ^= (unsigned char)*p;
  char line[160];
  snprintf(line, sizeof(line), "$%s*%02X\r\n", body, sum);
  qm_core_nmea(&s_core, line, strlen(line), now);
}
static void replay(uint32_t now, unsigned step) {
  if (!s_gps_lost) {
    char body[144]; unsigned second = step % 60;
    snprintf(body, sizeof(body), "GNGGA,1200%02u.00,4000.0000,N,07400.0000,W,1,09,0.8,12.0,M,0.0,M,,", second);
    sentence(body, now);
    snprintf(body, sizeof(body), "GNRMC,1200%02u.00,A,4000.0000,N,07400.0000,W,8.0,0.0,181226,,,A", second);
    sentence(body, now);
  }
  for (unsigned i = 0; i < 5; i++) {
    qm_observation_t observation = {0};
    observation.source = i % 3 == 0 ? QM_BLE : QM_WIFI;
    observation.address_type = observation.source == QM_BLE ? 1 : 0;
    observation.received_ms = now;
    observation.sequence = step * 5 + i + 1;
    observation.mac[0] = 0x02; observation.mac[4] = (uint8_t)(step / 8); observation.mac[5] = (uint8_t)(i + step % 8 * 5);
    observation.rssi = (int8_t)(-40 - (step + i * 9) % 45);
    observation.channel = observation.source == QM_WIFI ? (i % 2 ? 6 : 36) : 0;
    observation.auth = 3;
    snprintf(observation.name, sizeof(observation.name), "%s %02u", i == 4 ? "FieldBeacon" : i % 3 == 0 ? "Demo BLE" : "Demo Wi-Fi", step % 8);
    qm_core_observe(&s_core, &observation);
  }
}
static void radio_log(qm_radio_event_t *event) {
  if (!s_core.view.running || s_core.view.paused) return;
  qm_core_radio_alert(&s_core,event);
  wardrive_fix_t fix; bool located=qm_core_position(&s_core,event->received_ms,&fix);
  if (!qm_storage_radio(&s_store,event,located ? &fix : NULL)) { s_core.view.storage_ok=false; s_core.view.storage_errors++; }
}
static void radio_replay(uint32_t now) {
  if (s_core.view.lora.state==QM_RECEIVER_LISTENING && s_radio_step%10==0) {
    qm_lora_packet_t p={.received_ms=now,.rssi=-72,.snr=8,.length=17};
    const qm_lora_profile_t *profile=qm_lora_profile(s_core.view.lora.profile);
    if (profile->protocol==QM_LORA_LORAWAN) {
      p.length=13; p.bytes[0]=0x40; p.bytes[1]=0x12; p.bytes[2]=0x34; p.bytes[3]=0x56; p.bytes[4]=0x26;
      p.bytes[6]=(uint8_t)s_radio_step;
    } else {
      memset(p.bytes,0xff,4); p.bytes[4]=0x78; p.bytes[5]=0x56; p.bytes[6]=0x34; p.bytes[7]=0x12;
      p.bytes[8]=(uint8_t)s_radio_step; p.bytes[12]=3; p.bytes[16]=0x55;
    }
    if (qm_lora_accept(&s_core.view.lora,&p)) {
      qm_radio_event_t event={.kind=1,.received_ms=now,.lora=s_core.view.lora.recent[0]}; radio_log(&event);
    }
  }
  if (s_core.view.sdr.state==QM_RECEIVER_LISTENING) {
    uint8_t iq[8192]; size_t bytes=sizeof(iq);
    if (!s_core.view.sdr.mode) {
      for (unsigned i=0;i<sizeof(iq)/2;i++) {
        float phase=6.2831853f*i*23/QM_SDR_FFT;
        iq[2*i]=(uint8_t)(127.5f+65*cosf(phase)); iq[2*i+1]=(uint8_t)(127.5f+65*sinf(phase));
      }
    } else {
      static const uint8_t FRAME[3][14]={{0x8d,0x40,0x62,0x1d,0x58,0xc3,0x82,0xd6,0x90,0xc8,0xac,0x28,0x63,0xa7},
        {0x8d,0x48,0x40,0xd6,0x20,0x2c,0xc3,0x71,0xc3,0x2c,0xe0,0x57,0x60,0x98},
        {0x8d,0x40,0x62,0x1d,0x58,0xc3,0x86,0x43,0x5c,0xc4,0x12,0x69,0x2a,0xd6}};
      const uint8_t *frame=FRAME[s_radio_step%3]; bytes=640; memset(iq,127,bytes);
      const unsigned pulses[]={0,2,7,9};
      for (unsigned i=0;i<4;i++) iq[2*(32+pulses[i])]=250;
      for (unsigned i=0;i<112;i++) iq[2*(32+16+2*i+((frame[i/8]>>(7-i%8))&1 ? 0 : 1))]=250;
    }
    uint32_t before=s_core.view.sdr.messages;
    qm_sdr_time(&s_decoder,&s_core.view.sdr,now);
    qm_sdr_iq(&s_decoder,&s_core.view.sdr,iq,bytes);
    if (s_core.view.sdr.messages!=before) {
      for (unsigned i=0;i<s_core.view.sdr.aircraft_count;i++) {
        qm_radio_event_t event={.kind=2,.received_ms=now,.aircraft=s_core.view.sdr.aircraft[i]}; radio_log(&event);
      }
    }
  }
  qm_adsb_expire(&s_core.view.sdr,now);
  s_radio_step++;
}
static void snapshot(const char *path) {
  SDL_Surface *surface = SDL_CreateRGBSurfaceFrom(s_pixels, QM_SIM_WIDTH, QM_SIM_HEIGHT, 16,
    QM_SIM_WIDTH * 2, 0xf800, 0x07e0, 0x001f, 0);
  if (surface != NULL) { SDL_SaveBMP(surface, path); SDL_FreeSurface(surface); }
}
#include "qm_sim_console.h"
int main(int argc, char **argv) {
  bool console_enabled=false,console_test=false;
  bool biscuit_exercise=false,biscuit_demo=false;
  bool demo = false, headless = false, exercise = false, radio_demo=false, radio_exercise=false, stock=false;
  bool home_exercise = false, upload_exercise = false, page_requested = false, radio_faulted = false, radio_restarted = false;
  uint32_t radio_fault_observations = 0, radio_fault_alerts = 0;
  const char *view_name = NULL;
  uint32_t run_ms = 0, shot_ms = 0; const char *shot = NULL, *review_state=NULL; unsigned page = 0, initial_theme=0;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i],"--console")) {console_enabled=stock=true;}
    else if (!strcmp(argv[i],"--console-exercise")) {console_test=stock=true;run_ms=60000;}
    else if (!strcmp(argv[i],"--biscuit-exercise")) {biscuit_exercise=stock=true;run_ms=22000;}
    else if (!strcmp(argv[i],"--biscuit-demo")) {biscuit_demo=stock=true;}
    else if (!strcmp(argv[i],"--theme") && i+1<argc) initial_theme=(unsigned)strtoul(argv[++i],NULL,10);
    else if (!strcmp(argv[i], "--demo")) demo = true;
    else if (!strcmp(argv[i], "--stock")) stock = true;
    else if (!strcmp(argv[i], "--home-exercise")) { home_exercise = stock = true; run_ms = 20000; }
    else if (!strcmp(argv[i], "--upload-exercise")) { upload_exercise = stock = true; run_ms = 25000; }
    else if (!strcmp(argv[i], "--view") && i + 1 < argc) view_name = argv[++i];
    else if (!strcmp(argv[i],"--radio-demo")) radio_demo=true;
    else if (!strcmp(argv[i],"--radio-exercise")) { radio_demo=radio_exercise=demo=true; run_ms=20000; }
    else if (!strcmp(argv[i], "--exercise")) { exercise = true; run_ms = 16000; }
    else if (!strcmp(argv[i], "--headless")) headless = true;
    else if (!strcmp(argv[i], "--gps-lost")) s_gps_lost = true;
    else if (!strcmp(argv[i], "--run-ms") && i + 1 < argc) run_ms = (uint32_t)strtoul(argv[++i],NULL,10);
    else if (!strcmp(argv[i], "--snapshot") && i + 1 < argc) shot = argv[++i];
    else if (!strcmp(argv[i], "--snapshot-ms") && i + 1 < argc) shot_ms = (uint32_t)strtoul(argv[++i],NULL,10);
    else if (!strcmp(argv[i], "--review-state") && i+1<argc) review_state=argv[++i];
    else if (!strcmp(argv[i], "--page") && i + 1 < argc) { page = (unsigned)strtoul(argv[++i],NULL,10) % 7; page_requested = true; }
    else if (!strcmp(argv[i], "--output") && i + 1 < argc) s_output = argv[++i];
    else { fprintf(stderr, "Unknown or incomplete option: %s\n", argv[i]); return 2; }
  }

  if (review_state && strcmp(review_state,"paused") && strcmp(review_state,"saving") &&
      strcmp(review_state,"storage-error") && strcmp(review_state,"radio-error") && strcmp(review_state,"long-alert") && strcmp(review_state,"capacity")) {
    fprintf(stderr,"Unknown review state\n"); return 2;
  }
  qm_page_t requested_view = QM_PAGE_HOME;
  if (view_name != NULL) {
    const char *names[] = {"wardrive", "devices", "recon", "hardware", "settings", "lora", "sdr", "home", "logs", "radio", "stats", "node", "keys", "key-editor", "upload", "sdr-settings", "themes", "node-status"};
    bool found = false;
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++)
      if (!strcmp(view_name, names[i])) { requested_view = (qm_page_t)i; found = true; }
    if (!found || !stock) {
      fprintf(stderr, "Unknown or unavailable stock view\n"); return 2;
    }
  }
  SDL_SetMainReady();
  if (headless) { SDL_setenv("SDL_VIDEODRIVER", "dummy", 1); SDL_setenv("SDL_AUDIODRIVER", "dummy", 1); }
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER | SDL_INIT_AUDIO) != 0) { fprintf(stderr, "%s\n", SDL_GetError()); return 1; }
  SDL_AudioSpec desired={0}; desired.freq=22050; desired.format=AUDIO_S16SYS; desired.channels=1; desired.samples=512;
  s_audio=SDL_OpenAudioDevice(NULL,0,&desired,NULL,0);
  if (s_audio) SDL_PauseAudioDevice(s_audio,0);
  SDL_Window *window = SDL_CreateWindow("Quartermaster Highboy | SIMULATED DATA", SDL_WINDOWPOS_CENTERED,
    SDL_WINDOWPOS_CENTERED, QM_SIM_WIDTH * 2, QM_SIM_HEIGHT * 2, headless ? SDL_WINDOW_HIDDEN : 0);
  SDL_Renderer *renderer = window ? SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE) : NULL;
  SDL_Texture *texture = renderer ? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB565,
    SDL_TEXTUREACCESS_STREAMING, QM_SIM_WIDTH, QM_SIM_HEIGHT) : NULL;
  if (texture == NULL) { fprintf(stderr, "%s\n", SDL_GetError()); SDL_Quit(); return 1; }
  lv_init(); lv_tick_set_cb(SDL_GetTicks);
  lv_display_t *display = lv_display_create(QM_SIM_WIDTH, QM_SIM_HEIGHT);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display, s_buffer, NULL, sizeof(s_buffer), LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(display, flush);
  qm_config_t config; qm_config_defaults(&config);
  snprintf(config.patterns[0], sizeof(config.patterns[0]), "FieldBeacon*");
  qm_core_init(&s_core, &config); s_core.record = qm_storage_observation;
  s_core.alert = alert; s_core.context = &s_store;
  s_core.view.radio_ok = s_core.view.ble_ok = s_core.view.storage_ok = true;
  qm_sdr_prepare(&s_core.view.sdr);
  qm_ui_configure(NULL, stock ? 5 : 7);
  qm_ui_init(action, true);
  qm_ui_key_handler(save_key);
  qm_ui_upload_handler(upload_action);
  qm_ui_theme_handler(save_theme);
  qm_ui_node_handler(node_action);
  qm_ui_node_status(&s_node_view);
  if(initial_theme>=QM_THEME_COUNT){fprintf(stderr,"Invalid theme\n");return 2;}
  save_theme(initial_theme);qm_ui_theme_status(initial_theme);
  qm_ui_credentials(&s_keys);
  SDL_StartTextInput();
  if(console_enabled)console_begin();
  bool running = true, started = false, shot_done = false;
  unsigned scenario=0; uint32_t paused_count=0,scenario_time=0;
  uint32_t last_replay = 0, last_flush = 0, last_radio=0; unsigned step = 0;
  while (running) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
      if (event.type == SDL_QUIT) running = false;
      else if (event.type == SDL_TEXTINPUT && qm_ui_is_editing()) qm_ui_keyboard_text(event.text.text);
      else if (event.type == SDL_KEYDOWN && !event.key.repeat) {
        if (qm_ui_is_editing()) {
          if (event.key.keysym.sym == SDLK_BACKSPACE) { qm_ui_keyboard_backspace(); continue; }
          if (event.key.keysym.sym == SDLK_RETURN && (event.key.keysym.mod & KMOD_CTRL)) { qm_ui_keyboard_save(); continue; }
          if (event.key.keysym.sym == SDLK_v && (event.key.keysym.mod & KMOD_CTRL)) {
            char *clipboard = SDL_GetClipboardText();
            if (clipboard != NULL) { qm_ui_keyboard_text(clipboard); qm_credentials_wipe(clipboard, strlen(clipboard)); SDL_free(clipboard); }
            continue;
          }
        }
        switch (event.key.keysym.sym) {
          case SDLK_LEFT: qm_ui_key(QM_KEY_LEFT); break;
          case SDLK_RIGHT: qm_ui_key(QM_KEY_RIGHT); break;
          case SDLK_UP: qm_ui_key(QM_KEY_UP); break;
          case SDLK_DOWN: qm_ui_key(QM_KEY_DOWN); break;
          case SDLK_RETURN: qm_ui_key(QM_KEY_OK); break;
          case SDLK_ESCAPE: qm_ui_key(QM_KEY_BACK); break;
          case SDLK_F1: s_upload_fixture = 0; break;
          case SDLK_F2: s_upload_fixture = 1; break;
          case SDLK_F3: s_upload_fixture = 2; break;
          case SDLK_F4: s_upload_fixture = 3; break;
          case SDLK_F5: s_upload_fixture = 4; break;
          case SDLK_F6: s_core.view.sdr.state=QM_RECEIVER_ERROR; snprintf(s_core.view.sdr.message,sizeof(s_core.view.sdr.message),"USB disconnected / simulated");break;
          case SDLK_F7: s_core.view.lora.state=QM_RECEIVER_ERROR;snprintf(s_core.view.lora.message,sizeof(s_core.view.lora.message),"LoRa busy / simulated");break;
          case SDLK_F8: s_manager_running=!s_manager_running;sim_manager_role();break;
          case SDLK_F9: sim_manager_frame(26,NULL,0);break;
          case SDLK_F10: s_manager_secure=!s_manager_secure;sim_manager_frame(2,s_manager_secure?"encrypt=1":"encrypt=0",9);break;
          case SDLK_g: if (!qm_ui_is_editing()) s_gps_lost = !s_gps_lost; break;
          default: break;
        }
      }
    }
    uint32_t now = SDL_GetTicks();
    if(console_enabled)console_poll();
    if(console_test)console_exercise(now);
    if (!qm_ui_is_booting() && !started) {
      if (demo) action(QM_ACTION_START);
      if (radio_demo) { action(QM_ACTION_LORA_PROFILE); action(QM_ACTION_LORA); action(QM_ACTION_SDR); }
      if (exercise) { if (stock) qm_ui_open_page(QM_PAGE_WARDRIVE); qm_ui_key(QM_KEY_OK); assert(s_core.view.running); scenario_time=now; }
      if (stock && page_requested) qm_ui_open_page((qm_page_t)page);
      else if (!stock) for (unsigned i = 0; i < page; i++) qm_ui_key(QM_KEY_RIGHT);
      if (view_name != NULL) {
        if (requested_view == QM_PAGE_KEY_EDITOR) {
          qm_ui_open_page(QM_PAGE_KEYS); qm_ui_key(QM_KEY_OK); qm_ui_keyboard_text("demo-fixture");
        } else qm_ui_open_page(requested_view);
      }
      if (upload_exercise) { action(QM_ACTION_START); scenario_time = now; s_keys.present = 15; qm_ui_credentials(&s_keys); }
      if (home_exercise) { qm_ui_key(QM_KEY_OK); qm_ui_update(&s_core.view, now); qm_ui_key(QM_KEY_OK); assert(s_core.view.running); scenario_time = now; }
      if(biscuit_exercise||biscuit_demo){
        qm_ui_open_page(QM_PAGE_NODE);qm_ui_key(QM_KEY_DOWN);qm_ui_key(QM_KEY_OK);
        qm_ui_key(QM_KEY_OK);assert(s_node_view.state==QM_NODE_CHOOSE);
        qm_ui_key(QM_KEY_OK);assert(s_biscuit.paired);
        s_manager_running=biscuit_demo;sim_manager_role();scenario_time=now;
      }
      started = true;
    }
    sim_node_tick(SDL_GetTicks());
    if(biscuit_exercise&&started){
      uint32_t elapsed=now-scenario_time;
      if(scenario==0&&elapsed>=2000){assert(!s_biscuit.assigned&&!s_node_view.sent);s_manager_running=true;sim_manager_role();scenario++;}
      else if(scenario==1&&elapsed>=4500){assert(s_biscuit.assigned&&s_node_view.sent&&!s_node_view.persisted);action(QM_ACTION_START);assert(!s_core.view.running&&s_node_view.active);qm_ui_key(QM_KEY_BACK);assert(s_node_view.active);scenario++;}
      else if(scenario==2&&elapsed>=6000){s_manager_running=false;sim_manager_role();assert(!s_biscuit.assigned&&!s_biscuit.view.pending);qm_ui_key(QM_KEY_OK);scenario++;}
      else if(scenario==3&&elapsed>=8000){s_manager_running=true;sim_manager_role();scenario++;}
      else if(scenario==4&&elapsed>=10000){assert(s_biscuit.assigned);sim_manager_frame(26,NULL,0);assert(!s_biscuit.paired);node_action(QM_NODE_STOP,0);action(QM_ACTION_START);assert(s_core.view.running);scenario++;}
      else if(scenario==5&&elapsed>=13000){assert(s_core.view.observations&&s_core.view.alert_count);action(QM_ACTION_STOP);scenario++;}
    }
    if (exercise && started) {
      uint32_t elapsed=now-scenario_time;
      if (scenario==0 && elapsed>=1500) {
        qm_ui_key(QM_KEY_DOWN); assert(s_core.view.quiet);
        qm_ui_key(QM_KEY_UP); assert(s_core.view.paused); paused_count=s_core.view.observations; scenario++;
      } else if (scenario==1 && elapsed>=3000) {
        assert(s_core.view.observations==paused_count);
        qm_ui_key(QM_KEY_UP); assert(!s_core.view.paused); scenario++;
      } else if (scenario==2 && elapsed>=4500) {
        assert(s_core.view.observations>paused_count);
        qm_ui_key(QM_KEY_OK); assert(s_core.view.running);
        qm_ui_key(QM_KEY_BACK); assert(s_core.view.running);
        qm_ui_key(QM_KEY_OK); qm_ui_key(QM_KEY_OK); assert(!s_core.view.running && !s_store.failed);
        qm_ui_update(&s_core.view,now);
        if (stock) qm_ui_open_page(QM_PAGE_SETTINGS);
        else for (unsigned i=1;i<=4;i++) { qm_ui_key(QM_KEY_RIGHT); assert(qm_ui_page()==i); }
        uint32_t baud=s_core.config.gps_baud;
        if (stock) { qm_ui_key(QM_KEY_DOWN); qm_ui_key(QM_KEY_OK); } else qm_ui_key(QM_KEY_UP);
        assert(s_core.config.gps_baud!=baud);
        qm_ui_key(QM_KEY_BACK);
        if (stock) { assert(qm_ui_is_home()); qm_ui_open_page(QM_PAGE_WARDRIVE); }
        else assert(qm_ui_page()==0);
        scenario++;
      } else if (scenario==3 && elapsed>=5500) {
        qm_ui_key(QM_KEY_OK); assert(s_core.view.running); scenario++;
      } else if (scenario==4 && elapsed>=7500) {
        qm_ui_key(QM_KEY_OK); qm_ui_key(QM_KEY_OK); assert(!s_core.view.running && !s_store.failed); scenario++;
      }
    }
    if (home_exercise && started && now - scenario_time >= 1000) {
      if (scenario < 8) {
        assert(s_core.view.running && s_core.view.observations > paused_count);
        paused_count = s_core.view.observations;
        qm_ui_key(QM_KEY_BACK); assert(qm_ui_is_home());
        qm_ui_key(QM_KEY_RIGHT); qm_ui_key(QM_KEY_OK);
        assert(!qm_ui_is_home() && s_core.view.running);
      } else if (scenario == 8) {
        qm_ui_open_page(QM_PAGE_SETTINGS); qm_ui_key(QM_KEY_OK); assert(qm_ui_page() == QM_PAGE_KEYS);
        qm_ui_key(QM_KEY_OK); assert(qm_ui_is_editing());
        assert(qm_ui_keyboard_text("simulated-name")); qm_ui_keyboard_save();
        assert(s_keys.present == 1 && s_core.view.running);
        qm_ui_key(QM_KEY_DOWN); qm_ui_key(QM_KEY_OK);
        assert(qm_ui_keyboard_text("simulated-token")); qm_ui_keyboard_save();
        assert(qm_credentials_sites(s_keys.present) == 1);
      } else if (scenario == 9) {
        qm_ui_key(QM_KEY_LEFT); qm_ui_key(QM_KEY_BACK); assert(s_keys.present == 3);
        qm_ui_key(QM_KEY_LEFT); qm_ui_key(QM_KEY_OK); assert(s_keys.present == 1);
        assert(s_core.view.observations > paused_count && s_core.view.alert_count > 0);
        qm_ui_open_page(QM_PAGE_WARDRIVE); qm_ui_key(QM_KEY_OK); qm_ui_key(QM_KEY_BACK);
        assert(s_core.view.running); qm_ui_key(QM_KEY_OK); qm_ui_key(QM_KEY_OK);
        assert(!s_core.view.running && !s_store.failed);
      }
      scenario++; scenario_time = now;
    }
    if (upload_exercise && started) {
      if (scenario == 0 && now - scenario_time >= 1600) {
        assert(s_core.view.rows_saved > 0); action(QM_ACTION_STOP);
        assert(!s_store.failed); action(QM_ACTION_START); assert(s_core.view.running);
        qm_ui_open_page(QM_PAGE_LOGS); assert(s_upload.count > 0);
        qm_ui_key(QM_KEY_OK); assert(qm_ui_page() == QM_PAGE_UPLOAD);
        qm_ui_key(QM_KEY_OK); qm_ui_key(QM_KEY_OK); assert(s_upload.busy);
        scenario = 1; paused_count = s_core.view.observations; scenario_time = now;
      } else if (scenario >= 1 && scenario <= 8 && !s_upload.busy && now - scenario_time >= 1600) {
        assert(s_core.view.running && s_core.view.observations > paused_count);
        if (scenario <= 3) assert(s_upload.upload.state == QM_UPLOAD_ACCEPTED);
        else if (scenario <= 7) {
          const unsigned errors[] = {QM_UPLOAD_AUTH, QM_UPLOAD_RATE, QM_UPLOAD_NETWORK, QM_UPLOAD_REPLY};
          assert(s_upload.upload.state == QM_UPLOAD_FAILED && s_upload.upload.error == errors[scenario - 4]);
        } else assert(s_upload.upload.state == QM_UPLOAD_CANCELLED);
        paused_count = s_core.view.observations; scenario_time = now; scenario++;
        if (scenario <= 8) {
          s_upload_fixture = scenario <= 3 ? 0 : scenario - 3;
          assert(upload_action(QM_UPLOAD_START_ACTION, s_upload.logs[0].id, (scenario - 1) % QM_SITE_COUNT));
          if (scenario == 8) upload_action(QM_UPLOAD_CANCEL_ACTION, 0, 0);
          qm_ui_key(QM_KEY_BACK); assert(qm_ui_page() == QM_PAGE_LOGS && s_core.view.running);
          qm_ui_key(QM_KEY_OK);
        } else { assert(s_core.view.alert_count > 0); qm_ui_open_page(QM_PAGE_WARDRIVE); }
      }
    }
    if(!console_test||now>=s_console_upload_hold_until)upload_tick(now);
    if (radio_exercise && stock && started) {
      if(now>14000&&!radio_faulted){radio_faulted=true;radio_fault_observations=s_core.view.observations;radio_fault_alerts=s_core.view.alert_count;s_core.view.sdr.state=QM_RECEIVER_ERROR;snprintf(s_core.view.sdr.message,sizeof(s_core.view.sdr.message),"USB disconnected / simulated");}
      if(now>17000&&!radio_restarted){assert(s_core.view.observations>radio_fault_observations&&s_core.view.alert_count>radio_fault_alerts);radio_restarted=true;action(QM_ACTION_SDR);}

      if (now > 16000) qm_ui_open_page(QM_PAGE_RECON);
      else if (now > 12500) qm_ui_open_page(QM_PAGE_SDR);
      else if (now > 10500) qm_ui_open_page(QM_PAGE_HOME);
      else if (now > 8500) qm_ui_open_page(QM_PAGE_LORA);
      else qm_ui_open_page(QM_PAGE_RADIO);
    }
    if (radio_exercise && now>10000 && s_core.view.sdr.mode==0) {
      if (stock) qm_ui_open_page(QM_PAGE_SDR); else while (qm_ui_page()!=6) qm_ui_key(QM_KEY_RIGHT);
      qm_ui_key(QM_KEY_OK); assert(s_core.view.sdr.state==QM_RECEIVER_OFF);
      qm_ui_key(QM_KEY_UP);
      if(stock){
        assert(qm_ui_page()==QM_PAGE_SDR_SETTINGS);
        qm_ui_key(QM_KEY_DOWN);qm_ui_key(QM_KEY_RIGHT);assert(s_core.view.sdr.frequency_hz==100200000);
        qm_ui_key(QM_KEY_LEFT);assert(s_core.view.sdr.frequency_hz==100100000);
        qm_ui_key(QM_KEY_DOWN);qm_ui_key(QM_KEY_OK);assert(s_core.view.sdr.tune_step_hz==1000000);
        qm_ui_key(QM_KEY_DOWN);qm_ui_key(QM_KEY_OK);assert(s_core.view.sdr.manual_gain);
        qm_ui_key(QM_KEY_DOWN);qm_ui_key(QM_KEY_OK);qm_ui_key(QM_KEY_BACK);
      }
      assert(s_core.view.sdr.mode==1);
      qm_ui_key(QM_KEY_OK); assert(s_core.view.sdr.state==QM_RECEIVER_LISTENING);
      if (stock) qm_ui_open_page(QM_PAGE_LORA); else qm_ui_key(QM_KEY_LEFT); assert(qm_ui_page()==5);
      qm_ui_key(QM_KEY_OK); assert(s_core.view.lora.state==QM_RECEIVER_OFF);
      qm_ui_key(QM_KEY_UP); qm_ui_key(QM_KEY_OK);
      assert(s_core.view.lora.state==QM_RECEIVER_LISTENING);
      if (stock) qm_ui_open_page(QM_PAGE_RADIO); else while (qm_ui_page()!=page) qm_ui_key(QM_KEY_RIGHT);
    }
    if (now-last_radio>=100) { radio_replay(now); last_radio=now; }
    if (now - last_replay >= 1000) { replay(now, step++); last_replay = now; }
    if (s_core.view.running && now - last_flush >= 3000) {
      s_core.view.storage_ok = qm_storage_flush(&s_store); last_flush = now;
    }
    qm_core_tick(&s_core, now);
    qm_snapshot_t rendered=s_core.view;
    if (stock && !rendered.running) rendered.has_fix = rendered.gps_online = false;
    if (review_state) {
      if (!strcmp(review_state,"paused")) rendered.paused=true;
      else if (!strcmp(review_state,"saving")) rendered.finishing=true;
      else if (!strcmp(review_state,"storage-error")) { rendered.storage_ok=false; rendered.running=false; strcpy(rendered.message,"Write failed - check SD card"); }
      else if (!strcmp(review_state,"radio-error")) rendered.ble_ok=false;
      else if (!strcmp(review_state,"capacity")) { rendered.wifi_unique=rendered.ble_unique=2048; rendered.saturated=true; }
      else {
        rendered.alerts_count=1; rendered.alerts[0].id=1;
        rendered.alerts[0].observation.source=QM_BLE;
        rendered.alerts[0].match.category=2; rendered.alerts[0].match.confidence=2;
        strcpy(rendered.alerts[0].observation.name,"Long device identity for layout");
        strcpy(rendered.alerts[0].match.reason,"Manufacturer and service evidence match. Received names and identifiers remain unverified.");
        rendered.quiet=true; rendered.quiet_until_ms=now+590000;
      }
    }
    qm_ui_update(&rendered, now); lv_timer_handler();
    if (s_dirty) {
      SDL_UpdateTexture(texture, NULL, s_pixels, QM_SIM_WIDTH * 2);
      SDL_RenderClear(renderer); SDL_RenderCopy(renderer, texture, NULL, NULL); SDL_RenderPresent(renderer);
      s_dirty = false;
    }
    if (shot && !shot_done && shot_ms && now >= shot_ms) { snapshot(shot); shot_done = true; }
    if (run_ms && now >= run_ms) running = false;
    if (console_test && s_console_step==10) running = false;
    SDL_Delay(5);
  }
  if (shot && !shot_done) snapshot(shot);
  if (radio_exercise) {
    if(stock) assert(radio_faulted&&radio_restarted);
    bool positioned=false;for(unsigned i=0;i<s_core.view.sdr.aircraft_count;i++)positioned|=s_core.view.sdr.aircraft[i].has_position;
    assert(positioned);
    assert(s_core.view.sdr.messages>0 && s_core.view.sdr.aircraft_count==2 && s_core.view.lora.packets>=2);
    if (stock) qm_ui_open_page(QM_PAGE_SDR);
    else while (qm_ui_page()!=6) qm_ui_key(QM_KEY_RIGHT);
    qm_ui_key(QM_KEY_OK);
    assert(s_core.view.sdr.state==QM_RECEIVER_OFF);
    if (stock) qm_ui_open_page(QM_PAGE_LORA); else qm_ui_key(QM_KEY_LEFT);
    qm_ui_key(QM_KEY_OK); assert(s_core.view.lora.state==QM_RECEIVER_OFF);
    puts("PASS: stock receiver navigation, LoRa and ADS-B logging, spectrum replay, USB loss/retry with continuing observations and alerts");
  }
  if(biscuit_demo){assert(s_biscuit.assigned&&s_node_view.sent&&!s_node_view.persisted);}
  if(biscuit_exercise){assert(scenario==6);puts("PASS: Biscuit protocol simulator discovery, pairing, waiting, Wi-Fi plan, reporting, navigation, stop/resume/release, local wardrive and alerts after node exit");}
  if (s_upload.busy) upload_finish(QM_UPLOAD_CANCELLED, QM_UPLOAD_OK);
  if(console_test)assert(s_console_step==10);
  if (s_core.view.running) {s_caller=s_drive_owner;action(QM_ACTION_STOP);s_caller=QUARTERMASTER_OWNER_NATIVE;}
  if (upload_exercise) { assert(scenario == 9); puts("PASS: saved log selection, three simulated service receipts, auth/rate/network/reply failures, cancellation; capture and alerts remained active"); }
  if (home_exercise) { assert(scenario >= 10); puts("PASS: eight home destinations, background observations/alerts, masked key setup/removal, save/cancel"); }
  if (exercise) { assert(scenario==5); puts("PASS: GUI start, quiet, pause/resume, save confirmation/cancel, drive pages, GPS baud, second session"); }
  printf("observations=%lu located_rows=%lu alerts=%lu storage=%s\n", (unsigned long)s_core.view.observations,
    (unsigned long)s_core.view.rows_saved, (unsigned long)s_core.view.alert_count, s_core.view.storage_ok ? "ok" : "failed");
  qm_ui_deinit();
  if (s_audio) SDL_CloseAudioDevice(s_audio);
  SDL_DestroyTexture(texture); SDL_DestroyRenderer(renderer); SDL_DestroyWindow(window); SDL_Quit();
  return s_core.view.storage_errors ? 1 : 0;
}
