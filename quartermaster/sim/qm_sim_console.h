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

#ifndef QM_SIM_CONSOLE_H
#define QM_SIM_CONSOLE_H

/* Internal implementation included by qm_sim.c; parser/dispatcher are production code. */
void *heap_caps_malloc(size_t size,unsigned caps){(void)caps;return malloc(size);}
int64_t esp_timer_get_time(void){return (int64_t)SDL_GetTicks()*1000;}
bool quartermaster_service_active(void){return s_core.view.running;}
quartermaster_owner_t quartermaster_service_owner(void){return s_drive_owner;}
void quartermaster_service_snapshot(qm_snapshot_t *out){*out=s_core.view;out->gps_baud=s_core.config.gps_baud;}
void quartermaster_radio_snapshot(qm_snapshot_t *out){out->lora=s_core.view.lora;out->sdr=s_core.view.sdr;}
void quartermaster_service_keepalive(void){s_console_companion_polls++;}
void quartermaster_upload_keepalive(void){s_console_companion_polls++;}
void quartermaster_radio_keepalive(void){s_console_companion_polls++;}
void quartermaster_node_keepalive(void){s_console_companion_polls++;}
void quartermaster_service_disconnect(void){
 if(s_core.view.running&&s_drive_owner==QUARTERMASTER_OWNER_COMPANION)quartermaster_service_control(s_drive_owner,QUARTERMASTER_STOP);
}
esp_err_t quartermaster_service_start(quartermaster_owner_t owner){
 if(!quartermaster_owner_valid(owner))return ESP_ERR_INVALID_ARG;
 if(s_core.view.running||s_node_view.active)return ESP_ERR_INVALID_STATE;
 s_caller=owner;action(QM_ACTION_START);s_caller=QUARTERMASTER_OWNER_NATIVE;
 return s_core.view.running?ESP_OK:ESP_FAIL;
}
esp_err_t quartermaster_service_control(quartermaster_owner_t owner,quartermaster_control_t control){
 if(!quartermaster_owner_valid(owner)||control>=QUARTERMASTER_CONTROL_COUNT)return ESP_ERR_INVALID_ARG;
 if(s_core.view.running&&(s_drive_owner!=owner||control==QUARTERMASTER_BAUD))return ESP_ERR_INVALID_STATE;
 s_caller=owner;
 if(control==QUARTERMASTER_STOP)action(QM_ACTION_STOP);
 else if(control==QUARTERMASTER_PAUSE)action(QM_ACTION_PAUSE);
 else if(control==QUARTERMASTER_QUIET)action(QM_ACTION_QUIET);
 else if(control==QUARTERMASTER_BAUD)action(QM_ACTION_BAUD);
 else if(control==QUARTERMASTER_PAUSE_ON||control==QUARTERMASTER_PAUSE_OFF)s_core.view.paused=control==QUARTERMASTER_PAUSE_ON;
 else {s_core.view.quiet=control==QUARTERMASTER_QUIET_ON;s_core.view.quiet_until_ms=s_core.view.quiet?SDL_GetTicks()+600000:0;}
 s_caller=QUARTERMASTER_OWNER_NATIVE;return ESP_OK;
}
unsigned quartermaster_preferences_theme(void){return s_saved_theme;}
esp_err_t quartermaster_preferences_set_theme(unsigned theme){return save_theme(theme)?ESP_OK:ESP_ERR_INVALID_ARG;}
esp_err_t quartermaster_preferences_status(qm_credentials_status_t *out){*out=s_keys;return ESP_OK;}
esp_err_t quartermaster_preferences_set(qm_credential_t field,const char *value,size_t length){return save_key(field,value,length)?ESP_OK:ESP_ERR_INVALID_ARG;}
void quartermaster_upload_snapshot(qm_upload_view_t *out){*out=s_upload;}
static esp_err_t console_upload(quartermaster_owner_t owner,qm_upload_action_t kind,uint32_t id,unsigned site){
 if(!quartermaster_owner_valid(owner))return ESP_ERR_INVALID_ARG;
 if(s_upload.busy&&(kind!=QM_UPLOAD_CANCEL_ACTION||s_upload.owner!=owner))return ESP_ERR_INVALID_STATE;
 s_caller=owner;bool ok=upload_action(kind,id,site);s_caller=QUARTERMASTER_OWNER_NATIVE;return ok?ESP_OK:ESP_ERR_INVALID_STATE;
}
esp_err_t quartermaster_upload_list(quartermaster_owner_t owner,uint32_t after){return console_upload(owner,QM_UPLOAD_LIST_ACTION,after,0);}
esp_err_t quartermaster_upload_start(quartermaster_owner_t owner,uint32_t id,qm_site_t site){return console_upload(owner,QM_UPLOAD_START_ACTION,id,site);}
esp_err_t quartermaster_upload_cancel(quartermaster_owner_t owner){return console_upload(owner,QM_UPLOAD_CANCEL_ACTION,0,0);}
quartermaster_owner_t quartermaster_radio_owner(bool sdr){
 return (sdr?s_core.view.sdr.state:s_core.view.lora.state)==QM_RECEIVER_OFF?QUARTERMASTER_OWNER_NONE:s_receiver_owner[sdr];
}
esp_err_t quartermaster_radio_control(quartermaster_owner_t owner,quartermaster_radio_control_t control){
 if(!quartermaster_owner_valid(owner)||control>=QUARTERMASTER_RADIO_CONTROL_COUNT)return ESP_ERR_INVALID_ARG;
 bool sdr=control>=QUARTERMASTER_SDR_START;
 quartermaster_owner_t current=quartermaster_radio_owner(sdr);
 bool stop=control==QUARTERMASTER_SDR_STOP||control==QUARTERMASTER_LORA_STOP;
 if(current!=QUARTERMASTER_OWNER_NONE&&(!stop||current!=owner))return ESP_ERR_INVALID_STATE;
 s_caller=owner;
 if(stop){if(sdr)s_core.view.sdr.state=QM_RECEIVER_OFF;else s_core.view.lora.state=QM_RECEIVER_OFF;}
 else {
  static const qm_action_t actions[]={QM_ACTION_LORA,QM_ACTION_LORA,QM_ACTION_LORA_PROFILE,QM_ACTION_SDR,QM_ACTION_SDR,QM_ACTION_SDR_MODE,QM_ACTION_SDR_TUNE,QM_ACTION_SDR_DOWN,QM_ACTION_SDR_UP,QM_ACTION_SDR_STEP,QM_ACTION_SDR_GAIN};
  action(actions[control]);
 }
 s_caller=QUARTERMASTER_OWNER_NATIVE;return ESP_OK;
}
void quartermaster_radio_cancel(quartermaster_owner_t owner){for(unsigned i=0;i<2;i++)if(quartermaster_radio_owner(i)==owner)quartermaster_radio_control(owner,i?QUARTERMASTER_SDR_STOP:QUARTERMASTER_LORA_STOP);}
void quartermaster_node_snapshot(qm_node_view_t *out){*out=s_node_view;out->owner=out->active?s_node_owner:QUARTERMASTER_OWNER_NONE;}
esp_err_t quartermaster_node_control(quartermaster_owner_t owner,unsigned kind,unsigned value){
 if(!quartermaster_owner_valid(owner))return ESP_ERR_INVALID_ARG;
 if(s_node_view.active&&s_node_owner!=owner)return ESP_ERR_INVALID_STATE;
 s_caller=owner;bool ok=node_action(kind,value);s_caller=QUARTERMASTER_OWNER_NATIVE;return ok?ESP_OK:ESP_ERR_INVALID_STATE;
}
void quartermaster_node_cancel(quartermaster_owner_t owner){if(s_node_view.active&&s_node_owner==owner)quartermaster_node_control(owner,QM_NODE_STOP,0);}

