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
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdatomic.h>
#include "rfid_service.h"
#include "rfid_timing.h"
#include "sys_time.h"
static bool has_clock,fail_clock;
sys_time_state_t sys_time_state(void) {
 return has_clock?SYS_TIME_STATE_SYNCED:SYS_TIME_STATE_ESTIMATED;
}
bool sys_time_format_local(char *out,size_t size,const char *format){
 assert(has_clock&&!strcmp(format,"%Y-%m-%d_%H,%M,%S"));
 if(fail_clock)return false;
 struct tm local={.tm_year=128,.tm_mon=1,.tm_mday=29,.tm_hour=2,.tm_min=7,.tm_sec=9};
 return strftime(out,size,format,&local)!=0;
}
#include "lf_rfid.h"
#include "led_control.h"
#include "rfid_program.h"
#include "rfid_config_fixture.h"
#include "freertos/FreeRTOS.h"
static pthread_t thread;
static void (*entry)(void *);
static void *argument;
static atomic_int fail_step, current_step, power, reserve, rmt, field, tx_count, rx_count;
static atomic_int stop_fail, task_fail, release_fail, decode_fail, started, wave_fail;
static atomic_llong clock_us;
static atomic_int measuring, samples, hold_sample, bad_sample, drive_changes, last_duty;
static atomic_int paused, pauses, resumes, hold_pause, gate_failure, hold_idle, idle_checks;
static atomic_int sense_fixture, candidate, hold_read, read_barrier;
static atomic_int carrier,no_pulses,reports,signal_fixture;
static uint32_t external_hz=125000;
static atomic_int config_invalid,config_tx_stall,config_hold;
static char saved_report[RFID_PROTOCOL_REPORT_SIZE];
static atomic_int hold_worker,entered_worker,hold_encoder,entered_encoder,mismatch;
static atomic_int open_delay_ms, rx_starts, has_final_batch, hold_listing;
static int result_fault;
static bool expect_archive;
static atomic_int report_check, report_checks, report_save, hold_check;
static bool shutdown_on_create;
static _Thread_local bool is_worker;
static atomic_bool shutdown_requested, foreign_reservation;
static void *run(void *unused){(void)unused;is_worker=true;entered_worker=1;while(hold_worker)usleep(100);entry(argument);return NULL;}
int xTaskCreatePinnedToCore(void (*fn)(void *), const char *name, unsigned stack, void *arg,
                          unsigned priority, void *out, unsigned core){
  assert(strcmp(name,"rfid")==0 && stack==6144 && priority==4 && !out && core==0);
  if(shutdown_on_create)assert(rfid_service_shutdown()==ESP_ERR_NOT_FINISHED);
  if(task_fail)return 0;entry=fn;argument=arg;return pthread_create(&thread,NULL,run,NULL)==0;
}
void vTaskDelete(void *p){assert(!p);pthread_exit(NULL);}
void vTaskDelay(unsigned ticks){atomic_fetch_add(&clock_us,(long long)ticks*1000);usleep(100);}
int64_t esp_timer_get_time(void){return clock_us;}
static int failure(void){return ++current_step==fail_step ? ESP_FAIL : ESP_OK;}
void *heap_caps_malloc(size_t size,unsigned caps){assert(caps==3);return failure() ? NULL : malloc(size);}
static atomic_uint led_activity, led_changes, led_warnings;
void led_set_activity(uint32_t source, bool active) {
 assert(power && reserve && source && !(source & ~LED_ACTIVITY_RFID_MASK));
 if(active) {
  assert(!(source & led_activity));
  if(source==LED_ACTIVITY_RFID_TX)assert(!led_activity);
  else if(source!=LED_ACTIVITY_RFID)assert(led_activity & LED_ACTIVITY_RFID);
  led_activity |= source;
 } else {
  assert(source & led_activity);
  if(source==LED_ACTIVITY_RFID_TX)assert(!rmt&&!field&&!paused);
  led_activity &= ~source;
 }
 ++led_changes;
}
void led_signal_info(void){}
void led_signal_warning(void){led_warnings++;}
void led_signal_error(void){}
const char *esp_err_to_name(int error){(void)error;return "test error";}
int power_manager_no_sleep_acquire(void){int e=failure();if(!e)power++;return e;}
int power_manager_no_sleep_release(void){assert(!led_activity);if(release_fail)return ESP_FAIL;assert(power==1);power--;return ESP_OK;}
void rf_frontend_begin_lf_shutdown(void){shutdown_requested=true;}
int rf_frontend_reserve(int mode){assert(mode==1&&!shutdown_requested);int e=failure();if(!e)reserve++;return e;}
int rf_frontend_unreserve(int mode){assert(mode==1 && reserve==1 && !field && !paused && !rmt);reserve--;return ESP_OK;}
int lf_rfid_init(void){assert(reserve);return failure();}
int lf_rfid_check_idle_outputs(lf_rfid_idle_levels_t *levels){
 assert(power==1&&reserve==1&&!field&&!rmt&&!paused&&measuring==RFID_OPERATION_TUNE);
 idle_checks++;
 while(hold_idle)usleep(100);
 *levels=(lf_rfid_idle_levels_t){.is_load_high=gate_failure==3};
 if(gate_failure==3)return LF_RFID_ERR_OUTPUT_HIGH;
 return failure();
}
int lf_rfid_field_start(uint32_t hz,uint16_t duty){
 assert(reserve && !field);
 if(measuring){
  assert(measuring==RFID_OPERATION_TUNE && !rmt && hz>=62500 && hz<=140000 && duty>=100 && duty<=900);
  drive_changes++;last_duty=duty;
 }else{
  assert(rmt==1 && ((hz==125000&&duty==500)||(hz==62500&&duty==250)));
 }
 carrier=hz;
 int e=failure();if(!e)field++;return e;
}
int lf_rfid_field_pause(void){
 assert(power==1&&reserve==1&&field==1&&!rmt&&!paused&&measuring==RFID_OPERATION_TUNE);
 pauses++;
 if(gate_failure==1)return ESP_FAIL;
 if(gate_failure==4)return LF_RFID_ERR_OUTPUT_HIGH;
 field=0;paused=1;
 while(hold_pause)usleep(100);
 return ESP_OK;
}
int lf_rfid_field_resume(uint32_t hz,uint16_t duty){
 assert(power==1&&reserve==1&&!field&&!rmt&&paused&&measuring==RFID_OPERATION_TUNE);
 resumes++;
 if(gate_failure==2)return ESP_FAIL;
 paused=0;
 return lf_rfid_field_start(hz,duty);
}
static int measure(uint32_t ms,lf_rfid_field_report_t *report,bool active){
 assert(power==1 && reserve==1 && !rmt && field==active && ms==100 && report);
 assert(measuring==(active?RFID_OPERATION_TUNE:RFID_OPERATION_FIELD));
 samples++;started=1;
 while(hold_sample==samples)usleep(100);
 *report=(lf_rfid_field_report_t){.window_ms=bad_sample==1?0:ms,.field_active=bad_sample==2?!active:active,
   .measured_hz=no_pulses?0:(active?(uint32_t)carrier:external_hz),
   .requested_hz=active?(uint32_t)carrier:125000,
   .generated_hz=bad_sample==3?(active?0:125000):active?(uint32_t)carrier:0,
   .carrier_duty_permille=bad_sample==4?(active?0:500):bad_sample==5?1001:
                          active?(last_duty==456?457:500):0,
   .carrier_present=!no_pulses&&(active||(external_hz>=62500&&external_hz<=140000)),.data_edges=4};
 if(bad_sample==6)report->requested_hz++;
 if(bad_sample==7)report->generated_hz+=126;
 if(bad_sample==8)report->carrier_duty_permille++;
 if(bad_sample==9)report->carrier_present=!report->carrier_present;
 if(bad_sample==10&&samples==2)report->generated_hz=UINT32_MAX;
 vTaskDelay(ms);
 return failure();
}
int lf_rfid_listen_external(uint32_t ms,lf_rfid_field_report_t *report){
 assert(power&&reserve&&!field&&!rmt&&measuring==RFID_OPERATION_FIELD);
 if(gate_failure==3||(gate_failure==4&&samples))return LF_RFID_ERR_OUTPUT_HIGH;
 return measure(ms,report,false);
}
int lf_rfid_measure(uint32_t ms,lf_rfid_field_report_t *report){return measure(ms,report,true);}
int lf_rfid_field_stop_checked(void){
 if(foreign_reservation)return ESP_ERR_INVALID_STATE;
 if(reserve)assert(is_worker);
 if(stop_fail && (field||paused))return ESP_FAIL;
 field=paused=0;
 return ESP_OK;
}
int lf_rfid_rmt_open(lf_rfid_rmt_mode_t mode){assert(reserve && !rmt);assert(mode==LF_RFID_RMT_RECEIVE || !field);int e=failure();if(!e)rmt=mode+1;if(open_delay_ms)vTaskDelay(open_delay_ms);return e;}
int lf_rfid_rmt_close(void){if(stop_fail && rmt)return ESP_FAIL;rmt=0;return ESP_OK;}
int lf_rfid_rmt_receive_start(void){
 assert(rmt==1 || rmt==LF_RFID_RMT_QUERY+1);
 if(rmt==1)started=1;
 rx_starts++;
 return failure();
}
int lf_rfid_rmt_receive_read(lf_rfid_rmt_pulse_t *p,size_t capacity,size_t *count,bool *complete){
  if(rmt==LF_RFID_RMT_QUERY+1){
    assert(!field && capacity==256 && tx_count==1);
    while(config_hold)usleep(100);
    *count=0;*complete=false;
    if(no_pulses)return ESP_ERR_NOT_FINISHED;
    assert(rx_count++==0);
    *count=config_response(p,32,true,0x12008F,config_invalid?17:-1,true,false);
    *complete=true;
    return failure();
  }
  assert(rmt==1 && field && capacity==256);rx_count++;*count=no_pulses?0:1;*complete=has_final_batch;
  if(sense_fixture){
    if(rx_count==hold_read){read_barrier=1;while(hold_read)usleep(100);}
    if(sense_fixture==4){
      // Two signal transitions inside each batch. No pulse sequence leaves the fixture.
      *count=256;
      for(unsigned i=0;i<256;i++){
        bool high=i%2==0;
        p[i]=(lf_rfid_rmt_pulse_t){.level=high,.duration_us=high&&i>=128?64:256};
      }
      return ESP_OK;
    }
    *count=64;
    for(unsigned i=0;i<64;i++){
      bool high=(i%2)==0;
      p[i]=(lf_rfid_rmt_pulse_t){.level=high,.duration_us=(sense_fixture==2&&high)||(sense_fixture==3&&!high)||(sense_fixture==5&&rx_count>2&&high)?64:256};
    }
    return ESP_OK;
  }
  if(signal_fixture){
    const uint32_t widths[]={127,128,511,512};
    *count=4;
    for(unsigned i=0;i<4;i++){
      unsigned index=signal_fixture==1?i:3-i;
      p[i]=(lf_rfid_rmt_pulse_t){.level=index%2==0,.duration_us=widths[index]};
    }
    return ESP_OK;
  }
  p[0]=(lf_rfid_rmt_pulse_t){.level=true,.duration_us=256};return ESP_OK;
}
int lf_rfid_rmt_transmit(const lf_rfid_rmt_pulse_t *p,size_t count){
 if(rmt==LF_RFID_RMT_QUERY+1)assert(!field&&rx_starts==1&&p&&count==23&&p[0].duration_us==8000);
 else assert(rmt>=2 && p && count==2);
 tx_count++;started=1;return failure();
}
int lf_rfid_rmt_transmit_status(bool *done){
 if(rmt==LF_RFID_RMT_QUERY+1){*done=!config_tx_stall;return failure();}
 assert(rmt>=2);*done=rmt==3;return ESP_OK;
}
static rfid_protocol_info_t info={.name="EM4100",.data_size=5,.confirmations=3,.has_ask=true};
const rfid_protocol_info_t *rfid_protocol_info(rfid_protocol_id_t id){return (unsigned)id<RFID_PROTOCOL_COUNT?&info:NULL;}
int rfid_protocol_validate(const rfid_protocol_record_t *r){return r && r->protocol==0 && r->length==5?ESP_OK:ESP_ERR_INVALID_ARG;}
int rfid_protocol_decoder_create(rfid_protocol_id_t protocol,rfid_protocol_decoder_t **out){assert(protocol==0 || protocol>=RFID_PROTOCOL_ASK);int e=failure();*out=e?NULL:(void *)1;return e;}
void rfid_protocol_decoder_free(rfid_protocol_decoder_t *d){assert(!d || d==(void *)1);}
int rfid_protocol_decoder_reset(rfid_protocol_decoder_t *d){assert(d);candidate=0;return ESP_OK;}
bool rfid_protocol_decoder_has_candidate(const rfid_protocol_decoder_t *d){assert(d);return candidate;}
int rfid_protocol_decoder_feed(rfid_protocol_decoder_t *d,const lf_rfid_rmt_pulse_t *p,rfid_protocol_record_t *out){
 assert(d && (sense_fixture||p->duration_us==256));if(decode_fail==2)return ESP_ERR_INVALID_RESPONSE;
 if(decode_fail)return ESP_ERR_NOT_FOUND;
 *out=(rfid_protocol_record_t){.protocol=0,.length=5};
 if(mismatch==1)out->protocol=1;else if(mismatch==2)out->length=4;else if(mismatch==3)out->data[4]=1;
 return ESP_OK;
}
int rfid_protocol_encode(const rfid_protocol_record_t *record,lf_rfid_rmt_pulse_t *p,size_t capacity,size_t *count){
 assert(record->length==5 && capacity==RFID_PROTOCOL_FRAME_MAX);int e=failure();*count=e?0:2;p[0].duration_us=1;p[1].duration_us=1;return e;
}
int rfid_protocol_encode_controlled(const rfid_protocol_encode_request_t *r,size_t *count){
 entered_encoder=1;
 while(hold_encoder){if(r->is_cancelled&&r->is_cancelled(r->context))return ESP_ERR_INVALID_STATE;vTaskDelay(1);}
 if(r->is_cancelled && r->is_cancelled(r->context))return ESP_ERR_INVALID_STATE;
 return rfid_protocol_encode(r->record,r->pulses,r->capacity,count);
}
int rfid_protocol_program(const rfid_protocol_record_t *record,rfid_program_target_t target,rfid_program_plan_t *plan){
 assert(record->length==5 && target==0);plan->target=target;return failure();
}
int rfid_program_build(const rfid_program_plan_t *plan,rfid_program_wave_t *wave){assert(plan->target==0);wave->count=2;return wave_fail?ESP_ERR_NOT_SUPPORTED:failure();}
int rfid_program_build_em4305_login(uint32_t password, rfid_program_wave_t *wave){
 (void)password;assert(wave&&wave->pulses&&wave->capacity);wave->count=2;return failure();
}
int rfid_program_build_em4305_write(const rfid_em4305_command_t *command,rfid_program_wave_t *wave){
 assert(command&&wave&&wave->pulses&&wave->capacity);wave->count=2;return failure();
}
int rfid_file_raw_save_in(const char *folder,const char *name,bool archive,const lf_rfid_rmt_pulse_t *pulses,size_t count){
 assert(is_worker&&power&&!reserve&&!field&&!rmt&&folder&&name&&archive&&pulses&&count);return failure();
}
int rfid_file_raw_load_in(const char *folder,const char *name,bool archive,lf_rfid_rmt_pulse_t *pulses,size_t capacity,size_t *count){
 assert(is_worker&&power&&!reserve&&!field&&!rmt&&folder&&name&&archive&&pulses&&capacity&&count);pulses[0]=(lf_rfid_rmt_pulse_t){.level=true,.duration_us=1};pulses[1]=(lf_rfid_rmt_pulse_t){.duration_us=1};*count=2;return failure();
}
int rfid_file_check_folder(const char *folder,const char *cursor){
 if(!strcmp(folder,"日本")||(cursor&&!strcmp(cursor,"日本.raw")))return ESP_ERR_NOT_SUPPORTED;
 if(*folder&&strcmp(folder,"Boxes"))return ESP_ERR_INVALID_ARG;
 return cursor&&strchr(cursor,'/')?ESP_ERR_INVALID_ARG:ESP_OK;
}
static atomic_uint prepare_calls;
int rfid_file_prepare_library(void){
 assert(is_worker&&power==1&&!reserve&&!rmt&&!field&&!led_activity);
 ++prepare_calls;
 return failure();
}
int rfid_file_browse(const char *folder,const char *after,rfid_file_cancel_cb_t cancel,rfid_file_page_t *page){
 assert(!reserve&&cancel&&power&&!strcmp(folder,"Boxes")&&!strcmp(after,"A"));
 page->count=1;page->is_folder[0]=true;strcpy(page->names[0],"B");
 if(result_fault==12)strcpy(page->names[0],"assets");
 if(result_fault==1)strcpy(page->names[0],after);
 if(result_fault==2)strcpy(page->names[0],"0");
 if(result_fault==3)strcpy(page->names[0],"B/C");
 if(result_fault==4||result_fault==5){
  size_t length=RFID_FILE_NAME_SIZE-1-strlen(folder)-1+(result_fault==4);
  memset(page->names[0],'Z',length);page->names[0][length]=0;
 }
 return failure();
}
int rfid_file_browse_raw(const char *folder,const char *after,rfid_file_cancel_cb_t cancel,rfid_file_page_t *page){
 assert(is_worker&&power&&!reserve&&!field&&!rmt&&cancel&&!strcmp(folder,"Boxes")&&!*after);
 page->count=1;strcpy(page->names[0],result_fault?"A.rfid":"A.raw");
 return ESP_OK;
}
int rfid_file_favorites(const rfid_file_favorite_query_t *query,const char *folder,const char *name,
                        rfid_file_cancel_cb_t cancel,rfid_file_favorites_t *page){
 assert(is_worker&&power&&!reserve&&!field&&!rmt&&!led_activity&&cancel);
 assert(!strcmp(folder,"Boxes")&&!strcmp(name,"A.raw")&&query->action==RFID_FAVORITE_PIN);
 if(hold_listing){
  started=1;
  for(uint32_t i=0;i<10000;i++){
   if(cancel(i))return ESP_ERR_NOT_FINISHED;
   usleep(100);
  }
  assert(!"favorite lookup did not cancel");
 }
 page->action=RFID_FAVORITE_PIN;page->paths.count=1;page->total=1;
 strcpy(page->paths.entries[0].folder,folder);strcpy(page->paths.entries[0].name,name);
 if(result_fault==1)page->position=1;
 if(result_fault==2)page->paths.has_more=true;
 if(result_fault==3)page->paths.entries[0].name[0]='B';
 if(result_fault==4)page->paths.entries[0].folder[0]='Z';
 if(result_fault==5)page->action=RFID_FAVORITE_LIST;
 return result_fault==6?ESP_ERR_INVALID_SIZE:ESP_OK;
}
int rfid_file_create_folder(const char *folder){
 assert(is_worker&&power&&!reserve&&!field&&!rmt&&!strcmp(folder,"Boxes"));
 return result_fault?RFID_FILE_ERR_NAME_IN_USE:ESP_OK;
}
int rfid_file_move(const char *folder,const char *name,const char *destination){
 assert(is_worker&&power&&!reserve&&!field&&!rmt);
 assert(!strcmp(name,"A.rfid")||!strcmp(name,"A.raw"));
 assert((*folder&&!*destination)||(!*folder&&*destination));
 return result_fault?ESP_ERR_NOT_FOUND:ESP_OK;
}
int rfid_file_raw_rename(const char *folder,const char *name,const char *destination){
 assert(is_worker&&power&&!reserve&&!field&&!rmt);
 assert(!strcmp(folder,"Boxes")&&!strcmp(name,"A.raw")&&!strcmp(destination,"B.RAW"));
 return result_fault?ESP_ERR_NOT_FOUND:ESP_OK;
}
int rfid_file_raw_delete(const char *folder,const char *name){
 assert(is_worker&&power&&!reserve&&!field&&!rmt&&!strcmp(folder,"Boxes")&&!strcmp(name,"A.raw"));
 return result_fault?ESP_ERR_NOT_FOUND:ESP_OK;
}
int rfid_file_search(const char *query,const char *folder,const char *name,
                     bool is_archive,rfid_file_cancel_cb_t cancel,rfid_file_paths_t *paths){
 assert(is_archive==expect_archive);
 assert(is_worker&&power&&!reserve&&!field&&!rmt&&cancel&&!strcmp(folder,"Boxes"));
 assert(!strcmp(name,"Test.raw")&&!strcmp(query,"tEst"));
 paths->count=1;
 strcpy(paths->entries[0].name,"Test.rfid");
 strcpy(paths->entries[0].folder,"Boxes");
 if(hold_listing){
  started=1;
  for(uint32_t i=0;i<10000;i++){
   if(cancel(i))return ESP_ERR_NOT_FINISHED;
   usleep(100);
  }
  assert(!"search did not cancel");
 }
 if(result_fault==1)strcpy(paths->entries[0].name,"NoMatch.rfid");
 if(result_fault==2)strcpy(paths->entries[0].folder,"A");
 if(result_fault==3)paths->has_more=true;
 if(result_fault==5)strcpy(paths->entries[0].folder,"Boxes/ASSETS");
 if(result_fault==4)return ESP_ERR_NO_MEM;
 return ESP_OK;
}
int rfid_file_describe(const char *folder,const char *name,bool is_archive,char *report){
 assert(is_worker&&power&&!reserve&&!field&&!rmt&&!strcmp(folder,"Boxes"));
 assert(is_archive==expect_archive&&(!strcmp(name,"A.raw")||!strcmp(name,"A.rfid")));
 strcpy(report,result_fault?"Invalid\x01":"Size  81 bytes");
 return result_fault==2?ESP_ERR_NOT_FOUND:ESP_OK;
}
int rfid_file_analyze_raw(const char *folder,const char *name,bool is_archive,rfid_file_raw_scan_t *scan,char *report){
 assert(is_worker&&power&&!reserve&&!field&&!rmt&&scan&&scan->is_cancelled);
 assert(is_archive==expect_archive&&!strcmp(folder,"Boxes"));
 assert(!strcmp(name,scan->is_pair?"A.PsK.raw":"A.raw"));
 scan->progress=(rfid_file_raw_progress_t){.size=4096,.offset=24};
 if(scan->is_pair){
  scan->progress.part=RFID_RAW_PART_ASK;
  assert(!scan->is_cancelled(0,&scan->progress));
  scan->progress.part=RFID_RAW_PART_PSK;
 }
 assert(!scan->is_cancelled(0,&scan->progress));
 strcpy(report,"Pairs  3");
 if(hold_listing){
  scan->progress.offset=1536;
  assert(!scan->is_cancelled(64,&scan->progress));
  started=1;
  for(unsigned i=0;i<10000;i++){
   if(scan->is_cancelled(i,&scan->progress))return ESP_ERR_NOT_FINISHED;
   usleep(100);
  }
  assert(!"Analysis did not stop");
 }
 if(result_fault){
  scan->progress.issue=RFID_RAW_ISSUE_BLOCK_LENGTH;
  return ESP_ERR_INVALID_RESPONSE;
 }
 scan->progress.offset=scan->progress.size;
 return failure();
}
static int locate_page(const char *folder,const char *name,rfid_file_cancel_cb_t cancel,
                       rfid_file_page_t *page,bool raw){
 assert(is_worker&&power==1&&!reserve&&!rmt&&!field&&!led_activity&&cancel);
 assert(!strcmp(folder,"Boxes")&&!strcmp(name,raw?"C.raw":"C.rfid"));
 page->count=2;page->position=9;
 strcpy(page->cursor,raw?"A.raw":"A.rfid");
 strcpy(page->names[0],"B");page->is_folder[0]=true;
 strcpy(page->names[1],name);
 if(result_fault==1)page->position=8;
 if(result_fault==2)page->cursor[0]=0;
 if(result_fault==3)return ESP_ERR_NOT_FOUND;
 if(hold_listing){
  started=1;
  for(uint32_t i=0;i<10000;i++){
   if(cancel(i))return ESP_ERR_NOT_FINISHED;
   usleep(100);
  }
  assert(!"locate did not cancel");
 }
 return failure();
}
int rfid_file_locate(const char *folder,const char *name,rfid_file_cancel_cb_t cancel,rfid_file_page_t *page){
 return locate_page(folder,name,cancel,page,false);
}
int rfid_file_locate_raw(const char *folder,const char *name,rfid_file_cancel_cb_t cancel,rfid_file_page_t *page){
 return locate_page(folder,name,cancel,page,true);
}
int rfid_file_check_name(const char *name,bool report){
 if(!strcmp(name,"日本.txt")||!strcmp(name,"日本.rfid"))return ESP_ERR_NOT_SUPPORTED;
 bool valid=report?!strcmp(name,"test.txt"):(!strcmp(name,"test.rfid")||!strcmp(name,"new.rfid"));
 return valid?ESP_OK:ESP_ERR_INVALID_ARG;
}
int rfid_file_edit_checked(const char *folder,const char *name,const rfid_protocol_record_t *record,
                           rfid_file_problem_t *problem){
 assert(!folder[0]&&problem);
 if(result_fault==11){
  *problem=(rfid_file_problem_t){.code=RFID_FILE_PROBLEM_LEGACY,.line=17};
  return ESP_ERR_NOT_SUPPORTED;
 }
 assert(!reserve&&!strcmp(name,"test.rfid")&&record->length==5);return failure();
}
int rfid_file_rename_in(const char *folder,const char *name,const char *destination){assert(!folder[0]);
 assert(!reserve&&!strcmp(name,"test.rfid")&&!strcmp(destination,"new.rfid"));return failure();
}
int rfid_protocol_describe_layout(rfid_protocol_id_t protocol,char *text,size_t n){
 assert(!reserve&&protocol==RFID_PROTOCOL_EM4100&&n==RFID_PROTOCOL_REPORT_SIZE);
 strcpy(text,"Layout");
 if(result_fault==7)text[0]=0;
 if(result_fault==8)memset(text,'X',n);
 if(result_fault==9)strcpy(text,"Bad\x1b[0m");
 if(result_fault==10)strcpy(text,"Bad\xed\xa0\x80");
 return failure();
}
int rfid_protocol_describe(const rfid_protocol_record_t *record,char *text,size_t n){
 assert(!reserve&&record->length==5&&n==RFID_PROTOCOL_REPORT_SIZE);strcpy(text,"Report");return failure();
}
int rfid_file_check_report_destination(const char *name){
 assert(is_worker&&power&&!field&&!rmt&&!reserve&&!strcmp(name,"test.txt"));
 report_checks++;
 while(hold_check)usleep(100);
 return report_check;
}
int rfid_file_save_report(const char *name,const char *text){
 assert(!field&&!rmt&&!strcmp(name,"test.txt")&&strstr(text,"Signal"));
 assert(report_checks==1);
 if(report_save)return report_save;
 assert(strlen(text)<sizeof(saved_report));strcpy(saved_report,text);reports++;return failure();
}
int rfid_file_save_in(const char *folder,const char *name,const rfid_protocol_record_t *record){assert(!folder[0]);assert(!strcmp(name,"test.rfid")&&record->length==5);return failure();}
int rfid_file_load_in(const char *folder,const char *name,rfid_protocol_record_t *record){assert(!folder[0]);assert(!strcmp(name,"test.rfid"));*record=(rfid_protocol_record_t){.length=5};return failure();}
int rfid_file_load_checked(const char *folder,const char *name,rfid_protocol_record_t *record,
                           rfid_file_problem_t *problem){
 assert(problem);
 if(result_fault==11){
  *problem=(rfid_file_problem_t){.code=RFID_FILE_PROBLEM_NUL,.line=512};
  return ESP_ERR_INVALID_RESPONSE;
 }
 return rfid_file_load_in(folder,name,record);
}
int rfid_file_delete_in(const char *folder,const char *name){assert(!folder[0]);assert(!strcmp(name,"test.rfid"));return failure();}
int rfid_file_list_controlled(const char *after,rfid_file_cancel_cb_t cancel,rfid_file_page_t *page){
 assert(!*after&&cancel);
 page->count=1;strcpy(page->names[0],"test.rfid");
 if(result_fault==6)page->is_folder[0]=true;
 if(result_fault==13)strcpy(page->names[0],"test.RfId");
 if(hold_listing){
  assert(!cancel(0)&&!cancel(64)&&clock_us>0);
  started=1;
  for(uint32_t i=0;i<10000;i++){
   if(cancel(65))return ESP_ERR_NOT_FINISHED;
   usleep(100);
  }
  assert(!"directory scan ignored cancellation");
 }
 return failure();
}
static rfid_service_request_t request(unsigned op){return (rfid_service_request_t){.operation=op,.protocol=0,.timeout_ms=1000,.record={.protocol=0,.length=5}};}
static rfid_service_snapshot_t wait_for(uint32_t ticket,bool terminal){
 rfid_service_snapshot_t status={0};
 for(unsigned n=0;n<10000;n++){
  assert(rfid_service_status(ticket,&status)==ESP_OK);
  if(terminal?!status.active:(status.cleanup_error!=0 || started))return status;
  usleep(100);
 }
 assert(!"worker did not reach bounded test condition");return status;
}
static void reset(void){
 assert(!power && !reserve && !rmt && !field && !paused && !led_activity);
 led_changes=led_warnings=0;
 report_check=report_checks=report_save=hold_check=0;
 result_fault=0;
 hold_pause=gate_failure=pauses=resumes=hold_idle=idle_checks=0;
 measuring=samples=hold_sample=bad_sample=drive_changes=last_duty=sense_fixture=candidate=hold_read=read_barrier=0;
 current_step=0;fail_step=0;clock_us=0;started=0;tx_count=0;rx_count=0;stop_fail=0;
 release_fail=0;decode_fail=0;task_fail=0;wave_fail=0;
 hold_worker=entered_worker=hold_encoder=entered_encoder=mismatch=0;
 open_delay_ms=rx_starts=has_final_batch=carrier=no_pulses=reports=signal_fixture=config_invalid=config_tx_stall=config_hold=0;
}
static void finish(uint32_t ticket){wait_for(ticket,true);assert(!pthread_join(thread,NULL));assert(!power && !reserve && !rmt && !field);}
static void late_stop(void) {
  for (int kind = 0; kind < 2; kind++) {
    reset();
    release_fail = 1;
    mismatch = kind;
    rfid_service_request_t req = request(RFID_OPERATION_WRITE);
    uint32_t ticket;
    assert(rfid_service_start(&req, &ticket) == ESP_OK);
    rfid_service_snapshot_t status;
    for (unsigned i = 0; i < 10000; i++) {
      assert(rfid_service_status(ticket, &status) == ESP_OK);
      if (status.cleanup_error) break;
      usleep(100);
    }
    assert(status.stage == RFID_STAGE_STOPPING && status.cleanup_error && power);
    assert(status.has_record && status.write_submitted && !reserve && !field && !rmt);
    assert(!led_activity&&led_changes==2);
    assert(rfid_service_stop(ticket) == ESP_OK);
    release_fail = 0;
    finish(ticket);
    status = wait_for(ticket, true);
    assert(status.stage == (kind ? RFID_STAGE_FAILED : RFID_STAGE_DONE));
    assert(status.error == (kind ? ESP_ERR_INVALID_RESPONSE : ESP_OK));
    assert(!status.cleanup_error && status.pulses == 1 && tx_count == 1);
    assert(!status.read_activity.event_count);
  }
}
static void deadline_checks(void) {
  for (unsigned op = RFID_OPERATION_READ; op <= RFID_OPERATION_WRITE; op++) {
    reset();
    rfid_service_request_t req = request(op);
    open_delay_ms = req.timeout_ms;
    uint32_t ticket;
    assert(rfid_service_start(&req, &ticket) == ESP_OK);
    finish(ticket);
    rfid_service_snapshot_t status = wait_for(ticket, true);
    assert(status.stage == RFID_STAGE_FAILED && status.error == ESP_ERR_TIMEOUT);
    assert(!status.write_submitted && !tx_count && !rx_starts);
  }
  reset();
  hold_encoder = 1;
  rfid_service_request_t req = request(RFID_OPERATION_EMULATE);
  req.timeout_ms = 3;
  uint32_t ticket;
  assert(rfid_service_start(&req, &ticket) == ESP_OK);
  finish(ticket);
  assert(wait_for(ticket, true).error == ESP_ERR_TIMEOUT && !tx_count);
}
static void client_results(void) {
  uint32_t tickets[RFID_CLIENT_COUNT];
  rfid_service_snapshot_t status;
  reset();
  rfid_service_request_t req = request(RFID_OPERATION_INFO);
  for (unsigned client = 0; client < RFID_CLIENT_COUNT; client++) {
    req.client = client;
    assert(rfid_service_start(&req, &tickets[client]) == ESP_OK);
    finish(tickets[client]);
  }
  for (unsigned client = 0; client < RFID_CLIENT_COUNT; client++) {
    assert(rfid_service_status(tickets[client], &status) == ESP_OK);
    assert(status.ticket == tickets[client] && status.stage == RFID_STAGE_DONE);
    assert(!status.active && !strcmp(status.report, "Report"));
  }
  uint32_t ticket;
  req.client = RFID_CLIENT_COUNT;
  assert(rfid_service_start(&req, &ticket) == ESP_ERR_INVALID_ARG && !ticket);
  req.client = RFID_CLIENT_UI;
  task_fail = 1;
  assert(rfid_service_start(&req, &ticket) == ESP_ERR_NO_MEM && !ticket);
  assert(rfid_service_status(tickets[RFID_CLIENT_UI], &status) == ESP_OK);
  task_fail = 0;
  hold_worker = 1;
  assert(rfid_service_start(&req, &ticket) == ESP_OK && rfid_service_is_active());
  assert(rfid_service_status(tickets[RFID_CLIENT_UI], &status) == ESP_ERR_NOT_FOUND);
  assert(rfid_service_status(ticket, &status) == ESP_OK && status.stage == RFID_STAGE_STARTING);
  assert(rfid_service_stop(tickets[RFID_CLIENT_CONSOLE]) == ESP_OK);
  assert(rfid_service_status(tickets[RFID_CLIENT_CONSOLE], &status) == ESP_OK && !status.active);
  assert(rfid_service_detach(tickets[RFID_CLIENT_HOST_LINK]) == ESP_OK);
  assert(rfid_service_status(tickets[RFID_CLIENT_HOST_LINK], &status) == ESP_ERR_NOT_FOUND);
  assert(rfid_service_detach(tickets[RFID_CLIENT_HOST_LINK]) == ESP_ERR_NOT_FOUND);
  assert(rfid_service_detach(0) == ESP_ERR_INVALID_ARG);
  assert(rfid_service_is_active());
  hold_worker = 0;
  finish(ticket);
  assert(wait_for(ticket, true).stage == RFID_STAGE_DONE);
  assert(rfid_service_detach(ticket) == ESP_OK);
  assert(rfid_service_status(ticket, &status) == ESP_ERR_NOT_FOUND && !status.ticket);
  reset();
  release_fail = 1;
  req.client = RFID_CLIENT_HOST_LINK;
  assert(rfid_service_start(&req, &ticket) == ESP_OK);
  assert(wait_for(ticket, false).cleanup_error && power);
  assert(rfid_service_detach(ticket) == ESP_OK && rfid_service_is_active());
  assert(rfid_service_start(&req, &tickets[0]) == ESP_ERR_INVALID_STATE);
  release_fail = 0;
  assert(!pthread_join(thread, NULL));
  assert(!rfid_service_is_active() && !power && !reserve);
  assert(rfid_service_status(ticket, &status) == ESP_ERR_NOT_FOUND);
  assert(rfid_service_status(tickets[RFID_CLIENT_CONSOLE], &status) == ESP_OK);
  req.protocol = 1;
  assert(rfid_service_start(&req, &ticket) == ESP_ERR_INVALID_ARG && !ticket);
  assert(!tx_count && !rx_count);
}

