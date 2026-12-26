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
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include PRODUCTION_SOURCE
#define TAG fixture_host_auth_tag
#include HOST_AUTH_SOURCE
#undef TAG
#define TAG fixture_console_tag
#define s_ticket fixture_console_ticket
#define status fixture_console_status
#include CONSOLE_AUTH_SOURCE
#undef status
#undef s_ticket
#undef TAG

static pthread_t thread;
static pthread_mutex_t step_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t step_condition=PTHREAD_COND_INITIALIZER;
static unsigned iterations,permits;
static bool done;
static void (*task_function)(void *);
static atomic_llong now_us;
static bool fail_task,fail_heap,usb_connected,native_route,usb_transport;
static esp_err_t power_error,open_error,usb_error,mux_error,grant_error,account_error,connection_error;
static unsigned release_errors,usb_close_errors,mux_close_errors,grant_release_errors;
static unsigned power_holds,vaults,grants,usbs,closes,hotps,adds;
static res_request_t saved_grant;
static auth_fido_hooks_t fido_hooks;
static ctaphid_packet_t incoming[8],outgoing[16];
static unsigned rx_count,rx_offset,tx_count;
static bool has_account=true,needs_presence;
static auth_fido_presence_t presence_result;
static uint32_t last_id;
static char added_uri[AUTH_SERVICE_TEXT_MAX+1];
static int fake_vault,fake_fido;
static unsigned passwords,backups,erases;
static int (*console_handler)(int,char **);
esp_err_t esp_console_cmd_register(const esp_console_cmd_t *cmd){assert(!strcmp(cmd->command,"auth")&&cmd->help);console_handler=cmd->func;return ESP_OK;}
esp_err_t auth_vault_probe(bool *present){*present=true;return ESP_OK;}
esp_err_t auth_vault_change_password(auth_vault_t *vault,const char *password,const auth_crypto_progress_t *progress){assert(vault&&!strcmp(password,"password2")&&progress);++passwords;return account_error;}
esp_err_t auth_vault_backup(auth_vault_t *vault,const char *name){assert(vault&&!strcmp(name,"fixture"));++backups;return account_error;}
esp_err_t auth_vault_erase(auth_vault_t *vault){assert(vault);++erases;return account_error;}
static int console(const char *line){char copy[256];assert(strlen(line)<sizeof(copy));strcpy(copy,line);char *args[8];int count=0;for(char *word=strtok(copy," ");word;word=strtok(NULL," ")){assert(count<8);args[count++]=word;}return console_handler(count,args);}
_Thread_local unsigned fixture_critical_depth;
static unsigned opening_steps=1,opening_checkpoints,ready_notifications;
static bool cancel_on_open_return;