static int console_execute(char *line){
 /* Match ESP console's double-quoted tokens and backslash escapes. */
 char *argv[8],*read=line,*write=line;int argc=0;
 while(*read){
  while(*read==' '||*read=='\t'||*read=='\r'||*read=='\n')read++;
  if(!*read)break;
  if(argc==8)return 1;
  argv[argc++]=write;bool quote=false;
  while(*read){
   if(*read=='"'){quote=!quote;read++;continue;}
   if(!quote&&(*read==' '||*read=='\t'||*read=='\r'||*read=='\n'))break;
   if(*read=='\\'){read++;if(!*read)return 1;}
   *write++=*read++;
  }
  if(quote)return 1;
  if(*read)read++;
  *write++=0;
 }
 qm_console_request_t request;
 if(!qm_console_parse(argc,argv,&request)){puts("Invalid Quartermaster arguments. Use: quartermaster help");return 1;}
 if(request.help){fputs(qm_console_help(),stdout);return 0;}
 if(request.open){qm_ui_open_page(QM_PAGE_HOME);return 0;}
 uint8_t response[QUARTERMASTER_REPLY_BYTES];uint16_t length=0;
 uint8_t result=quartermaster_command_handle(QUARTERMASTER_OWNER_CONSOLE,request.control?SPI_ID_HOST_QUARTERMASTER_CONTROL:SPI_ID_HOST_QUARTERMASTER_STATUS,request.payload,request.length,response,sizeof(response),&length);
 qm_credentials_wipe(&request,sizeof(request));
 if(result==SPI_STATUS_OK)puts((const char *)response);
 else printf("Quartermaster request status=%u; check status before retrying.\n",result);
 fflush(stdout);return result==SPI_STATUS_OK?0:1;
}
static int console_line(const char *text){char line[512];if(strlen(text)>=sizeof(line))return 1;strcpy(line,text);int result=console_execute(line);qm_credentials_wipe(line,sizeof(line));return result;}
static void console_begin(void){
#ifdef _WIN32
 if(!GetConsoleWindow()){AllocConsole();freopen("CONIN$","r",stdin);freopen("CONOUT$","w",stdout);freopen("CONOUT$","w",stderr);}
#endif
 puts("Quartermaster simulator console. Synthetic radio/GPS/uploads only.");fputs(qm_console_help(),stdout);fputs("highboy> ",stdout);fflush(stdout);
}
static void console_input(int c,bool echo){
 static char line[512];static size_t used;static bool discard;
  if(c==3){qm_credentials_wipe(line,sizeof(line));used=0;discard=false;fputs("\nhighboy> ",stdout);return;}
  if(c=='\r'||c=='\n'){
   if(echo)putchar('\n');line[used]=0;if(discard)puts("Command exceeds 511 bytes or contains unsupported input; not executed.");else if(used)console_execute(line);
   qm_credentials_wipe(line,sizeof(line));used=0;discard=false;fputs("highboy> ",stdout);
  }else if((c==8||c==127)&&used){used--;if(echo)fputs("\b \b",stdout);}
  else if((c>=32&&c<=126)||c=='\t'){if(used+1<sizeof(line)){line[used++]=(char)c;if(echo)putchar(c);}else discard=true;}
  else discard=true;
}
static void console_poll(void){
#ifdef _WIN32
 for(unsigned i=0;i<64&&_kbhit();i++){
  int c=_getch();if(c==0||c==224){if(_kbhit())(void)_getch();continue;}
  console_input(c,true);
 }
#else
 fd_set ready;FD_ZERO(&ready);FD_SET(STDIN_FILENO,&ready);struct timeval timeout={0,0};
 if(select(STDIN_FILENO+1,&ready,NULL,NULL,&timeout)>0){unsigned char input[64];ssize_t count=read(STDIN_FILENO,input,sizeof(input));for(ssize_t i=0;i<count;i++)console_input(input[i],false);qm_credentials_wipe(input,sizeof(input));}
#endif
 fflush(stdout);
}
static unsigned s_console_step;
static uint32_t s_console_observations,s_console_alerts;
static uint32_t s_console_transition_ms,s_console_upload_hold_until;
static void console_exercise(uint32_t now){
 static const uint32_t delay[]={6000,2000,2000,2000,1000,2000,2000,2000,2000,3000};
 if(s_console_step>=10||now-s_console_transition_ms<delay[s_console_step])return;
 switch(s_console_step){
  case 0:assert(!console_line("quartermaster start")&&s_drive_owner==QUARTERMASTER_OWNER_CONSOLE);break;
  case 1:{
   assert(!console_line("quartermaster status")&&s_core.view.observations&&s_core.view.alert_count);
   assert(console_line("quartermaster \"stop")==1);
   const char status[]="quartermaster\tstatus\n";
   for(size_t i=0;i<sizeof(status)-1;i++)console_input(status[i],false);
   for(unsigned i=0;i<512;i++)console_input(' ',false);
   const char stop[]="quartermaster stop\n";
   for(size_t i=0;i<sizeof(stop)-1;i++)console_input(stop[i],false);
   assert(s_core.view.running);
   s_console_observations=s_core.view.observations;s_console_alerts=s_core.view.alert_count;qm_ui_open_page(QM_PAGE_SETTINGS);break;
  }
  case 2:
   assert(s_core.view.observations>s_console_observations&&s_core.view.alert_count>s_console_alerts);
   assert(!console_line("quartermaster keys set wigle-name test"));assert(!console_line("quartermaster keys set wigle-token synthetic"));
   assert(!console_line("quartermaster theme light"));assert(!console_line("quartermaster alerts 1"));
   action(QM_ACTION_STOP);quartermaster_service_disconnect();assert(s_core.view.running);break;
  case 3:assert(!console_line("quartermaster pause"));assert(!console_line("quartermaster pause")&&s_core.view.paused);break;
  case 4:assert(!console_line("quartermaster resume"));assert(!console_line("quartermaster resume")&&!s_core.view.paused);break;
  case 5:assert(!console_line("quartermaster lora start"));assert(!console_line("quartermaster sdr mode"));assert(!console_line("quartermaster sdr start"));qm_ui_open_page(QM_PAGE_RADIO);break;
  case 6:{
   assert(!console_line("quartermaster stop"));assert(!console_line("quartermaster start"));assert(!console_line("quartermaster logs"));assert(s_upload.count);
   char line[80];snprintf(line,sizeof(line),"quartermaster upload start wigle %lu",(unsigned long)s_upload.logs[0].id);assert(!console_line(line));
   /* Deliberately finish after the old absolute node-test deadline. */
   s_console_upload_hold_until=now+6000;
   assert(quartermaster_upload_cancel(QUARTERMASTER_OWNER_COMPANION)==ESP_ERR_INVALID_STATE&&s_core.view.running);break;
  }
  case 7:
   if(s_upload.busy)return;
   assert(s_upload.upload.state==QM_UPLOAD_ACCEPTED&&!s_upload.busy&&s_core.view.observations);
   assert(!console_line("quartermaster lora stop"));assert(!console_line("quartermaster sdr stop"));assert(!console_line("quartermaster stop"));
   assert(!console_line("quartermaster node start biscuit"));
   const char manager[]="encrypt=0;nodecfg=1";sim_manager_frame(2,manager,sizeof(manager)-1);sim_node_tick(now);
   assert(!console_line("quartermaster node pair 1"));s_manager_running=true;sim_manager_role();qm_ui_open_page(QM_PAGE_HOME);break;
  case 8:if(!s_node_view.sent)return;assert(!console_line("quartermaster node status"));assert(!console_line("quartermaster node stop"));assert(!console_line("quartermaster start"));break;
  case 9:assert(s_core.view.observations&&s_core.view.alert_count&&!s_console_companion_polls);assert(!console_line("quartermaster stop"));puts("PASS: production console parser/dispatcher, background drive/alerts, ownership, idempotent pause, upload, receivers, node and return to drive");break;
 }
 s_console_transition_ms=now;s_console_step++;
}
#endif