static void library_checks(void) {
  const rfid_service_request_t prepare = {.operation=RFID_OPERATION_PREPARE,
      .protocol=RFID_PROTOCOL_AUTO,.client=RFID_CLIENT_UI};
  uint32_t ticket,other;
  reset();
  assert(!rfid_service_uses_radio(prepare.operation)&&!rfid_service_has_report(prepare.operation));
  for(unsigned i=0;i<10;++i){
    rfid_service_request_t bad=prepare;
    switch(i){
      case 0:bad.protocol=RFID_PROTOCOL_ASK;break;
      case 1:bad.protocol=RFID_PROTOCOL_EM4100;break;
      case 2:bad.target=RFID_PROGRAM_EM4305;break;
      case 3:bad.timeout_ms=1;break;
      case 4:bad.record.length=1;break;
      case 5:strcpy(bad.name,"test.rfid");break;
      case 6:strcpy(bad.folder,"Boxes");break;
      case 7:strcpy(bad.destination,"test.rfid");break;
      case 8:bad.include_folders=true;break;
      case 9:bad.drive.frequency_hz=125000;break;
    }
    assert(rfid_service_start(&bad,&ticket)==ESP_ERR_INVALID_ARG&&!ticket);
  }
  task_fail=1;
  assert(rfid_service_start(&prepare,&ticket)==ESP_ERR_NO_MEM&&!ticket&&!rfid_service_is_active());
  reset();fail_step=1;
  assert(!rfid_service_start(&prepare,&ticket));finish(ticket);
  assert(wait_for(ticket,true).stage==RFID_STAGE_FAILED&&!prepare_calls);
  reset();hold_worker=1;
  assert(!rfid_service_start(&prepare,&ticket));
  assert(rfid_service_start(&prepare,&other)==ESP_ERR_INVALID_STATE&&!other);
  assert(!rfid_service_stop(ticket));hold_worker=0;finish(ticket);
  assert(wait_for(ticket,true).stage==RFID_STAGE_CANCELLED&&!prepare_calls);
  reset();hold_worker=1;
  assert(!rfid_service_start(&prepare,&ticket));
  assert(!rfid_service_detach(ticket));hold_worker=0;
  assert(!pthread_join(thread,NULL)&&!rfid_service_is_active()&&!prepare_calls);
  rfid_service_snapshot_t status;
  assert(rfid_service_status(ticket,&status)==ESP_ERR_NOT_FOUND);
  for(unsigned client=0;client<RFID_CLIENT_COUNT;client++){
    reset();
    rfid_service_request_t req=prepare;req.client=client;
    assert(!rfid_service_start(&req,&ticket));finish(ticket);
    status=wait_for(ticket,true);
    assert(prepare_calls==client+1&&!tx_count&&!rx_count&&!led_changes);
    assert(status.stage==RFID_STAGE_DONE&&!status.has_record&&!status.files.count&&!status.report[0]);
    assert(rfid_service_status_valid(ticket,req.operation,req.protocol,&status));
    for(unsigned i=0;i<6;i++){
      rfid_service_snapshot_t invalid=status;
      switch(i){
        case 0:invalid.read_flags=1;break;
        case 1:invalid.pulses=1;break;
        case 2:invalid.files.count=1;break;
        case 3:invalid.files.has_more=true;break;
        case 4:invalid.record.length=1;break;
        case 5:invalid.report[0]='x';break;
      }
      assert(!rfid_service_status_valid(ticket,req.operation,req.protocol,&invalid));
    }
    assert(!rfid_service_detach(ticket));
    assert(rfid_service_status(ticket,&status)==ESP_ERR_NOT_FOUND);
  }
}