const char *esp_err_to_name(esp_err_t error){(void)error;return "fixture";}
int64_t esp_timer_get_time(void){return atomic_load(&now_us);}
static void *task_entry(void *argument){task_function(argument);assert(false);return NULL;}
int xTaskCreatePinnedToCore(void (*fn)(void *),const char *name,unsigned stack,void *arg,
 unsigned priority,TaskHandle_t *handle,unsigned core){
 assert(!strcmp(name,"authenticator")&&stack==16384&&priority==SYS_PRIO_BACKGROUND_LO&&core==SYS_CORE_RADIO&&!handle);
 if(fail_task)return 0;task_function=fn;done=false;iterations=permits=0;
 assert(!pthread_create(&thread,NULL,task_entry,arg));return pdPASS;
}
void vTaskDelay(unsigned ticks){
 assert(!fixture_critical_depth&&(ticks==1||ticks==10||ticks==100));atomic_fetch_add(&now_us,(long long)ticks*1000);
 assert(!pthread_mutex_lock(&step_lock));++iterations;assert(!pthread_cond_broadcast(&step_condition));
 while(!permits)assert(!pthread_cond_wait(&step_condition,&step_lock));--permits;
 assert(!pthread_mutex_unlock(&step_lock));
}
void vTaskDelete(TaskHandle_t task){assert(!task);pthread_mutex_lock(&step_lock);done=true;pthread_cond_broadcast(&step_condition);pthread_mutex_unlock(&step_lock);pthread_exit(NULL);}
unsigned uxTaskGetStackHighWaterMark(TaskHandle_t task){assert(!task&&!fixture_critical_depth);return 4096;}
void *heap_caps_calloc(size_t n,size_t size,unsigned caps){assert(caps==3);return fail_heap?NULL:calloc(n,size);}
void auth_crypto_wipe(void *p,size_t n){memset(p,0,n);}
int psa_crypto_init(void){return PSA_SUCCESS;}
void led_signal_info(void){if(s_snapshot.phase==AUTH_SERVICE_READY)++ready_notifications;} void led_signal_warning(void){} void led_signal_error(void){}
esp_err_t power_manager_no_sleep_acquire(void){if(power_error)return power_error;++power_holds;return ESP_OK;}
esp_err_t power_manager_no_sleep_release(void){assert(power_holds);if(release_errors){--release_errors;return ESP_FAIL;}--power_holds;return ESP_OK;}
esp_err_t auth_vault_open_with_progress(const char *password,bool create,const auth_crypto_progress_t *progress,auth_vault_t **out){
 assert(password&&!strcmp(password,"password1")&&progress&&progress->checkpoint&&!fixture_critical_depth);
 (void)create;if(open_error)return open_error;opening_checkpoints=0;
 for(unsigned index=0;index<opening_steps;++index){
  ++opening_checkpoints;esp_err_t result=progress->checkpoint(progress->context);if(result!=ESP_OK)return result;
 }
 if(cancel_on_open_return)assert(auth_service_close(auth_service_ticket())==ESP_OK);
 ++vaults;*out=(void *)&fake_vault;return ESP_OK;
}
void auth_vault_close(auth_vault_t *vault){if(vault){assert(vault==(void *)&fake_vault&&vaults);--vaults;++closes;}}
esp_err_t auth_accounts_next(auth_vault_t *vault,uint32_t after,auth_accounts_entry_t *out){assert(vault);memset(out,0,sizeof(*out));if(!has_account||after>=4)return ESP_ERR_NOT_FOUND;*out=(auth_accounts_entry_t){.id=4,.type=AUTH_OTP_TOTP,.digits=6,.period=30};strcpy(out->label,"fixture");return ESP_OK;}
esp_err_t auth_accounts_previous(auth_vault_t *vault,uint32_t before,auth_accounts_entry_t *out){
 last_id=before;memset(out,0,sizeof(*out));if(before!=0&&before<=4)return ESP_ERR_NOT_FOUND;
 return auth_accounts_next(vault,0,out);
}
esp_err_t auth_accounts_add(auth_vault_t *vault,const char *uri,uint32_t *id){assert(vault);++adds;strcpy(added_uri,uri);*id=4;return account_error;}
esp_err_t auth_accounts_delete(auth_vault_t *vault,uint32_t id){assert(vault&&id==4);has_account=false;return ESP_OK;}
esp_err_t auth_accounts_code(auth_vault_t *vault,uint32_t id,uint64_t utc,bool synced,bool advance,char out[AUTH_OTP_CODE_SIZE],uint32_t *left){assert(vault&&id==4&&utc==1900000000&&synced);last_id=id;if(advance)++hotps;if(account_error)return account_error;strcpy(out,"123456");*left=20;return ESP_OK;}
time_t sys_time_now(void){return 1900000000;}
sys_time_state_t sys_time_state(void){return SYS_TIME_STATE_SYNCED;}
esp_err_t resource_acquire(const res_request_t *request,res_handle_t *out){assert(request->id==RES_HID_USB);if(grant_error)return grant_error;saved_grant=*request;++grants;*out=1;return ESP_OK;}
esp_err_t resource_release(res_handle_t handle){assert(handle==1&&grants);if(grant_release_errors){--grant_release_errors;return ESP_FAIL;}--grants;return ESP_OK;}
esp_err_t auth_fido_open(auth_vault_t *vault,const auth_fido_hooks_t *hooks,auth_fido_t **out){assert(vault);fido_hooks=*hooks;*out=(void *)&fake_fido;return ESP_OK;}
void auth_fido_close(auth_fido_t *fido){assert(!fido||fido==(void *)&fake_fido);}
esp_err_t auth_fido_request(auth_fido_t *fido,const uint8_t *request,size_t size,uint8_t *out,size_t capacity,size_t *out_size){
 assert(fido&&request&&size&&capacity>=1);if(needs_presence)presence_result=fido_hooks.presence(fido_hooks.context);out[0]=0;*out_size=1;return ESP_OK;
}
esp_err_t busb_auth_open(void){if(usb_error)return usb_error;++usbs;return ESP_OK;}
esp_err_t busb_auth_close(void){assert(usbs);if(usb_close_errors){--usb_close_errors;return ESP_FAIL;}--usbs;return ESP_OK;}
esp_err_t busb_auth_receive(uint8_t *out){assert(usbs);if(rx_offset==rx_count)return ESP_ERR_NOT_FOUND;memcpy(out,&incoming[rx_offset++],64);return ESP_OK;}
esp_err_t busb_auth_send(const uint8_t *packet){assert(usbs&&tx_count<16);memcpy(&outgoing[tx_count++],packet,64);return ESP_OK;}
esp_err_t busb_auth_connection(bool *out){*out=usb_connected;return connection_error;}
bool usb_mux_is_native(void){return native_route;}
esp_err_t usb_mux_set_native(bool value){if(mux_error&&value)return mux_error;if(!value&&mux_close_errors){--mux_close_errors;return ESP_FAIL;}native_route=value;return ESP_OK;}
bool host_link_is_usb_transport(void){return usb_transport;}
static void settle(void){pthread_mutex_lock(&step_lock);while(!iterations&&!done)pthread_cond_wait(&step_condition,&step_lock);pthread_mutex_unlock(&step_lock);}
static void step(void){pthread_mutex_lock(&step_lock);assert(!done);unsigned target=iterations+1;++permits;pthread_cond_broadcast(&step_condition);while(iterations<target&&!done)pthread_cond_wait(&step_condition,&step_lock);pthread_mutex_unlock(&step_lock);}
static auth_service_snapshot_t view(uint32_t ticket){auth_service_snapshot_t value;assert(auth_service_snapshot(ticket,&value)==ESP_OK);return value;}
static uint32_t start(auth_service_owner_t owner){uint32_t ticket=0;assert(auth_service_open(owner,"password1",false,&ticket)==ESP_OK&&ticket);settle();for(unsigned index=0;!done&&view(ticket).phase==AUTH_SERVICE_OPENING;++index){assert(index<opening_steps);step();}assert(view(ticket).phase==AUTH_SERVICE_READY);return ticket;}
static void finish(uint32_t ticket){assert(auth_service_close(ticket)==ESP_OK);while(!done)step();assert(!pthread_join(thread,NULL));assert(view(ticket).phase==AUTH_SERVICE_LOCKED&&!power_holds&&!grants&&!usbs&&!vaults);assert(!auth_service_ticket());}
static void packet(uint32_t cid,uint8_t command,const uint8_t *data,size_t size){assert(size<=57);rx_count=1;rx_offset=0;ctaphid_create_init_packet(&incoming[0],cid,command,size);if(size)memcpy(incoming[0].pkt.init.payload,data,size);}
int main(void){
 uint32_t ticket=99,other=0;auth_service_snapshot_t value;
 assert(auth_service_open(AUTH_SERVICE_NATIVE,"short",false,&ticket)==ESP_ERR_INVALID_ARG&&ticket==0);
 fail_heap=true;assert(auth_service_open(AUTH_SERVICE_NATIVE,"password1",false,&ticket)==ESP_ERR_NO_MEM&&!auth_service_ticket());fail_heap=false;
 fail_task=true;assert(auth_service_open(AUTH_SERVICE_NATIVE,"password1",false,&ticket)==ESP_ERR_NO_MEM&&!auth_service_ticket());fail_task=false;
 for(unsigned fault=0;fault<2;fault++){
  if(fault==0)power_error=ESP_FAIL;else open_error=ESP_FAIL;
  assert(auth_service_open(AUTH_SERVICE_NATIVE,"password1",false,&ticket)==ESP_OK);settle();assert(done);pthread_join(thread,NULL);
  assert(!auth_service_ticket()&&!power_holds&&!vaults);power_error=open_error=ESP_OK;
 }
 opening_steps=4;
 for(unsigned owner=AUTH_SERVICE_NATIVE;owner<AUTH_SERVICE_OWNER_COUNT;++owner){
  unsigned ready_before=ready_notifications;
  assert(auth_service_open(owner,"password1",false,&ticket)==ESP_OK);settle();
  assert(view(ticket).phase==AUTH_SERVICE_OPENING&&view(ticket).is_busy&&opening_checkpoints==1);
  assert(auth_service_open(owner,"password1",false,&other)==ESP_ERR_INVALID_STATE);
  assert(auth_service_submit(ticket,AUTH_SERVICE_HOTP,4,NULL)==ESP_ERR_INVALID_STATE);
  if(owner!=AUTH_SERVICE_COMPANION)assert(auth_service_close(ticket)==ESP_OK);else auth_service_disconnect();
  step();assert(done);pthread_join(thread,NULL);
  assert(!auth_service_ticket()&&!power_holds&&!vaults&&opening_checkpoints==1&&ready_notifications==ready_before);
 }
 assert(auth_service_open(AUTH_SERVICE_COMPANION,"password1",false,&ticket)==ESP_OK);settle();
 atomic_fetch_add(&now_us,31000000);step();assert(done);pthread_join(thread,NULL);
 assert(!auth_service_ticket()&&!power_holds&&!vaults&&opening_checkpoints==1);
 cancel_on_open_return=true;unsigned ready_before=ready_notifications;
 assert(auth_service_open(AUTH_SERVICE_NATIVE,"password1",false,&ticket)==ESP_OK);settle();
 while(!done)step();pthread_join(thread,NULL);
 assert(!auth_service_ticket()&&!power_holds&&!vaults&&ready_notifications==ready_before);
 cancel_on_open_return=false;
 ticket=start(AUTH_SERVICE_NATIVE);assert(opening_checkpoints==opening_steps);finish(ticket);opening_steps=1;
 ticket=start(AUTH_SERVICE_NATIVE);assert(auth_service_open(AUTH_SERVICE_NATIVE,"password1",false,&other)==ESP_ERR_INVALID_STATE);
 assert(auth_service_snapshot(ticket+1,&value)==ESP_ERR_INVALID_STATE&&value.ticket==0);
 char uri[]="copied URI";assert(auth_service_submit(ticket,AUTH_SERVICE_ADD,0,uri)==ESP_OK);memset(uri,'X',sizeof(uri)-1);
 assert(auth_service_submit(ticket,AUTH_SERVICE_ADD,0,uri)==ESP_ERR_INVALID_STATE);step();assert(adds==1&&!strcmp(added_uri,"copied URI")&&view(ticket).entry.id==4);
 assert(auth_service_submit(ticket,AUTH_SERVICE_HOTP,4,NULL)==ESP_OK);step();assert(hotps==1&&last_id==4&&!strcmp(view(ticket).code,"123456"));
 account_error=ESP_FAIL;assert(auth_service_submit(ticket,AUTH_SERVICE_HOTP,4,NULL)==ESP_OK);step();assert(hotps==2&&view(ticket).code[0]==0&&view(ticket).error==ESP_FAIL);account_error=ESP_OK;
 assert(auth_service_submit(ticket,AUTH_SERVICE_PREVIOUS,0,NULL)==ESP_OK);step();assert(last_id==0&&view(ticket).entry.id==4&&view(ticket).operation==AUTH_SERVICE_PREVIOUS);
 assert(auth_service_submit(ticket,AUTH_SERVICE_PREVIOUS,4,NULL)==ESP_OK);step();assert(last_id==4&&view(ticket).entry.id==0&&view(ticket).error==ESP_ERR_NOT_FOUND);
 assert(auth_service_submit(ticket,AUTH_SERVICE_PREVIOUS,AUTH_VAULT_RECORD_COUNT+1,NULL)==ESP_ERR_INVALID_ARG);
 for(unsigned fault=0;fault<3;fault++){
  if(fault==0)grant_error=ESP_FAIL;if(fault==1)usb_error=ESP_FAIL;if(fault==2)mux_error=ESP_FAIL;
  assert(auth_service_submit(ticket,AUTH_SERVICE_PASSKEY_START,0,NULL)==ESP_OK);step();assert(view(ticket).error==ESP_FAIL&&!usbs&&!grants&&!native_route);
  grant_error=usb_error=mux_error=ESP_OK;
 }
 assert(auth_service_submit(ticket,AUTH_SERVICE_PASSKEY_START,0,NULL)==ESP_OK);step();assert(view(ticket).is_passkey&&usbs&&grants&&native_route);
 assert(auth_service_submit(ticket,AUTH_SERVICE_CODE,4,NULL)==ESP_ERR_INVALID_STATE);
 uint8_t nonce[8]={1,2,3,4,5,6,7,8};packet(CTAPHID_BROADCAST_CID,CTAPHID_INIT,nonce,8);step();assert(tx_count==1&&outgoing[0].pkt.init.cmd==CTAPHID_INIT);
 ctaphid_init_response_payload_t initial;memcpy(&initial,outgoing[0].pkt.init.payload,sizeof(initial));assert(!memcmp(initial.nonce,nonce,8)&&initial.cid!=0);
 uint8_t echo[]={42,0,21};packet(initial.cid,CTAPHID_PING,echo,sizeof(echo));step();assert(tx_count==2&&!memcmp(outgoing[1].pkt.init.payload,echo,sizeof(echo)));
 needs_presence=true;uint8_t getinfo[]={4};packet(initial.cid,CTAPHID_CBOR,getinfo,1);step();value=view(ticket);assert(value.is_presence);
 assert(auth_service_confirm(ticket+1,value.presence_ticket,true)==ESP_ERR_INVALID_STATE);
 assert(auth_service_confirm(ticket,value.presence_ticket+1,true)==ESP_ERR_INVALID_STATE);
 assert(auth_service_confirm(ticket,value.presence_ticket,true)==ESP_OK);assert(auth_service_confirm(ticket,value.presence_ticket,true)==ESP_ERR_INVALID_STATE);step();assert(presence_result==AUTH_FIDO_ALLOW&&!view(ticket).is_presence);
 packet(initial.cid,CTAPHID_CBOR,getinfo,1);step();value=view(ticket);assert(value.is_presence);packet(initial.cid,CTAPHID_CANCEL,NULL,0);step();assert(presence_result==AUTH_FIDO_CANCEL&&!view(ticket).is_presence);
 usb_close_errors=1;mux_close_errors=1;grant_release_errors=1;release_errors=1;assert(auth_service_close(ticket)==ESP_OK);
 step();assert(view(ticket).phase==AUTH_SERVICE_CLOSING&&usbs&&grants&&power_holds);
 while(!done)step();pthread_join(thread,NULL);assert(!usbs&&!grants&&!power_holds&&!native_route);
 ticket=start(AUTH_SERVICE_NATIVE);auth_service_disconnect();step();assert(view(ticket).phase==AUTH_SERVICE_READY);
 assert(auth_service_submit(ticket,AUTH_SERVICE_PASSKEY_START,0,NULL)==ESP_OK);step();res_request_t old_grant=saved_grant;
 usb_connected=true;step();usb_connected=false;step();assert(done);pthread_join(thread,NULL);assert(!auth_service_ticket());
 ticket=start(AUTH_SERVICE_NATIVE);assert(auth_service_submit(ticket,AUTH_SERVICE_PASSKEY_START,0,NULL)==ESP_OK);step();
 connection_error=ESP_ERR_TIMEOUT;step();assert(done);pthread_join(thread,NULL);assert(view(ticket).error==ESP_ERR_TIMEOUT&&!auth_service_ticket());connection_error=ESP_OK;
 ticket=start(AUTH_SERVICE_COMPANION);old_grant.on_revoke(old_grant.user);step();assert(view(ticket).phase==AUTH_SERVICE_READY);
 atomic_fetch_add(&now_us,31000000);assert(auth_service_peek(ticket,&value)==ESP_OK);step();assert(done);pthread_join(thread,NULL);assert(!auth_service_ticket());
 uint8_t request[10]={0};memcpy(request+1,"password1",9);uint8_t output[436];uint16_t length;
 assert(host_auth_handle(SPI_ID_AUTH_OPEN,request,sizeof(request),output,3,&length)==SPI_STATUS_INVALID_ARG&&!auth_service_ticket());
 assert(host_auth_handle(SPI_ID_AUTH_OPEN,request,sizeof(request),output,sizeof(output),&length)==SPI_STATUS_OK&&length==4);memcpy(&ticket,output,4);settle();step();
 uint8_t control[9]={0};memcpy(control,&ticket,4);control[4]=AUTH_SERVICE_PREVIOUS;
 assert(host_auth_handle(SPI_ID_AUTH_CONTROL,control,9,output,sizeof(output),&length)==SPI_STATUS_OK);step();
 assert(view(ticket).operation==AUTH_SERVICE_PREVIOUS&&view(ticket).entry.id==4&&last_id==0);
 control[4]=AUTH_SERVICE_PASSKEY_START;usb_transport=true;
 assert(host_auth_handle(SPI_ID_AUTH_CONTROL,control,9,output,sizeof(output),&length)==SPI_STATUS_UNSUPPORTED&&!usbs);
 assert(host_auth_handle(SPI_ID_AUTH_STATUS,control,4,output,sizeof(output),&length)==SPI_STATUS_OK&&(output[4]&32));usb_transport=false;
 assert(host_auth_handle(SPI_ID_AUTH_CONTROL,control,9,output,435,&length)==SPI_STATUS_INVALID_ARG&&!usbs);
 assert(host_auth_handle(SPI_ID_AUTH_CONTROL,control,9,output,sizeof(output),&length)==SPI_STATUS_OK);step();assert(usbs);
 host_auth_stop();while(!done)step();pthread_join(thread,NULL);assert(!host_auth_is_active()&&!usbs&&!grants&&!power_holds);
 ticket=start(AUTH_SERVICE_NATIVE);finish(ticket);
 register_auth_commands();assert(console_handler);
 open_error=ESP_ERR_NOT_FOUND;assert(console("auth unlock password1")==0);settle();assert(done);pthread_join(thread,NULL);assert(console("auth status")!=0);open_error=ESP_OK;
 assert(console("auth help")==0&&console("auth vault")==0&&console("auth status")==0);
 for(const char **bad=(const char *[]){"auth", "auth unlock", "auth create password1", "auth create password1 nope", "auth unlock short", "auth approve", "auth password password2", "auth erase", "auth delete 4", "auth next -1", "auth previous 97", "auth code 0", "auth hotp 99999999999999", "auth next 4 extra", NULL};*bad;bad++)assert(console(*bad)!=0);
 ticket=start(AUTH_SERVICE_NATIVE);assert(console("auth lock")!=0&&console("auth unlock password1")!=0);
 assert(console("auth status")==0);atomic_fetch_add(&now_us,31000000);assert(console("auth status")==0);step();assert(done);pthread_join(thread,NULL);
 assert(console("auth create password1 --confirm")==0);settle();step();ticket=auth_service_ticket();assert(view(ticket).owner==AUTH_SERVICE_CONSOLE);
 host_auth_stop();step();assert(!done&&view(ticket).phase==AUTH_SERVICE_READY);
 assert(console("auth status")==0&&console("auth unlock password1")!=0);
 assert(console("auth add otpauth://fixture")==0);unsigned old_adds=adds;assert(console("auth add otpauth://fixture")!=0);step();assert(adds==old_adds+1);
 assert(console("auth password password2 --confirm")==0);step();assert(passwords==1&&view(ticket).operation==AUTH_SERVICE_PASSWORD);
 account_error=ESP_FAIL;assert(console("auth backup fixture")==0);step();assert(backups==1&&console("auth status")!=0);account_error=ESP_OK;
 assert(console("auth backup fixture")==0);step();assert(backups==2&&console("auth status")==0);
 usb_transport=true;assert(console("auth passkey start")!=0);usb_transport=false;
 assert(console("auth passkey start")==0);step();assert(view(ticket).is_passkey);
 assert(console("auth erase --confirm")!=0);assert(console("auth passkey stop")==0);step();assert(!view(ticket).is_passkey);
 assert(console("auth erase --confirm")==0);step();assert(done);pthread_join(thread,NULL);assert(erases==1&&!vaults&&!power_holds&&console("auth status")==0);
 ticket=start(AUTH_SERVICE_COMPANION);assert(console("auth lock")!=0&&console("auth backup fixture")!=0);finish(ticket);
 assert(console("auth unlock password1")==0);settle();step();ticket=auth_service_ticket();assert(console("auth lock")==0);step();assert(done);pthread_join(thread,NULL);assert(console("auth status")==0&&console("auth lock")==0);
 assert(host_auth_handle(SPI_ID_AUTH_OPEN,request,sizeof(request),output,sizeof(output),&length)==SPI_STATUS_OK);memcpy(&ticket,output,4);settle();step();
 uint8_t maintenance[18]={0};memcpy(maintenance,&ticket,4);maintenance[4]=AUTH_SERVICE_PASSWORD;memcpy(maintenance+9,"password2",9);
 assert(host_auth_handle(SPI_ID_AUTH_CONTROL,maintenance,9,output,sizeof(output),&length)!=SPI_STATUS_OK);
 assert(host_auth_handle(SPI_ID_AUTH_CONTROL,maintenance,sizeof(maintenance),output,sizeof(output),&length)==SPI_STATUS_OK);memset(maintenance+9,'X',9);step();assert(view(ticket).operation==AUTH_SERVICE_PASSWORD&&view(ticket).error==ESP_OK);
 maintenance[4]=AUTH_SERVICE_BACKUP;memcpy(maintenance+9,"fixture",7);
 assert(host_auth_handle(SPI_ID_AUTH_CONTROL,maintenance,16,output,sizeof(output),&length)==SPI_STATUS_OK);step();assert(view(ticket).operation==AUTH_SERVICE_BACKUP&&view(ticket).error==ESP_OK);
 maintenance[4]=AUTH_SERVICE_ERASE;assert(host_auth_handle(SPI_ID_AUTH_CONTROL,maintenance,16,output,sizeof(output),&length)==SPI_STATUS_INVALID_ARG);
 account_error=ESP_FAIL;assert(host_auth_handle(SPI_ID_AUTH_CONTROL,maintenance,9,output,sizeof(output),&length)==SPI_STATUS_OK);step();assert(!done&&view(ticket).error==ESP_FAIL&&vaults);
 account_error=ESP_OK;assert(host_auth_handle(SPI_ID_AUTH_CONTROL,maintenance,9,output,sizeof(output),&length)==SPI_STATUS_OK);step();assert(done);pthread_join(thread,NULL);assert(view(ticket).phase==AUTH_SERVICE_LOCKED&&!vaults&&!power_holds);
 puts("PASS: real auth worker/CTAPHID/Host Link, admission, copied requests, allocation/task/power failures, HOTP no replay, USB ownership, physical-ticket decisions, cancel, disconnect, stale revocation, leases and retained cleanup");
 return 0;
}