static void file_completion(void) {
  reset();
  hold_listing=1;
  rfid_service_request_t listing=request(RFID_OPERATION_LIST);
  uint32_t active;
  assert(rfid_service_start(&listing,&active)==ESP_OK);
  assert(wait_for(active,false).active&&power);
  assert(rfid_service_stop(active)==ESP_OK);
  finish(active);
  hold_listing=0;
  rfid_service_snapshot_t cancelled=wait_for(active,true);
  assert(cancelled.stage==RFID_STAGE_CANCELLED&&!cancelled.error&&!cancelled.files.count);
  for (unsigned edit = 0; edit <= 1; edit++) {
    rfid_service_request_t req = request(edit ? RFID_OPERATION_EDIT : RFID_OPERATION_LOAD);
    strcpy(req.name, "test.rfid");
    reset();
    result_fault = 11;
    release_fail = 1;
    assert(!rfid_service_start(&req, &active));
    rfid_service_snapshot_t pending = wait_for(active, false);
    assert(pending.stage == RFID_STAGE_STOPPING && pending.active && pending.cleanup_error);
    assert(!pending.file_problem.code && !pending.file_problem.line && !pending.has_record);
    assert(rfid_service_status_valid(active, req.operation, req.protocol, &pending));
    release_fail = 0;
    assert(!rfid_service_stop(active));
    finish(active);
    rfid_service_snapshot_t done = wait_for(active, true);
    assert(done.stage == RFID_STAGE_FAILED && !done.has_record && !done.record.length);
    assert(done.error == (edit ? ESP_ERR_NOT_SUPPORTED : ESP_ERR_INVALID_RESPONSE));
    assert(done.file_problem.code == (edit ? RFID_FILE_PROBLEM_LEGACY : RFID_FILE_PROBLEM_NUL));
    assert(done.file_problem.line == (edit ? 17 : 512));
    assert(rfid_service_status_valid(active, req.operation, req.protocol, &done));
    reset();
    assert(!rfid_service_start(&req, &active));
    finish(active);
    done = wait_for(active, true);
    assert(done.stage == RFID_STAGE_DONE && !done.file_problem.code && !done.file_problem.line);
    assert(rfid_service_status_valid(active, req.operation, req.protocol, &done));
  }
  const unsigned operations[] = {RFID_OPERATION_LIST, RFID_OPERATION_LOAD, RFID_OPERATION_INFO,
                                 RFID_OPERATION_LAYOUT, RFID_OPERATION_PREPARE};
  for (unsigned i = 0; i < sizeof(operations) / sizeof(*operations); i++) {
    rfid_service_request_t req = request(operations[i]);
    if (req.operation == RFID_OPERATION_PREPARE) {
      req = (rfid_service_request_t){.operation=RFID_OPERATION_PREPARE,.protocol=RFID_PROTOCOL_AUTO};
    }
    if (req.operation == RFID_OPERATION_LOAD) strcpy(req.name, "test.rfid");
    if (req.operation == RFID_OPERATION_LAYOUT) {
      assert(rfid_service_start(&req,&active)==ESP_ERR_INVALID_ARG&&!active);
      req.timeout_ms=0;
      assert(rfid_service_start(&req,&active)==ESP_ERR_INVALID_ARG&&!active);
      req.record=(rfid_protocol_record_t){0};
      req.protocol=RFID_PROTOCOL_AUTO;
      assert(rfid_service_start(&req,&active)==ESP_ERR_INVALID_ARG&&!active);
      req.protocol=RFID_PROTOCOL_EM4100;
    }
    uint32_t ticket;
    reset();
    release_fail = 1;
    assert(rfid_service_start(&req, &ticket) == ESP_OK);
    rfid_service_snapshot_t pending = wait_for(ticket, false);
    assert(pending.stage == RFID_STAGE_STOPPING && pending.active && pending.cleanup_error);
    assert(!pending.files.count && !pending.report[0] && !pending.has_record && !pending.record.length);
    assert(rfid_service_stop(ticket) == ESP_OK);
    release_fail = 0;
    finish(ticket);
    rfid_service_snapshot_t done = wait_for(ticket, true);
    assert(done.stage == RFID_STAGE_DONE);
    if (req.operation == RFID_OPERATION_LIST) assert(done.files.count == 1);
    if (req.operation == RFID_OPERATION_LOAD) assert(done.has_record && done.record.length == 5);
    if (req.operation == RFID_OPERATION_INFO) assert(!strcmp(done.report, "Report"));
    if (req.operation == RFID_OPERATION_LAYOUT) assert(!strcmp(done.report, "Layout"));
    reset();
    fail_step = 2;
    assert(rfid_service_start(&req, &ticket) == ESP_OK);
    finish(ticket);
    done = wait_for(ticket, true);
    assert(done.stage == RFID_STAGE_FAILED && done.error == ESP_FAIL);
    assert(!done.files.count && !done.report[0] && !done.has_record && !done.record.length);
  }
}

static void config_checks(void){
 rfid_service_request_t req={.client=RFID_CLIENT_HOST_LINK,.operation=RFID_OPERATION_CONFIG,
   .protocol=RFID_PROTOCOL_AUTO,.target=RFID_PROGRAM_EM4305};
 uint32_t ticket=0;
 reset();
 for(unsigned i=0;i<7;i++){
  rfid_service_request_t bad=req;
  switch(i){
   case 0:bad.target=RFID_PROGRAM_T5577;break;
   case 1:bad.protocol=RFID_PROTOCOL_EM4100;break;
   case 2:bad.timeout_ms=10;break;
   case 3:bad.record.length=1;break;
   case 4:strcpy(bad.name,"test.rfid");break;
   case 5:strcpy(bad.destination,"test.rfid");break;
   case 6:bad.target=RFID_PROGRAM_COUNT;break;
  }
  assert(rfid_service_start(&bad,&ticket)==(i?ESP_ERR_INVALID_ARG:ESP_ERR_NOT_SUPPORTED));
  assert(!ticket&&!tx_count&&!power&&!reserve&&!rx_count);
 }
 assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);
 rfid_service_snapshot_t state=wait_for(ticket,true);
 assert(state.stage==RFID_STAGE_DONE&&!state.error&&!state.has_record&&!state.write_submitted);
 assert(strstr(state.report,"EM4305  Word 4\nReply parity  OK")&&strstr(state.report,"Write login  Required"));
 assert(state.pulses&&rx_count==1&&tx_count==1&&rx_starts==1&&!reports&&!carrier);
 int steps=current_step;
 for(int i=1;i<=steps;i++){
  reset();fail_step=i;
  assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);state=wait_for(ticket,true);
  assert(state.stage==RFID_STAGE_FAILED&&state.error&&!state.report[0]&&!state.write_submitted&&tx_count<=1);
 }
 for(int failure=0;failure<4;failure++){
  reset();config_invalid=failure==0;no_pulses=failure==1;config_tx_stall=failure==2;open_delay_ms=failure==3?300:0;
  assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);state=wait_for(ticket,true);
  assert(state.error==(failure?ESP_ERR_TIMEOUT:ESP_ERR_INVALID_RESPONSE));
  assert(state.stage==RFID_STAGE_FAILED&&!state.report[0]&&!state.has_record&&!state.write_submitted);
  assert(tx_count==(failure==3?0:1)&&rx_count<=1);
 }
 reset();config_hold=1;stop_fail=1;
 assert(rfid_service_start(&req,&ticket)==ESP_OK);
 assert(wait_for(ticket,false).active);
 assert(rfid_service_stop(ticket)==ESP_OK);config_hold=0;
 for(int i=0;i<10000;i++){
  assert(rfid_service_status(ticket,&state)==ESP_OK);
  if(state.cleanup_error)break;
  usleep(100);
 }
 assert(state.active&&state.stage==RFID_STAGE_STOPPING&&state.cleanup_error&&!state.report[0]);
 assert(rmt&&reserve&&power&&tx_count==1);
 uint32_t other;
 assert(rfid_service_start(&req,&other)==ESP_ERR_INVALID_STATE&&!other);
 stop_fail=0;assert(rfid_service_stop(ticket)==ESP_OK);finish(ticket);state=wait_for(ticket,true);
 assert(state.stage==RFID_STAGE_CANCELLED&&!state.report[0]&&!state.has_record&&tx_count==1);
 reset();hold_worker=1;
 assert(rfid_service_start(&req,&ticket)==ESP_OK);
 assert(rfid_service_detach(ticket)==ESP_OK);hold_worker=0;
 assert(!pthread_join(thread,NULL));
 assert(rfid_service_status(ticket,&state)==ESP_ERR_NOT_FOUND&&!state.report[0]&&!tx_count&&!power);
}
static void read_events(const rfid_service_snapshot_t *state,uint32_t count,const uint8_t *suffix) {
 const rfid_service_read_activity_t *a=&state->read_activity;
 assert(a->event_count==count);
 uint8_t size=rfid_service_history_size(a);
 assert(size==(count>8?8:count));
 if(size)assert(!memcmp(a->events,suffix,size));
 for(unsigned i=size;i<8;i++)assert(a->events[i]==RFID_READ_EVENT_NONE);
}
static void read_progress(void) {
 const uint8_t cancel_order[]={RFID_READ_EVENT_ASK,RFID_READ_EVENT_CANDIDATE_START,
   RFID_READ_EVENT_SIGNAL_START,RFID_READ_EVENT_CANDIDATE_END,RFID_READ_EVENT_SIGNAL_END,
   RFID_READ_EVENT_PSK};
 for(unsigned fixture=1;fixture<=3;fixture++){
  reset();
  rfid_service_request_t req=request(RFID_OPERATION_READ);
  req.protocol=RFID_PROTOCOL_AUTO;req.timeout_ms=4000;
  decode_fail=1;sense_fixture=fixture;hold_read=3;candidate=fixture==1;
  uint32_t ticket=0;
  assert(rfid_service_start(&req,&ticket)==ESP_OK);
  for(unsigned n=0;n<10000&&!read_barrier;n++)usleep(100);
  assert(read_barrier&&clock_us==460000);
  rfid_service_snapshot_t status=wait_for(ticket,false);
  assert(status.active&&!status.has_record&&status.pulses==128);
  uint8_t expected=RFID_READ_AUTO|RFID_READ_ASK;
  if(fixture==1)expected|=RFID_READ_SIGNAL|RFID_READ_CANDIDATE;
  assert(status.read_flags==expected);
  assert(led_activity==(fixture==1?LED_ACTIVITY_RFID_READ_MASK:LED_ACTIVITY_RFID));
  assert(led_changes==(fixture==1?3:1));
  assert(status.read_activity.ask_starts==1&&!status.read_activity.psk_starts);
  assert(status.read_activity.last_mode==RFID_READ_ASK);
  assert(status.read_activity.signal_starts==(fixture==1));
  assert(status.read_activity.candidate_starts==(fixture==1));
  read_events(&status,fixture==1?3:1,cancel_order);
  assert(rfid_service_stop(ticket)==ESP_OK);
  hold_read=0;finish(ticket);
  status=wait_for(ticket,true);
  assert(status.stage==RFID_STAGE_CANCELLED&&!status.read_flags&&!status.has_record);
  assert(status.read_activity.signal_starts==(fixture==1));
  assert(status.read_activity.candidate_starts==(fixture==1));
  read_events(&status,fixture==1?5:1,cancel_order);
  assert(!led_activity && led_changes==(fixture==1?4:2));
 }
 for(unsigned blocked=3;blocked<=5;blocked++){
  reset();
  rfid_service_request_t input=request(RFID_OPERATION_READ);
  input.client=RFID_CLIENT_HOST_LINK;input.protocol=RFID_PROTOCOL_ASK;
  input.timeout_ms=2000;decode_fail=1;sense_fixture=5;hold_read=blocked;
  uint32_t active=0;
  assert(!rfid_service_start(&input,&active));
  for(unsigned n=0;n<10000&&!read_barrier;n++)usleep(100);
  assert(read_barrier);
  assert(led_activity==(LED_ACTIVITY_RFID | (blocked<5?LED_ACTIVITY_RFID_SIGNAL:0)));
  assert(led_changes==(blocked<5?2:3));
  assert(!rfid_service_detach(active));hold_read=0;
  assert(!pthread_join(thread,NULL));
  assert(!led_activity&&!power&&!reserve&&!rmt&&!rfid_service_is_active());
 }
 reset();rfid_service_request_t req=request(RFID_OPERATION_READ);
 req.protocol=RFID_PROTOCOL_AUTO;req.timeout_ms=4000;
 decode_fail=1;sense_fixture=1;hold_read=402;candidate=1;
 uint32_t ticket=0;
 assert(rfid_service_start(&req,&ticket)==ESP_OK);
 for(unsigned n=0;n<10000&&!read_barrier;n++)usleep(100);
 assert(read_barrier&&rx_starts==2&&clock_us>=2950000&&carrier==62500);
 rfid_service_snapshot_t state=wait_for(ticket,false);
 assert(state.read_activity.ask_starts==1&&state.read_activity.psk_starts==1);
 assert(state.read_activity.signal_starts==1&&state.read_activity.candidate_starts==1);
 assert(state.read_activity.last_mode==RFID_READ_PSK);
 assert(state.read_flags==(RFID_READ_AUTO|RFID_READ_PSK));
 read_events(&state,6,cancel_order);
 assert(led_activity==LED_ACTIVITY_RFID&&led_changes==5);
 assert(rfid_service_stop(ticket)==ESP_OK);
 hold_read=0;finish(ticket);
 assert(wait_for(ticket,true).stage==RFID_STAGE_CANCELLED);
 reset();decode_fail=1;sense_fixture=4;req.timeout_ms=10;req.protocol=RFID_PROTOCOL_PSK;
 assert(!rfid_service_start(&req,&ticket));finish(ticket);state=wait_for(ticket,true);
 assert(state.stage==RFID_STAGE_FAILED&&state.error==ESP_ERR_TIMEOUT&&!state.read_flags);
 assert(state.pulses==512&&state.read_activity.signal_starts==2&&!state.read_activity.candidate_starts);
 assert(!state.read_activity.ask_starts&&state.read_activity.psk_starts==1);
 assert(state.read_activity.last_mode==RFID_READ_PSK);
 const uint8_t transient[]={RFID_READ_EVENT_PSK,RFID_READ_EVENT_SIGNAL_START,RFID_READ_EVENT_SIGNAL_END,
                            RFID_READ_EVENT_SIGNAL_START,RFID_READ_EVENT_SIGNAL_END};
 read_events(&state,5,transient);
 reset();decode_fail=1;sense_fixture=4;req.timeout_ms=50;
 assert(!rfid_service_start(&req,&ticket));finish(ticket);state=wait_for(ticket,true);
 assert(state.stage==RFID_STAGE_FAILED&&state.read_activity.signal_starts==10);
 read_events(&state,21,(uint8_t[]){3,4,3,4,3,4,3,4});
 assert(!led_activity && led_changes==2);
 reset();req.protocol=RFID_PROTOCOL_ASK;req.timeout_ms=10;
 assert(!rfid_service_start(&req,&ticket));finish(ticket);state=wait_for(ticket,true);
 assert(state.stage==RFID_STAGE_DONE&&!state.read_flags&&state.has_record);
 assert(state.read_activity.ask_starts==1&&!state.read_activity.psk_starts);
 assert(!state.read_activity.signal_starts&&state.read_activity.candidate_starts==1);
 const uint8_t success[]={RFID_READ_EVENT_ASK,RFID_READ_EVENT_CANDIDATE_START,
                          RFID_READ_EVENT_CANDIDATE_END,RFID_READ_EVENT_DONE};
 read_events(&state,4,success);
 reset();release_fail=1;
 assert(!rfid_service_start(&req,&ticket));
 for(unsigned n=0;n<10000;n++){
  assert(!rfid_service_status(ticket,&state));
  if(state.cleanup_error)break;
  usleep(100);
 }
 assert(state.stage==RFID_STAGE_STOPPING&&state.cleanup_error&&state.active&&!state.has_record);
 read_events(&state,3,success);
 assert(!led_activity && led_changes==2);
 assert(!rfid_service_stop(ticket));release_fail=0;finish(ticket);state=wait_for(ticket,true);
 assert(state.stage==RFID_STAGE_DONE&&state.has_record);
 read_events(&state,4,success);
 reset();open_delay_ms=20;
 assert(!rfid_service_start(&req,&ticket));finish(ticket);state=wait_for(ticket,true);
 assert(state.error==ESP_ERR_TIMEOUT&&!state.read_activity.ask_starts&&!state.read_activity.last_mode);
 read_events(&state,0,NULL);
 assert(!led_activity && !led_changes);
}
static void folder_checks(void){
 reset();
 uint32_t ticket=0;
 rfid_service_request_t req={.client=RFID_CLIENT_HOST_LINK,.operation=RFID_OPERATION_LIST,
                              .protocol=RFID_PROTOCOL_AUTO,.include_folders=true};
 strcpy(req.name,"A");strcpy(req.folder,"Boxes");
 assert(!rfid_service_start(&req,&ticket));
 strcpy(req.folder,"Mutated");finish(ticket);
 rfid_service_snapshot_t result=wait_for(ticket,true);
 assert(result.stage==RFID_STAGE_DONE&&result.files.is_folder[0]&&!strcmp(result.files.names[0],"B"));
 assert(rfid_service_start(&req,&ticket)==ESP_ERR_INVALID_ARG&&!ticket);
 strcpy(req.folder,"日本");
 assert(rfid_service_start(&req,&ticket)==ESP_ERR_NOT_SUPPORTED&&!ticket);
 memset(req.folder,'A',sizeof(req.folder));
 assert(rfid_service_start(&req,&ticket)==ESP_ERR_INVALID_ARG&&!ticket);
 strcpy(req.folder,"Boxes");strcpy(req.name,"A/B");
 assert(rfid_service_start(&req,&ticket)==ESP_ERR_INVALID_ARG&&!ticket);
 req.include_folders=false;req.name[0]=0;
 assert(rfid_service_start(&req,&ticket)==ESP_ERR_INVALID_ARG&&!ticket);
 req.operation=RFID_OPERATION_FIELD;req.timeout_ms=100;
 assert(rfid_service_start(&req,&ticket)==ESP_ERR_INVALID_ARG&&!ticket);
 req.include_folders=true;req.folder[0]=0;
 assert(rfid_service_start(&req,&ticket)==ESP_ERR_INVALID_ARG&&!ticket);
}
static void favorites_checks(void){
 uint32_t ticket;
 rfid_service_request_t req={.operation=RFID_OPERATION_FAVORITES,.protocol=RFID_PROTOCOL_AUTO,
                             .folder="Boxes",.name="A.raw",.favorite={RFID_FAVORITE_PIN,0}};
 for(unsigned i=0;i<12;i++){
  rfid_service_request_t bad=req;
  if(i==0)bad.protocol=0;
  if(i==1)bad.record.length=1;
  if(i==2)bad.timeout_ms=1;
  if(i==3)bad.target=1;
  if(i==4)bad.favorite.action=RFID_FAVORITE_COUNT;
  if(i==5)bad.favorite.page=1;
  if(i==6)bad.favorite.action=RFID_FAVORITE_LIST;
  if(i==7)strcpy(bad.folder,"assets");
  if(i==8)strcpy(bad.name,"bad.txt");
  if(i==9)strcpy(bad.destination,"Boxes");
  if(i==10)bad.include_folders=true;
  if(i==11)bad.operation=RFID_OPERATION_FILE_INFO;
  assert(rfid_service_start(&bad,&ticket)==ESP_ERR_INVALID_ARG&&!ticket);
 }
 rfid_service_selection_t sel={.reader=req.protocol,.folder=req.folder,.after=req.name,
                               .favorite=req.favorite};
 for(unsigned fault=0;fault<=6;fault++){
  reset();result_fault=fault;
  assert(!rfid_service_start(&req,&ticket));finish(ticket);
  rfid_service_snapshot_t s=wait_for(ticket,true);
  assert(!s.has_record&&!s.pulses&&!tx_count&&!rx_count&&!power);
  assert(rfid_service_status_matches(ticket,req.operation,&sel,&s));
  assert(s.stage==(fault?RFID_STAGE_FAILED:RFID_STAGE_DONE));
  if(fault){
   assert(s.error==(fault==6?ESP_ERR_INVALID_SIZE:ESP_ERR_INVALID_RESPONSE));
   assert(!s.favorites.total&&!s.favorites.paths.count);
   s.favorites.total=1;
  }else{
   assert(s.favorites.total==1&&!s.favorites.position);
   s.favorites.paths.count=0;
  }
  assert(!rfid_service_status_matches(ticket,req.operation,&sel,&s));
 }
 reset();hold_listing=1;
 assert(!rfid_service_start(&req,&ticket));
 rfid_service_snapshot_t current=wait_for(ticket,false);
 assert(current.active&&power&&!current.favorites.paths.count);
 assert(!rfid_service_stop(ticket));finish(ticket);hold_listing=0;
 current=wait_for(ticket,true);
 assert(current.stage==RFID_STAGE_CANCELLED&&!power&&!current.error);
 assert(rfid_service_status_matches(ticket,req.operation,&sel,&current));
 assert(!rfid_service_start(&req,&ticket));finish(ticket);
 assert(wait_for(ticket,true).stage==RFID_STAGE_DONE);
 reset();
}
static void organization_checks(void){
 uint32_t ticket=0;
 const rfid_operation_t ops[]={RFID_OPERATION_CREATE_FOLDER,RFID_OPERATION_MOVE,RFID_OPERATION_MOVE,
                               RFID_OPERATION_RAW_RENAME,RFID_OPERATION_RAW_DELETE};
 for(unsigned op=0;op<sizeof(ops)/sizeof(*ops);op++){
  rfid_service_request_t req={.client=op%RFID_CLIENT_COUNT,.operation=ops[op],
                              .protocol=RFID_PROTOCOL_AUTO,.folder="Boxes"};
  if(op)strcpy(req.name,op==1?"A.rfid":"A.raw");
  if(op==2){req.folder[0]=0;strcpy(req.destination,"Boxes");}
  if(op==3)strcpy(req.destination,"B.RAW");
  for(unsigned i=0;i<9;i++){
   rfid_service_request_t bad=req;
   if(i==0)bad.protocol=RFID_PROTOCOL_EM4100;
   if(i==1)bad.record.length=1;
   if(i==2)bad.target=RFID_PROGRAM_EM4305;
   if(i==3)bad.timeout_ms=1;
   if(i==4)bad.include_folders=true;
   if(i==5)strcpy(bad.name,"invalid.txt");
   if(i==6)strcpy(bad.folder,"Box/assets");
   if(i==7)strcpy(bad.destination,"../Boxes");
   if(i==8){
    if(op==3)strcpy(bad.destination,"a.RAW");
    else if(op==4)strcpy(bad.name,"A.rfid");
    else strcpy(bad.folder,bad.destination);
   }
   assert(rfid_service_start(&bad,&ticket)==ESP_ERR_INVALID_ARG&&!ticket);
  }
  for(unsigned i=0;i<2;i++){
   reset();result_fault=i;
   assert(!rfid_service_start(&req,&ticket));finish(ticket);
   rfid_service_snapshot_t s=wait_for(ticket,true);
   assert(rfid_service_status_valid(ticket,req.operation,req.protocol,&s));
   assert(!s.has_record&&!s.pulses&&!s.report[0]&&!tx_count&&!rx_count&&!power);
   assert(s.stage==(i?RFID_STAGE_FAILED:RFID_STAGE_DONE));
   if(i)assert(s.error==(op?ESP_ERR_NOT_FOUND:RFID_FILE_ERR_NAME_IN_USE));
   s.pulses=1;assert(!rfid_service_status_valid(ticket,req.operation,req.protocol,&s));
  }
  if(op==3)strcpy(req.destination,"日本.raw");
  else if(op&&op!=4)strcpy(req.destination,"日本");
  else strcpy(req.folder,"日本");
  assert(rfid_service_start(&req,&ticket)==ESP_ERR_NOT_SUPPORTED&&!ticket);
 }
}
static void search_checks(void){
 uint32_t ticket;
 rfid_service_request_t req={.operation=RFID_OPERATION_SEARCH,.protocol=RFID_PROTOCOL_AUTO,
                             .folder="Boxes",.name="Test.raw",.query="tEst"};
 for(unsigned i=0;i<9;i++){
  rfid_service_request_t bad=req;
  if(i==0)bad.protocol=RFID_PROTOCOL_EM4100;
  if(i==1)bad.record.length=1;
  if(i==2)bad.target=RFID_PROGRAM_EM4305;
  if(i==3)bad.timeout_ms=1;
  if(i==4)bad.include_folders=true;
  if(i==5)bad.query[0]=0;
  if(i==6)strcpy(bad.query,"noMatch");
  if(i==7)strcpy(bad.folder,"assets");
  if(i==8)bad.name[0]=0;
  assert(rfid_service_start(&bad,&ticket)==ESP_ERR_INVALID_ARG&&!ticket);
 }
 rfid_service_selection_t sel={.reader=RFID_PROTOCOL_AUTO,.folder="Boxes",.after="Test.raw",.query="tEst"};
 for(unsigned i=0;i<7;i++){
  reset();result_fault=i==6?0:i;req.client=i%RFID_CLIENT_COUNT;
  expect_archive=req.is_archive=sel.is_archive=i>=5;
  assert(!rfid_service_start(&req,&ticket));finish(ticket);
  rfid_service_snapshot_t s=wait_for(ticket,true);
  assert(rfid_service_status_matches(ticket,req.operation,&sel,&s));
  assert(!s.has_record&&!s.pulses&&!tx_count&&!rx_count&&!power);
  if(!result_fault){
   assert(s.stage==RFID_STAGE_DONE&&s.paths.count==1&&!strcmp(s.paths.entries[0].name,"Test.rfid"));
   assert(!rfid_service_status_valid(ticket,req.operation,RFID_PROTOCOL_AUTO,&s));
   s.write_submitted=true;
   assert(!rfid_service_status_matches(ticket,req.operation,&sel,&s));
  }else{
   assert(s.stage==RFID_STAGE_FAILED&&!s.paths.count&&!s.paths.entries[0].name[0]);
   assert(s.error==(i==4?ESP_ERR_NO_MEM:ESP_ERR_INVALID_RESPONSE));
  }
 }
 reset();hold_listing=1;
 assert(!rfid_service_start(&req,&ticket));
 rfid_service_snapshot_t s=wait_for(ticket,false);
 assert(s.active&&power&&rfid_service_status_matches(ticket,req.operation,&sel,&s));
 assert(!s.paths.count&&!s.paths.entries[0].name[0]);
 uint32_t other;
 assert(rfid_service_start(&req,&other)==ESP_ERR_INVALID_STATE&&!other);
 assert(!rfid_service_stop(ticket));finish(ticket);hold_listing=0;
 s=wait_for(ticket,true);
 assert(!power&&!s.paths.count&&s.stage==RFID_STAGE_CANCELLED);
 expect_archive=false;
}
static void file_info_checks(void){
 uint32_t ticket;
 rfid_service_request_t req={.operation=RFID_OPERATION_FILE_INFO,.protocol=RFID_PROTOCOL_AUTO,
                             .folder="Boxes",.name="A.raw"};
 for(unsigned i=0;i<9;i++){
  rfid_service_request_t bad=req;
  if(i==0)bad.protocol=RFID_PROTOCOL_EM4100;
  if(i==1)bad.record.length=1;
  if(i==2)bad.target=RFID_PROGRAM_EM4305;
  if(i==3)bad.timeout_ms=1;
  if(i==4)bad.include_folders=true;
  if(i==5)strcpy(bad.destination,"B.raw");
  if(i==6)strcpy(bad.name,"B.txt");
  if(i==7)strcpy(bad.name,"../A.rfid");
  if(i==8)bad.name[0]=0;
  assert(rfid_service_start(&bad,&ticket)==ESP_ERR_INVALID_ARG&&!ticket);
 }
 for(unsigned op=0;op<RFID_OPERATION_COUNT;op++){
  rfid_service_request_t bad=req;bad.is_archive=true;bad.operation=op;
  if(rfid_service_allows_archive(op))strcpy(bad.folder,"Boxes/ASSETS");
  assert(!rfid_service_file_request_valid(&bad));
  assert(rfid_service_start(&bad,&ticket)==ESP_ERR_INVALID_ARG&&!ticket);
 }
 for(unsigned i=0;i<4;i++){
  reset();result_fault=i<2?0:i-1;
  expect_archive=req.is_archive=i%2;
  req.client=i%RFID_CLIENT_COUNT;
  strcpy(req.name,i%2?"A.rfid":"A.raw");
  assert(!rfid_service_start(&req,&ticket));finish(ticket);
  rfid_service_snapshot_t status=wait_for(ticket,true);
  assert(rfid_service_status_valid(ticket,req.operation,req.protocol,&status));
  assert(!status.has_record&&!status.pulses&&!tx_count&&!rx_count&&!power);
  if(i<2){
   assert(status.stage==RFID_STAGE_DONE&&!strcmp(status.report,"Size  81 bytes"));
   status.read_flags=1;
   assert(!rfid_service_status_valid(ticket,req.operation,req.protocol,&status));
  }else{
   assert(status.stage==RFID_STAGE_FAILED&&!status.report[0]);
   assert(status.error==(i==2?ESP_ERR_INVALID_RESPONSE:ESP_ERR_NOT_FOUND));
  }
 }
 expect_archive=false;
}
static void raw_checks(bool pair){
 uint32_t ticket;
 rfid_service_request_t req={.operation=RFID_OPERATION_RAW_LIST,.protocol=RFID_PROTOCOL_AUTO,
    .folder="Boxes",.include_folders=true};
 for(int i=0;i<2;i++){
  reset();result_fault=i;
  assert(!rfid_service_start(&req,&ticket));finish(ticket);
  rfid_service_snapshot_t status=wait_for(ticket,true);
  assert(status.stage==(i?RFID_STAGE_FAILED:RFID_STAGE_DONE));
  assert(status.files.count==!i&&!tx_count&&!rx_count&&!status.has_record);
 }
 req.include_folders=false;
 assert(rfid_service_start(&req,&ticket)==ESP_ERR_INVALID_ARG&&!ticket);
 req.operation=pair?RFID_OPERATION_RAW_PAIR:RFID_OPERATION_RAW_ANALYZE;
 assert(rfid_service_start(&req,&ticket)==ESP_ERR_INVALID_ARG&&!ticket);
 strcpy(req.name,"A.rfid");
 assert(rfid_service_start(&req,&ticket)==ESP_ERR_INVALID_ARG&&!ticket);
 strcpy(req.name,"A.raw");
 if(pair){
  assert(rfid_service_start(&req,&ticket)==ESP_ERR_INVALID_ARG&&!ticket);
  strcpy(req.name,"A.PsK.raw");
 }
 const rfid_file_raw_part_t part=pair?RFID_RAW_PART_PSK:RFID_RAW_PART_NONE;
 for(unsigned i=0;i<6;i++){
  rfid_service_request_t bad=req;
  if(i==0)bad.protocol=RFID_PROTOCOL_EM4100;
  if(i==1)bad.record.length=1;
  if(i==2)bad.target=RFID_PROGRAM_EM4305;
  if(i==3)bad.timeout_ms=1;
  if(i==4)bad.include_folders=true;
  if(i==5)strcpy(bad.destination,"B.raw");
  assert(rfid_service_start(&bad,&ticket)==ESP_ERR_INVALID_ARG&&!ticket);
 }
 reset();hold_listing=1;
 assert(!rfid_service_start(&req,&ticket));
 rfid_service_snapshot_t busy=wait_for(ticket,false);
 assert(busy.active&&!busy.report[0]&&!busy.pulses&&power);
 assert(!rfid_service_status(ticket,&busy)&&busy.raw.offset==1536&&busy.raw.size==4096);
 assert(!busy.raw.issue&&busy.raw.part==part&&rfid_service_raw_progress_valid(&busy));
 assert(!rfid_service_stop(ticket));finish(ticket);hold_listing=0;
 busy=wait_for(ticket,true);
 assert(busy.stage==RFID_STAGE_CANCELLED&&!busy.report[0]&&!busy.has_record);
 assert(!busy.raw.size&&!busy.raw.offset&&!busy.raw.issue&&!busy.raw.part);
 reset();result_fault=1;release_fail=1;
 assert(!rfid_service_start(&req,&ticket));
 busy=wait_for(ticket,false);
 assert(busy.cleanup_error&&busy.stage==RFID_STAGE_STOPPING&&!busy.raw.issue&&!busy.raw.size&&!busy.raw.part);
 release_fail=0;assert(!rfid_service_stop(ticket));finish(ticket);
 busy=wait_for(ticket,true);
 assert(busy.stage==RFID_STAGE_FAILED&&!busy.report[0]&&!busy.has_record&&!busy.pulses);
 assert(busy.raw.issue==RFID_RAW_ISSUE_BLOCK_LENGTH&&busy.raw.size==4096&&busy.raw.offset==24);
 assert(busy.raw.part==part&&rfid_service_raw_progress_valid(&busy));
 assert(rfid_service_can_inspect_file(&busy));
 reset();expect_archive=req.is_archive=true;
 assert(!rfid_service_start(&req,&ticket));finish(ticket);
 busy=wait_for(ticket,true);
 expect_archive=req.is_archive=false;
 assert(busy.stage==RFID_STAGE_DONE&&!strcmp(busy.report,"Pairs  3")&&!rx_count&&!tx_count);
 assert(busy.raw.offset==4096&&busy.raw.size==4096&&!busy.raw.issue&&busy.raw.part==part);
 assert(rfid_service_status_valid(ticket,req.operation,req.protocol,&busy));
}
static void locate_checks(bool raw){
  reset();
  rfid_service_request_t req={.client=RFID_CLIENT_HOST_LINK,.operation=RFID_OPERATION_LOCATE,
      .protocol=RFID_PROTOCOL_AUTO,.folder="Boxes",.name="C.rfid",.include_folders=true};
  if(raw){req.operation=RFID_OPERATION_RAW_LOCATE;strcpy(req.name,"C.raw");}
  uint32_t ticket=0;
  for(unsigned i=0;i<9;i++){
    rfid_service_request_t bad=req;
    switch(i){
      case 0: bad.include_folders=false;break;
      case 1: bad.name[0]=0;break;
      case 2: bad.target=RFID_PROGRAM_EM4305;break;
      case 3: bad.record.length=1;break;
      case 4: bad.protocol=RFID_PROTOCOL_EM4100;break;
      case 5: bad.timeout_ms=1;break;
      case 6: strcpy(bad.name,"B/C");break;
      case 7: strcpy(bad.destination,"Other.rfid");break;
      case 8: bad.drive.frequency_hz=1;break;
    }
    assert(rfid_service_start(&bad,&ticket)==ESP_ERR_INVALID_ARG&&!ticket);
  }
  for(unsigned i=0;i<=3;i++){
    reset();result_fault=i;
    req.client=i%RFID_CLIENT_COUNT;
    assert(!rfid_service_start(&req,&ticket));
    finish(ticket);
    rfid_service_snapshot_t status=wait_for(ticket,true);
    const rfid_service_selection_t selection={.reader=RFID_PROTOCOL_AUTO,.folder="Boxes",.after=req.name};
    assert(rfid_service_status_matches(ticket,req.operation,&selection,&status));
    assert(!status.has_record&&!status.pulses&&!status.read_flags&&!tx_count&&!rx_count);
    if(!i){
      assert(status.stage==RFID_STAGE_DONE&&status.files.position==9);
      assert(!strcmp(status.files.cursor,raw?"A.raw":"A.rfid")&&!strcmp(status.files.names[1],req.name));
      assert(!rfid_service_status_valid(ticket,req.operation,RFID_PROTOCOL_AUTO,&status));
      status.read_flags=1;
      assert(!rfid_service_status_matches(ticket,req.operation,&selection,&status));
    }else{
      assert(status.stage==RFID_STAGE_FAILED&&!status.files.count&&!status.files.position);
      assert(!status.files.cursor[0]&&!status.files.names[0][0]);
      assert(status.error==(i==3?ESP_ERR_NOT_FOUND:ESP_ERR_INVALID_RESPONSE));
    }
  }
  reset();hold_listing=1;
  assert(!rfid_service_start(&req,&ticket));
  rfid_service_snapshot_t busy=wait_for(ticket,false);
  assert(busy.active&&!busy.files.count&&power);
  const rfid_service_selection_t selection={.reader=RFID_PROTOCOL_AUTO,.folder="Boxes",.after=req.name};
  assert(rfid_service_status_matches(ticket,req.operation,&selection,&busy));
  assert(!rfid_service_status_valid(ticket,req.operation,RFID_PROTOCOL_AUTO,&busy));
  for(unsigned i=0;i<9;i++){
    rfid_service_snapshot_t stale=busy;
    rfid_service_selection_t wrong=selection;
    switch(i){
      case 0: wrong.folder=NULL;break;
      case 1: wrong.after=NULL;break;
      case 2: wrong.after="";break;
      case 3: wrong.reader=RFID_PROTOCOL_EM4100;break;
      case 4: stale.files.count=1;break;
      case 5: stale.files.has_more=true;break;
      case 6: stale.files.position=8;break;
      case 7: stale.files.cursor[0]='A';break;
      case 8: stale.files.names[0][0]='A';break;
    }
    assert(!rfid_service_status_matches(ticket,req.operation,&wrong,&stale));
    assert(rfid_service_lifecycle_valid(ticket,req.operation,&stale));
  }
  uint32_t rejected=0;
  assert(rfid_service_start(&req,&rejected)==ESP_ERR_INVALID_STATE&&!rejected);
  assert(!rfid_service_stop(ticket));finish(ticket);hold_listing=0;
  rfid_service_snapshot_t cancelled=wait_for(ticket,true);
  assert(cancelled.stage==RFID_STAGE_CANCELLED&&!cancelled.files.count&&!cancelled.files.position);
  assert(!cancelled.files.cursor[0]&&!cancelled.files.names[0][0]&&!power);
  assert(!rfid_service_start(&req,&ticket));finish(ticket);
  assert(wait_for(ticket,true).stage==RFID_STAGE_DONE);
}
static void text_result_checks(void){
 uint32_t ticket;
 for(int mode=1;mode<=13;++mode){
  reset();
  result_fault=mode;
  rfid_service_request_t req={.client=RFID_CLIENT_UI,.operation=RFID_OPERATION_LIST,
                              .protocol=RFID_PROTOCOL_AUTO};
  if(mode<=5||mode==12){
   req.include_folders=true;
   strcpy(req.folder,"Boxes");strcpy(req.name,"A");
  }else if(mode>=7&&mode<=11){
   req.operation=RFID_OPERATION_LAYOUT;
   req.protocol=RFID_PROTOCOL_EM4100;
  }
  assert(!rfid_service_start(&req,&ticket));finish(ticket);
  rfid_service_snapshot_t result=wait_for(ticket,true);
  assert(!result.active&&!result.has_record&&!result.cleanup_error);
  if(mode==5){
   assert(result.stage==RFID_STAGE_DONE&&result.files.is_folder[0]);
   assert(strlen(req.folder)+1+strlen(result.files.names[0])==RFID_FILE_NAME_SIZE-1);
  }else if(mode==11){
   assert(result.stage==RFID_STAGE_DONE&&!strcmp(result.report,"Layout"));
  }else{
   assert(result.stage==RFID_STAGE_FAILED&&result.error==ESP_ERR_INVALID_RESPONSE);
   assert(!result.files.count&&!result.files.has_more&&!result.report[0]);
  }
  assert(!rfid_service_detach(ticket));
 }
}
static void measurement_checks(void) {
 folder_checks();
 locate_checks(false);locate_checks(true);
 file_info_checks();
 search_checks();
 organization_checks();
 favorites_checks();
 raw_checks(false);raw_checks(true);
 text_result_checks();
 const rfid_service_drive_t initial={125000,500}, next={123400,456};
 uint32_t ticket=0,other=0;
 rfid_service_request_t req={.operation=RFID_OPERATION_FIELD,.protocol=RFID_PROTOCOL_AUTO,
                              .timeout_ms=300,.client=RFID_CLIENT_HOST_LINK};
 reset();
 assert(rfid_service_adjust(RFID_CLIENT_COUNT,1,&next)==ESP_ERR_INVALID_ARG);
 assert(rfid_service_adjust(req.client,0,&next)==ESP_ERR_INVALID_ARG);
 assert(rfid_service_adjust(req.client,1,NULL)==ESP_ERR_INVALID_ARG);
 assert(rfid_service_adjust(req.client,1,&next)==ESP_ERR_INVALID_STATE);
 for(unsigned i=0;i<10;i++){
  rfid_service_request_t bad=req;
  if(i==0)bad.timeout_ms=0;
  if(i==1)bad.timeout_ms=299;
  if(i==2)bad.timeout_ms=120100;
  if(i==3)bad.protocol=RFID_PROTOCOL_ASK;
  if(i==4)bad.record.length=1;
  if(i==5)bad.target=RFID_PROGRAM_EM4305;
  if(i==6)bad.drive=initial;
  if(i==7)strcpy(bad.name,"test.txt");
  if(i==8)strcpy(bad.destination,"test.txt");
  if(i==9)bad.operation=RFID_OPERATION_TUNE;
  assert(rfid_service_start(&bad,&ticket)==ESP_ERR_INVALID_ARG&&!ticket&&!power);
 }
 const rfid_service_drive_t invalid[]={{62499,100},{140001,500},{125000,99},{125000,901}};
 for(unsigned i=0;i<4;i++){
  rfid_service_request_t bad=req;bad.operation=RFID_OPERATION_TUNE;bad.drive=invalid[i];
  assert(rfid_service_start(&bad,&ticket)==ESP_ERR_INVALID_ARG&&!ticket);
  assert(rfid_service_adjust(req.client,1,&invalid[i])==ESP_ERR_INVALID_ARG);
 }
 const uint32_t frequencies[]={62500,79999,80000,180000,200000,200001};
 for(unsigned i=0;i<sizeof(frequencies)/sizeof(*frequencies);i++){
  reset();measuring=req.operation;external_hz=frequencies[i];
  assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);
  rfid_service_snapshot_t result=wait_for(ticket,true);
  bool present=i>=2&&i<=4;
  assert(result.stage==RFID_STAGE_DONE&&result.field.measured_hz==external_hz);
  assert(result.field.has_carrier==present&&strstr(result.report,present?"In band  3":"In band  0"));
  assert(!field&&!drive_changes&&!reserve&&!power);
 }
 external_hz=125000;
 for(unsigned active=0;active<=1;active++){
  req.operation=active?RFID_OPERATION_TUNE:RFID_OPERATION_FIELD;
  if(active)req.drive=initial;
  reset();measuring=req.operation;gate_failure=3;
  assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);
  rfid_service_snapshot_t rejected=wait_for(ticket,true);
  assert(rejected.stage==RFID_STAGE_FAILED&&rejected.error==LF_RFID_ERR_OUTPUT_HIGH);
  assert(!rejected.field.windows&&!rejected.report[0]&&!rejected.cleanup_error);
  assert(idle_checks==(int)active&&!drive_changes&&!samples&&!rx_starts&&!tx_count);
  if(!active){
   reset();measuring=req.operation;gate_failure=4;
   assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);
   rejected=wait_for(ticket,true);
   assert(rejected.stage==RFID_STAGE_FAILED&&rejected.error==LF_RFID_ERR_OUTPUT_HIGH);
   assert(rejected.field.windows==1&&!rejected.report[0]&&samples==1&&!drive_changes);
  }else for(unsigned cancel=0;cancel<2;cancel++){
   reset();measuring=req.operation;hold_idle=1;
   assert(rfid_service_start(&req,&ticket)==ESP_OK);
   for(unsigned n=0;n<10000&&!idle_checks;n++)usleep(100);
   assert(idle_checks==1&&power&&reserve&&!field&&!samples);
   if(cancel)assert(rfid_service_stop(ticket)==ESP_OK);
   else clock_us+=req.timeout_ms*1000;
   hold_idle=0;finish(ticket);rejected=wait_for(ticket,true);
   assert(rejected.stage==(cancel?RFID_STAGE_CANCELLED:RFID_STAGE_FAILED));
   assert(rejected.error==(cancel?ESP_OK:ESP_ERR_TIMEOUT));
   assert(!drive_changes&&!samples&&!rejected.field.windows&&!rejected.report[0]);
  }
  reset();measuring=req.operation;hold_sample=1;
  assert(rfid_service_start(&req,&ticket)==ESP_OK);
  rfid_service_snapshot_t status=wait_for(ticket,false);
  assert(status.active&&status.stage==RFID_STAGE_READING&&!status.field.windows&&!status.report[0]);
  assert(field==(int)active&&reserve&&power&&!rx_starts&&!tx_count);
  assert(rfid_service_start(&req,&other)==ESP_ERR_INVALID_STATE&&!other);
  assert(rfid_service_adjust(RFID_CLIENT_UI,ticket,&next)==ESP_ERR_INVALID_STATE);
  assert(rfid_service_adjust(req.client,ticket+1,&next)==ESP_ERR_INVALID_STATE);
  const rfid_service_drive_t interim={62500,100};
  assert(rfid_service_adjust(req.client,ticket,&interim)==(active?ESP_OK:ESP_ERR_INVALID_STATE));
  assert(rfid_service_adjust(req.client,ticket,&next)==(active?ESP_OK:ESP_ERR_INVALID_STATE));
  status=wait_for(ticket,false);
  assert(status.adjustment_window==(active?2:0)&&rfid_service_adjustment_pending(&status)==!!active);
  hold_sample=0;finish(ticket);status=wait_for(ticket,true);
  assert(status.adjustment_window==(active?2:0)&&!rfid_service_adjustment_pending(&status));
  assert(!led_warnings);
  assert(status.stage==RFID_STAGE_DONE&&status.field.windows==3&&samples==3);
  assert(!status.has_record&&!status.pulses&&status.field.data_edges==4&&status.field.has_carrier);
  assert(strstr(status.report,"In band  3")&&strstr(status.report,active?"Duty set  45.6%":"Passive only"));
  assert(status.field.drive.frequency_hz==(active?123400:0)&&status.field.drive.duty_permille==(active?456:0));
  assert(status.field.timer.frequency_hz==(active?123400:0)&&status.field.timer.duty_permille==(active?457:0));
  assert(active?strstr(status.report,"Timer duty  45.7%")!=NULL:strstr(status.report,"Timer duty")==NULL);
  assert(drive_changes==(active?2:0)&&last_duty==(active?456:0)&&!tx_count&&!rx_count);
  assert(pauses==(int)active&&resumes==(int)active&&!paused);
  assert(rfid_service_adjust(req.client,ticket,&initial)==ESP_ERR_INVALID_STATE);
  reset();measuring=req.operation;no_pulses=1;
  assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);status=wait_for(ticket,true);
  assert(!status.field.has_carrier&&!status.field.measured_hz&&strstr(status.report,"Field  Absent"));
  unsigned steps=current_step;
  for(unsigned step=1;step<=steps;step++){
   reset();measuring=req.operation;fail_step=step;
   assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);status=wait_for(ticket,true);
   assert(status.stage==RFID_STAGE_FAILED&&status.error==ESP_FAIL&&!status.report[0]);
  }
  for(unsigned bad=1;bad<=(active?9U:5U);bad++){
   reset();measuring=req.operation;bad_sample=bad;
   assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);status=wait_for(ticket,true);
   assert(status.stage==RFID_STAGE_FAILED&&status.error==ESP_ERR_INVALID_RESPONSE&&!status.field.windows);
  }
  reset();measuring=req.operation;bad_sample=10;hold_sample=1;
  assert(rfid_service_start(&req,&ticket)==ESP_OK);
  assert(wait_for(ticket,false).stage==RFID_STAGE_READING);
  if(active)assert(rfid_service_adjust(req.client,ticket,&next)==ESP_OK);
  hold_sample=0;finish(ticket);status=wait_for(ticket,true);
  assert(status.adjustment_window==(active?2:0)&&rfid_service_adjustment_pending(&status)==!!active);
  assert(status.field.drive.frequency_hz==(active?125000:0)&&!led_warnings);
  assert(status.stage==RFID_STAGE_FAILED&&status.error==ESP_ERR_INVALID_RESPONSE&&samples==2);
  assert(status.field.windows==1&&status.field.timer.frequency_hz==(active?125000:0));
  assert(status.field.measured_hz==125000&&!status.report[0]&&!power&&!reserve&&!field);
  assert(rfid_service_status_valid(ticket,req.operation,req.protocol,&status));
  reset();measuring=req.operation;hold_sample=2;
  assert(rfid_service_start(&req,&ticket)==ESP_OK);
  for(unsigned n=0;n<10000&&samples<2;n++)usleep(100);
  assert(samples==2);
  status=wait_for(ticket,false);
  assert(status.field.windows==1&&status.field.has_carrier&&!status.report[0]);
  assert(rfid_service_detach(ticket)==ESP_OK);
  assert(rfid_service_adjust(req.client,ticket,&initial)==ESP_ERR_INVALID_STATE);
  hold_sample=0;assert(!pthread_join(thread,NULL));
  assert(rfid_service_status(ticket,&status)==ESP_ERR_NOT_FOUND&&!rfid_service_is_active());
 }
 // A request equal to the setup of the in-flight window cannot be confirmed by that window.
 reset();measuring=req.operation;hold_sample=2;
 assert(!rfid_service_start(&req,&ticket));
 for(unsigned n=0;n<10000&&samples!=2;n++)usleep(100);
 assert(samples==2);
 assert(!rfid_service_adjust(req.client,ticket,&next));
 assert(!rfid_service_adjust(req.client,ticket,&initial));
 rfid_service_snapshot_t equal=wait_for(ticket,false);
 assert(equal.field.windows==1&&equal.adjustment_window==3&&rfid_service_adjustment_pending(&equal));
 assert(equal.field.drive.frequency_hz==initial.frequency_hz);
 hold_sample=3;
 for(unsigned n=0;n<10000&&samples!=3;n++)usleep(100);
 assert(samples==3);
 equal=wait_for(ticket,false);
 assert(equal.field.windows==2&&equal.adjustment_window==3&&rfid_service_adjustment_pending(&equal));
 assert(rfid_service_adjust(req.client,ticket,&next)==ESP_ERR_INVALID_STATE);
 assert(rfid_service_adjust(RFID_CLIENT_UI,ticket,&initial)==ESP_ERR_INVALID_STATE);
 hold_sample=0;finish(ticket);equal=wait_for(ticket,true);
 assert(equal.stage==RFID_STAGE_DONE&&equal.field.windows==3&&equal.adjustment_window==3);
 assert(!rfid_service_adjustment_pending(&equal)&&!led_warnings&&drive_changes==1);
 // The deadline can expire while a previous window is still being measured.
 reset();measuring=req.operation;hold_sample=2;
 assert(!rfid_service_start(&req,&ticket));
 for(unsigned n=0;n<10000&&samples!=2;n++)usleep(100);
 assert(samples==2&&!rfid_service_adjust(req.client,ticket,&next));
 clock_us+=req.timeout_ms*1000;hold_sample=0;finish(ticket);equal=wait_for(ticket,true);
 assert(equal.stage==RFID_STAGE_DONE&&equal.field.windows==2&&equal.adjustment_window==3);
 assert(rfid_service_adjustment_pending(&equal)&&strstr(equal.report,"Last adjustment not sampled"));
 assert(led_warnings==1&&drive_changes==1&&!pauses&&equal.field.drive.frequency_hz==initial.frequency_hz);
 reset();measuring=req.operation;
 rfid_service_request_t local=req;local.client=RFID_CLIENT_UI;
 assert(!rfid_service_start(&local,&other));finish(other);
 assert(!wait_for(other,true).adjustment_window&&!led_warnings);
 assert(wait_for(ticket,true).adjustment_window==3);
 reset();measuring=req.operation;hold_sample=1;local.timeout_ms=100;
 assert(!rfid_service_start(&local,&other));assert(wait_for(other,false).active);
 assert(rfid_service_adjust(local.client,other,&next)==ESP_ERR_INVALID_STATE);
 hold_sample=0;finish(other);
 assert(!wait_for(other,true).adjustment_window&&!led_warnings&&samples==1);

 // During a pause the worker has already selected the next sample's parameters.
 reset();measuring=req.operation;hold_sample=1;hold_pause=1;
 assert(!rfid_service_start(&req,&ticket));assert(wait_for(ticket,false).active);
 assert(!rfid_service_adjust(req.client,ticket,&next));hold_sample=0;
 for(unsigned n=0;n<10000&&!paused;n++)usleep(100);
 assert(paused&&samples==1);
 assert(!rfid_service_adjust(req.client,ticket,&initial));
 equal=wait_for(ticket,false);
 assert(equal.field.windows==1&&equal.adjustment_window==3&&rfid_service_adjustment_pending(&equal));
 hold_pause=0;finish(ticket);equal=wait_for(ticket,true);
 assert(equal.stage==RFID_STAGE_DONE&&equal.field.windows==3&&equal.adjustment_window==3);
 assert(!rfid_service_adjustment_pending(&equal)&&!strstr(equal.report,"not sampled"));
 assert(!led_warnings&&drive_changes==3&&pauses==2&&equal.field.drive.frequency_hz==initial.frequency_hz);
 // Pause and resume errors, cancellation and expiry between windows must not replay an adjustment.
 for(unsigned scenario=1;scenario<=5;scenario++){
  reset();measuring=req.operation;hold_sample=1;hold_pause=scenario==3||scenario==4;
  gate_failure=scenario==5?4:scenario<3?scenario:0;
  assert(rfid_service_start(&req,&ticket)==ESP_OK);
  assert(wait_for(ticket,false).active);
  assert(rfid_service_adjust(req.client,ticket,&next)==ESP_OK);
  hold_sample=0;
  if(hold_pause){
   for(unsigned n=0;n<10000&&!paused;n++)usleep(100);
   assert(paused&&power&&reserve&&!field&&pauses==1&&!resumes);
   assert(rfid_service_start(&req,&other)==ESP_ERR_INVALID_STATE&&!other);
   if(scenario==3){
    stop_fail=1;
    assert(rfid_service_stop(ticket)==ESP_OK);
   }else clock_us+=req.timeout_ms*1000;
   hold_pause=0;
   if(scenario==3){
    rfid_service_snapshot_t pending;
    for(unsigned n=0;n<10000;n++){
     assert(rfid_service_status(ticket,&pending)==ESP_OK);
     if(pending.cleanup_error)break;
     usleep(100);
    }
    assert(pending.cleanup_error&&pending.stage==RFID_STAGE_STOPPING&&power&&reserve&&paused);
    assert(pending.adjustment_window==2&&rfid_service_adjustment_pending(&pending));
    stop_fail=0;assert(rfid_service_stop(ticket)==ESP_OK);
   }
  }
  finish(ticket);
  rfid_service_snapshot_t done=wait_for(ticket,true);
  assert(pauses==1&&resumes==(scenario==2)&&drive_changes==1&&!paused);
  assert(done.field.windows==1&&done.field.drive.frequency_hz==initial.frequency_hz&&!done.report[0]);
  assert(done.adjustment_window==2&&rfid_service_adjustment_pending(&done));
  assert(done.stage==(scenario==3?RFID_STAGE_CANCELLED:RFID_STAGE_FAILED));
  assert(done.error==(scenario==3?ESP_OK:scenario==4?ESP_ERR_TIMEOUT:
                      scenario==5?LF_RFID_ERR_OUTPUT_HIGH:ESP_FAIL));
 }
 reset();measuring=req.operation;hold_sample=1;stop_fail=1;
 assert(rfid_service_start(&req,&ticket)==ESP_OK);
 wait_for(ticket,false);
 assert(rfid_service_stop(ticket)==ESP_OK);
 hold_sample=0;
 rfid_service_snapshot_t status;
 for(unsigned n=0;n<10000;n++){
  assert(rfid_service_status(ticket,&status)==ESP_OK);
  if(status.cleanup_error)break;
  usleep(100);
 }
 assert(status.stage==RFID_STAGE_STOPPING&&status.cleanup_error&&power&&reserve&&field);
 assert(rfid_service_adjust(req.client,ticket,&next)==ESP_ERR_INVALID_STATE);
 stop_fail=0;
 assert(rfid_service_stop(ticket)==ESP_OK);finish(ticket);
 assert(wait_for(ticket,true).stage==RFID_STAGE_CANCELLED);
}
static void timer_preview(void) {
  rfid_timing_t plan, roundtrip;
  rfid_timing_text_t model;
  const uint32_t bad[][3] = {
    {RFID_TIMING_COUNT, 125000, 500}, {0, 0, 500}, {0, 62499, 500}, {0, 140001, 500},
    {0, 125000, 99}, {0, 125000, 901}, {1, 0, 128}, {1, 570, 128}, {1, 1281, 128},
    {1, UINT32_MAX, 128}, {1, 640, 25}, {1, 640, 231}, {1, 640, UINT16_MAX}
  };
  assert(rfid_timing_preview(RFID_TIMING_TARGET, 125000, 500, NULL) == ESP_ERR_INVALID_ARG);
  assert(rfid_timing_format(640, 128, NULL) == ESP_ERR_INVALID_ARG);
  assert(!rfid_timing_format(1280, 26, &model));
  assert(!strcmp(model.hz, "62500.0000") && !strcmp(model.duty_percent, "10.1562"));
  assert(!rfid_timing_format(571, 230, &model));
  assert(!strcmp(model.hz, "140105.0788") && !strcmp(model.duty_percent, "89.8438"));
  for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i) {
    memset(&plan, 0xff, sizeof(plan));
    assert(rfid_timing_preview(bad[i][0], bad[i][1], bad[i][2], &plan) == ESP_ERR_INVALID_ARG);
    assert(!plan.target.frequency_hz && !plan.target.duty_permille && !plan.timer.frequency_hz &&
           !plan.timer.duty_permille && !plan.divider_q8 && !plan.high_ticks);
    if (bad[i][0] == RFID_TIMING_TICKS) {
      memset(&model, 0xff, sizeof(model));
      assert(rfid_timing_format(bad[i][1], bad[i][2], &model) == ESP_ERR_INVALID_ARG);
      assert(!model.hz[0] && !model.duty_percent[0]);
    }
  }

  rfid_service_drive_t target = {125001, 501};
  assert(rfid_timing_step(NULL, false, 1) == ESP_ERR_INVALID_ARG);
  assert(!rfid_timing_step(&target, true, 0) && target.frequency_hz == 125001);
  assert(!rfid_timing_step(&target, true, 1) && target.frequency_hz == 124805);
  assert(target.duty_permille == 501);
  assert(!rfid_timing_step(&target, true, -10) && target.frequency_hz == 126783);
  assert(!rfid_timing_step(&target, false, -1) && target.duty_permille == 496);
  assert(target.frequency_hz == 126783);
  assert(!rfid_timing_step(&target, true, INT16_MIN) && target.frequency_hz == 140000);
  assert(!rfid_timing_step(&target, true, INT16_MAX) && target.frequency_hz == 62500);
  assert(!rfid_timing_step(&target, false, INT16_MAX) && target.duty_permille == 898);
  assert(!rfid_timing_step(&target, false, INT16_MIN) && target.duty_permille == 102);
  target = (rfid_service_drive_t){62500, 100};
  assert(!rfid_timing_step(&target, false, -1) && target.duty_permille == 100);
  target.frequency_hz = 0;
  assert(rfid_timing_step(&target, true, 1) == ESP_ERR_INVALID_ARG);
  assert(!target.frequency_hz && target.duty_permille == 100);

  // Reference the SDK's fixed-point calculation with an independent 64-bit intermediate.
  const uint64_t scaled = UINT64_C(80000000) << 8;
  unsigned distinct = 0, last = 0;
  assert(!rfid_service_field_valid(NULL, true));
  assert(!lf_rfid_timer_frequency_matches(0, 0));
  assert(!lf_rfid_timer_frequency_matches(1, 0));
  assert(lf_rfid_timer_frequency_matches(UINT32_MAX, UINT32_MAX));
  for (uint32_t hz = 62500; hz <= 140000; ++hz) {
    uint32_t divisor = (scaled + hz * 128) / (hz * 256);
    uint32_t reported = (scaled + divisor * 128) / (divisor * 256);
    assert(!rfid_timing_preview(RFID_TIMING_TARGET, hz, 500, &plan));
    assert(plan.divider_q8 == divisor && plan.high_ticks == 128);
    assert(plan.target.frequency_hz == hz && plan.target.duty_permille == 500);
    assert(plan.timer.frequency_hz == reported && plan.timer.duty_permille == 500);
    rfid_service_field_t feedback = {.windows=1, .drive=plan.target, .timer=plan.timer,
                                     .measured_hz=reported, .has_carrier=reported<=140000};
    assert(rfid_service_field_valid(&feedback, true));
    uint32_t limit = (hz + 999U) / 1000U;
    for (int sign = -1; sign <= 1; sign += 2) {
      feedback.timer.frequency_hz = sign < 0 ? hz - limit : hz + limit;
      assert(rfid_service_field_valid(&feedback, true));
      feedback.timer.frequency_hz = sign < 0 ? hz - limit - 1 : hz + limit + 1;
      assert(!rfid_service_field_valid(&feedback, true));
    }
    if (divisor != last) { ++distinct; last = divisor; }
  }
  assert(distinct == 710 && last == 571);
  for (uint16_t duty = 100; duty <= 900; ++duty) {
    assert(!rfid_timing_preview(RFID_TIMING_TARGET, 125000, duty, &plan));
    assert(plan.target.duty_permille == duty && plan.divider_q8 == 640);
    assert(plan.high_ticks == (uint16_t)(duty * 0.256 + 0.5));
    assert(plan.timer.duty_permille == (uint16_t)(plan.high_ticks * 3.90625 + 0.5));
    rfid_service_field_t feedback = {.windows=1200, .drive=plan.target, .timer=plan.timer};
    assert(rfid_service_field_valid(&feedback, true));
    feedback.timer.duty_permille++;
    assert(!rfid_service_field_valid(&feedback, true));
    feedback.timer.duty_permille-=2;
    assert(!rfid_service_field_valid(&feedback, true));
  }
  char expected_hz[32], expected_duty[32];
  for (uint16_t divider = 571; divider <= 1280; ++divider) {
    snprintf(expected_hz, sizeof(expected_hz), "%.4f", 80000000.0 / divider);
    for (uint16_t high = 26; high <= 230; ++high) {
      assert(!rfid_timing_preview(RFID_TIMING_TICKS, divider, high, &plan));
      snprintf(expected_duty, sizeof(expected_duty), "%.4f", 100.0 * high / 256);
      assert(!rfid_timing_format(plan.divider_q8, plan.high_ticks, &model));
      assert(!strcmp(model.hz, expected_hz) && !strcmp(model.duty_percent, expected_duty));
      assert(plan.target.frequency_hz <= 140000 && plan.target.frequency_hz >= 62500);
      assert(plan.target.duty_permille <= 900 && plan.target.duty_permille >= 100);
      assert(!rfid_timing_preview(RFID_TIMING_TARGET, plan.target.frequency_hz,
                                  plan.target.duty_permille, &roundtrip));
      assert(roundtrip.divider_q8 == divider && roundtrip.high_ticks == high);
      assert(roundtrip.timer.frequency_hz == plan.timer.frequency_hz &&
             roundtrip.timer.duty_permille == plan.timer.duty_permille);
      if (divider == 571) assert(plan.target.frequency_hz == 140000 && plan.timer.frequency_hz == 140105);
    }
  }
  assert(!rfid_service_is_active() && !field && !power && !reserve && !rmt);
}
static void shutdown_checks(const char *scenario) {
  reset();
  uint32_t ticket = 0;
  rfid_service_snapshot_t state;
  rfid_service_request_t req = {.client = RFID_CLIENT_HOST_LINK,
                                .operation = RFID_OPERATION_TUNE,
                                .protocol = RFID_PROTOCOL_AUTO,
                                .drive = {125000, 500}, .timeout_ms = 300};
  measuring = req.operation;
  if (!strcmp(scenario, "creating") || !strcmp(scenario, "create-failed")) {
    shutdown_on_create = true;
    task_fail = !strcmp(scenario, "create-failed");
    assert(rfid_service_start(&req, &ticket) == (task_fail ? ESP_ERR_NO_MEM : ESP_OK));
    if (!task_fail) {
      finish(ticket);
      assert(wait_for(ticket, true).stage == RFID_STAGE_CANCELLED);
    } else assert(!ticket);
    assert(!drive_changes && !samples && !reserve && !power);
  } else if (!strcmp(scenario, "running")) {
    hold_sample = 1;
    stop_fail = 1;
    assert(!rfid_service_start(&req, &ticket));
    assert(wait_for(ticket, false).stage == RFID_STAGE_READING && reserve && field);
    assert(rfid_service_shutdown() == ESP_ERR_NOT_FINISHED);
    assert(rfid_service_adjust(req.client, ticket, &req.drive) == ESP_ERR_INVALID_STATE);
    assert(rfid_service_is_active() && field && reserve && power);
    hold_sample = 0;
    for (int i = 0; i < 10000; ++i) {
      assert(!rfid_service_status(ticket, &state));
      if (state.cleanup_error) break;
      usleep(100);
    }
    assert(state.stage == RFID_STAGE_STOPPING && state.cleanup_error && reserve && field);
    assert(rfid_service_shutdown() == ESP_ERR_NOT_FINISHED && reserve && power);
    stop_fail = 0;
    finish(ticket);
    assert(wait_for(ticket, true).stage == RFID_STAGE_CANCELLED && samples == 1);
  } else if (!strcmp(scenario, "listing")) {
    req = request(RFID_OPERATION_LIST);
    req.client = RFID_CLIENT_CONSOLE;
    hold_listing = 1;
    field = 1;
    assert(!rfid_service_start(&req, &ticket));
    assert(wait_for(ticket, false).active && !reserve && power && field);
    assert(rfid_service_shutdown() == ESP_ERR_NOT_FINISHED && !field);
    finish(ticket);
    state = wait_for(ticket, true);
    assert(state.stage == RFID_STAGE_CANCELLED && !state.files.count);
  } else if (!strcmp(scenario, "releasing")) {
    req = request(RFID_OPERATION_LIST);
    req.client = RFID_CLIENT_UI;
    release_fail = 1;
    assert(!rfid_service_start(&req, &ticket));
    assert(wait_for(ticket, false).cleanup_error && power);
    assert(rfid_service_shutdown() == ESP_ERR_NOT_FINISHED);
    release_fail = 0;
    finish(ticket);
    state = wait_for(ticket, true);
    assert(state.stage == RFID_STAGE_DONE && state.files.count == 1);
  } else {
    assert(!strcmp(scenario, "manual"));
    field = 1;
    foreign_reservation = true;
    assert(rfid_service_shutdown() == ESP_ERR_NOT_FINISHED && field);
    foreign_reservation = false;
    stop_fail = 1;
    assert(rfid_service_shutdown() == ESP_FAIL && field);
    stop_fail = 0;
  }
  assert(shutdown_requested && !rfid_service_is_active());
  assert(rfid_service_shutdown() == ESP_OK && !field && !reserve && !power && !led_activity);
  for (unsigned client = 0; client < RFID_CLIENT_COUNT; ++client) {
    req.client = client;
    uint32_t rejected = 1;
    assert(rfid_service_start(&req, &rejected) == ESP_ERR_INVALID_STATE && !rejected);
  }
  if (ticket) {
    assert(!rfid_service_status(ticket, &state) && !state.active);
    assert(!rfid_service_detach(ticket));
    assert(rfid_service_status(ticket, &state) == ESP_ERR_NOT_FOUND);
  }
  assert(!rfid_service_shutdown() && !rfid_service_is_active());
  printf("PASS: final LF shutdown during %s\n", scenario);
}
int main(int argc, char **argv){
 if(argc==2){shutdown_checks(argv[1]);return 0;}
 assert(argc==1);
 timer_preview();
 char proposal[RFID_FILE_NAME_SIZE];
 assert(rfid_service_suggest_name(0,NULL,sizeof(proposal))==ESP_ERR_INVALID_ARG);
 assert(rfid_service_suggest_name(0,proposal,0)==ESP_ERR_INVALID_ARG);
 assert(rfid_service_suggest_name(0,proposal,6)==ESP_ERR_INVALID_SIZE&&!*proposal);
 assert(rfid_service_suggest_name(RFID_PROTOCOL_AUTO,proposal,sizeof(proposal))==ESP_ERR_INVALID_ARG&&!*proposal);
 assert(rfid_service_suggest_name(0,proposal,sizeof(proposal))==ESP_OK);
 assert(!strcmp(proposal,"EM4100_A5B607D8.rfid")&&!rfid_service_is_active()&&!power&&!reserve);
 const char *expected_names[]={"EM4100_A5B607D8.rfid","EM4100_2028-02-29_02,07,09.rfid",
    "2028-02-29_02,07,09_EM4100.rfid","EM4100_round-wave.rfid","Round-wave_EM4100.rfid"};
 assert(rfid_service_suggest_name_style(0,RFID_NAME_DATE,proposal,sizeof(proposal))==ESP_ERR_INVALID_STATE&&!*proposal);
 assert(rfid_service_suggest_name_style(0,RFID_NAME_DATE_FIRST,proposal,sizeof(proposal))==ESP_ERR_INVALID_STATE&&!*proposal);
 assert(rfid_service_suggest_name_style(0,RFID_NAME_COUNT,proposal,sizeof(proposal))==ESP_ERR_INVALID_ARG&&!*proposal);
 assert(rfid_service_suggest_name_style(0,(rfid_name_style_t)-1,proposal,sizeof(proposal))==ESP_ERR_INVALID_ARG);
 has_clock=true;fail_clock=true;
 assert(rfid_service_suggest_name_style(0,RFID_NAME_DATE,proposal,sizeof(proposal))==ESP_FAIL&&!*proposal);
 fail_clock=false;
 for(unsigned i=0;i<RFID_NAME_COUNT;i++){
  size_t length=strlen(expected_names[i]);
  assert(!rfid_service_suggest_name_style(0,i,proposal,length+1)&&!strcmp(proposal,expected_names[i]));
  assert(rfid_service_suggest_name_style(0,i,proposal,length)==ESP_ERR_INVALID_SIZE&&!*proposal);
  assert(!rfid_service_is_active()&&!power&&!reserve);
 }
 measurement_checks();
 read_progress();
 config_checks();
 library_checks();
 file_completion();
 client_results();
 late_stop();
 deadline_checks();
 reset();
 uint32_t ticket=99;rfid_service_snapshot_t status;rfid_service_request_t req=request(0);
 assert(rfid_service_start(NULL,&ticket)==ESP_ERR_INVALID_ARG && !ticket);
 assert(rfid_service_stop(0)==ESP_ERR_INVALID_ARG && rfid_service_status(0,&status)==ESP_ERR_INVALID_ARG);
 req.record.length=4;req.operation=RFID_OPERATION_WRITE;
 assert(rfid_service_start(&req,&ticket)==ESP_ERR_INVALID_ARG);req=request(0);
 task_fail=1;assert(rfid_service_start(&req,&ticket)==ESP_ERR_NO_MEM);reset();
 assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);status=wait_for(ticket,true);
 assert(status.stage==RFID_STAGE_DONE && status.has_record && !status.error);
 unsigned read_steps=current_step;uint32_t old=ticket;
 for(unsigned step=1;step<=read_steps;step++){
  reset();fail_step=step;assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);
  status=wait_for(ticket,true);assert(status.stage==RFID_STAGE_FAILED && status.error);
 }
 reset();req=request(RFID_OPERATION_EMULATE);req.timeout_ms=0;
 assert(rfid_service_start(&req,&ticket)==ESP_OK);wait_for(ticket,false);
 uint32_t other=0;assert(rfid_service_start(&req,&other)==ESP_ERR_INVALID_STATE && !other);
 assert(rfid_service_stop(old)==ESP_ERR_NOT_FOUND);
 stop_fail=1;assert(rfid_service_stop(ticket)==ESP_OK);
 for(unsigned n=0;n<10000;n++){rfid_service_status(ticket,&status);if(status.cleanup_error)break;usleep(100);}
 assert(status.active && status.cleanup_error && reserve==1 && power==1 && rmt);
 assert(led_activity==LED_ACTIVITY_RFID_TX&&led_changes==1);
 stop_fail=0;assert(rfid_service_stop(ticket)==ESP_OK);finish(ticket);assert(tx_count==1);
 assert(!led_activity&&led_changes==2);
 reset();req=request(RFID_OPERATION_WRITE);assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);
 status=wait_for(ticket,true);assert(status.stage==RFID_STAGE_DONE && status.has_record && status.write_submitted && tx_count==1);
 unsigned write_steps=current_step;
 for(unsigned step=1;step<=write_steps;step++){
  reset();fail_step=step;assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);
  status=wait_for(ticket,true);assert(status.stage==RFID_STAGE_FAILED && tx_count<=1);
 }
 for(unsigned kind=1;kind<=3;kind++) {
  reset();mismatch=kind;req=request(RFID_OPERATION_WRITE);
  assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);status=wait_for(ticket,true);
  assert(status.stage==RFID_STAGE_FAILED&&status.error==ESP_ERR_INVALID_RESPONSE&&status.has_record&&tx_count==1);
 }
 reset();hold_worker=1;req=request(RFID_OPERATION_READ);
 assert(rfid_service_start(&req,&ticket)==ESP_OK);
 for(unsigned n=0;n<10000&&!entered_worker;n++)usleep(100);assert(entered_worker);
 assert(rfid_service_stop(ticket)==ESP_OK);hold_worker=0;finish(ticket);status=wait_for(ticket,true);
 assert(status.stage==RFID_STAGE_CANCELLED&&!tx_count&&!rx_count);
 reset();hold_encoder=1;req=request(RFID_OPERATION_EMULATE);req.timeout_ms=0;
 assert(rfid_service_start(&req,&ticket)==ESP_OK);
 for(unsigned n=0;n<10000&&!entered_encoder;n++)usleep(100);assert(entered_encoder);
 assert(rfid_service_status(ticket,&status)==ESP_OK&&status.active&&status.stage==RFID_STAGE_STARTING);
 assert(led_activity==LED_ACTIVITY_RFID_TX&&led_changes==1);
 assert(rfid_service_stop(ticket)==ESP_OK);finish(ticket);status=wait_for(ticket,true);
 assert(status.stage==RFID_STAGE_CANCELLED&&!tx_count&&!rx_count);
 assert(!led_activity&&led_changes==2);
 reset();release_fail=1;req=request(RFID_OPERATION_SAVE);strcpy(req.name,"test.rfid");
 assert(rfid_service_start(&req,&ticket)==ESP_OK);status=wait_for(ticket,false);
 assert(status.active&&status.cleanup_error&&power==1);
 assert(rfid_service_stop(ticket)==ESP_OK);release_fail=0;finish(ticket);status=wait_for(ticket,true);
 assert(status.stage==RFID_STAGE_DONE&&!status.error&&!tx_count&&!rx_count);
 reset();decode_fail=1;req=request(RFID_OPERATION_READ);req.timeout_ms=20;
 assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);status=wait_for(ticket,true);assert(status.error==ESP_ERR_TIMEOUT && !status.has_record);
 assert(rx_starts==1 && status.pulses==4);
 reset();decode_fail=1;has_final_batch=1;fail_step=read_steps+1;
 assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);status=wait_for(ticket,true);
 assert(rx_starts==2 && status.error==ESP_FAIL && status.pulses==1);
 reset();decode_fail=2;
 assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);status=wait_for(ticket,true);
 assert(rx_starts==1 && status.error==ESP_ERR_INVALID_RESPONSE && status.pulses==1);
 reset();decode_fail=1;req.protocol=RFID_PROTOCOL_AUTO;req.timeout_ms=3010;
 assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);status=wait_for(ticket,true);
 assert(rx_starts==2 && status.error==ESP_ERR_TIMEOUT && !status.has_record);
 for(unsigned operation=RFID_OPERATION_SAVE;operation<=RFID_OPERATION_DELETE;operation++){
  reset();req=request(operation);if(operation!=RFID_OPERATION_LIST)strcpy(req.name,"test.rfid");
  assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);status=wait_for(ticket,true);
  assert(status.stage==RFID_STAGE_DONE && !tx_count && !rx_count);
 }
 for(unsigned op=RFID_OPERATION_RENAME;op<=RFID_OPERATION_INFO;op++){
  reset();req=request(op);
  if(op!=RFID_OPERATION_INFO)strcpy(req.name,"test.rfid");
  if(op==RFID_OPERATION_RENAME){
   assert(rfid_service_start(&req,&ticket)==ESP_ERR_INVALID_ARG);
   strcpy(req.destination,"日本.rfid");
   assert(rfid_service_start(&req,&ticket)==ESP_ERR_NOT_SUPPORTED&&!ticket&&!power);
   strcpy(req.destination,req.name);
   assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);status=wait_for(ticket,true);
   assert(status.stage==RFID_STAGE_DONE&&!rx_count&&!tx_count&&!status.has_record&&!status.record.length);
   strcpy(req.destination,"new.rfid");
  }
  assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);status=wait_for(ticket,true);
  assert(status.stage==RFID_STAGE_DONE&&!rx_count&&!tx_count);
  if(op==RFID_OPERATION_INFO)assert(!strcmp(status.report,"Report"));
 }
 for(unsigned mode=RFID_PROTOCOL_ASK;mode<=RFID_PROTOCOL_PSK;mode++){
  reset();req=request(RFID_OPERATION_READ);req.protocol=mode;req.timeout_ms=3010;decode_fail=1;
  assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);
  assert(rx_starts==(mode==RFID_PROTOCOL_ASK?1:2)&&carrier==(mode==RFID_PROTOCOL_ASK?125000:62500)&&!tx_count);
  reset();req=request(RFID_OPERATION_SIGNAL);req.timeout_ms=20;
  assert(rfid_service_start(&req,&ticket)==ESP_ERR_INVALID_ARG);
  req.protocol=mode;strcpy(req.name,"bad.rfid");
  assert(rfid_service_start(&req,&ticket)==ESP_ERR_INVALID_ARG&&!carrier&&!rx_starts);
  strcpy(req.name,"日本.txt");
  assert(rfid_service_start(&req,&ticket)==ESP_ERR_NOT_SUPPORTED&&!ticket&&!power&&!carrier&&!rx_starts);
  strcpy(req.name,"test.txt");no_pulses=mode==RFID_PROTOCOL_PSK;
  int problems[]={RFID_FILE_ERR_REPORT_IN_USE,ESP_ERR_INVALID_STATE,ESP_FAIL};
  for(unsigned i=0;i<sizeof(problems)/sizeof(*problems);i++){
   reset();report_check=problems[i];
   assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);status=wait_for(ticket,true);
   assert(report_checks==1&&!reports&&!carrier&&!rx_starts&&!tx_count&&!led_changes&&!status.pulses);
   assert(status.stage==RFID_STAGE_FAILED&&status.error==report_check&&!status.report[0]);
  }
  reset();hold_check=1;
  assert(!rfid_service_start(&req,&ticket));
  for(unsigned i=0;i<10000&&!report_checks;i++)usleep(100);
  assert(report_checks==1&&power&&!reserve&&rfid_service_stop(ticket)==ESP_OK);
  hold_check=0;finish(ticket);status=wait_for(ticket,true);
  assert(status.stage==RFID_STAGE_CANCELLED&&!reports&&!rx_starts);
  reset();report_save=RFID_FILE_ERR_REPORT_IN_USE;
  assert(!rfid_service_start(&req,&ticket));finish(ticket);status=wait_for(ticket,true);
  assert(report_checks==1&&!reports&&rx_starts&&status.stage==RFID_STAGE_FAILED);
  assert(status.error==RFID_FILE_ERR_REPORT_IN_USE);
  reset();no_pulses=mode==RFID_PROTOCOL_PSK;
  assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);status=wait_for(ticket,true);
  assert(status.stage==RFID_STAGE_DONE&&reports==1&&!status.has_record&&!tx_count);
  assert(strstr(status.report,no_pulses?"No pulses observed":"Mean  256 us"));
  assert(strstr(status.report,no_pulses?"PSK":"ASK"));
  assert(!strcmp(saved_report,status.report));
  if(no_pulses)assert(!strstr(status.report,"High time"));
  else assert(strstr(status.report,"High time  100.0%")&&strstr(status.report,"Single level only"));
 }
 char first_signal[RFID_PROTOCOL_REPORT_SIZE];
 for(unsigned order=1;order<=2;order++){
  reset();signal_fixture=order;has_final_batch=1;
  assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);status=wait_for(ticket,true);
  assert(status.stage==RFID_STAGE_DONE&&status.pulses==16&&!status.has_record&&!tx_count);
  assert(!strcmp(saved_report,status.report)&&reports==1&&rx_starts>1);
  assert(strstr(status.report,"Min  127 us\nMean  319 us\nMax  512 us\nObserved  5112 us"));
  assert(strstr(status.report,"High time  49.9%\nHigh mean  319 us\nLow mean  320 us"));
  assert(strstr(status.report,"<128 us  4\n128-511 us  8\n>=512 us  4"));
  assert(!strstr(status.report,"Single level"));
  if(order==1)strcpy(first_signal,status.report);
  else assert(!strcmp(first_signal,status.report));
 }
 reset();req.timeout_ms=60000;
 assert(rfid_service_start(&req,&ticket)==ESP_OK);wait_for(ticket,false);
 assert(rfid_service_stop(ticket)==ESP_OK);finish(ticket);
 assert(wait_for(ticket,true).stage==RFID_STAGE_CANCELLED&&!reports&&!tx_count);
 reset();fail_step=4;
 assert(rfid_service_start(&req,&ticket)==ESP_OK);finish(ticket);
 assert(wait_for(ticket,true).error==ESP_ERR_NO_MEM&&!reports);
 puts("PASS: actual LF worker admission, stages, copies, allocation/start failures, readback, cancellation, retained stop ownership, retry and stale tickets");
}
