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
#include <stdio.h>
#include <string.h>
#include "host_link_rfid.h"
#include "cmd_rfid_native.h"
#include "lf_rfid.h"
#include "rfid_service.h"
#include "spi_protocol.h"
static bool idle=true;
static unsigned starts,stops,warnings,errors;
void led_signal_error(void){errors++;}
void led_signal_warning(void){warnings++;}
static int start_error, stop_error;
static int field_error, field_stops;
esp_err_t lf_rfid_field_stop_checked(void) { field_stops++;return field_error; }
static rfid_service_request_t submitted;
static rfid_service_snapshot_t snapshot;
const char *esp_err_to_name(int e){(void)e;return "fixture";}
bool host_link_operations_are_idle(void){return idle;}
static rfid_protocol_info_t info={.name="EM4100",.data_size=5,.has_ask=true};
const rfid_protocol_info_t *rfid_protocol_info(rfid_protocol_id_t id){return id<RFID_PROTOCOL_COUNT?&info:NULL;}
esp_err_t rfid_protocol_validate(const rfid_protocol_record_t *record){
 const rfid_protocol_info_t *entry=rfid_protocol_info(record->protocol);
 return entry&&entry->data_size==record->length?ESP_OK:ESP_ERR_INVALID_ARG;
}
int rfid_protocol_label(rfid_protocol_id_t protocol,char *out,size_t n){
 assert(protocol<26&&n==RFID_PROTOCOL_LABEL_SIZE);
 strcpy(out,"EM-Micro EM4100");
 return ESP_OK;
}
static unsigned brief_calls;
static int brief_error;
static bool fail_record_details;
esp_err_t rfid_protocol_describe_record(const rfid_protocol_record_t *record,char *out,size_t size){
 assert(record->length==5&&record->protocol==0&&size==RFID_PROTOCOL_REPORT_SIZE);
 if(fail_record_details)return ESP_ERR_INVALID_SIZE;
 strcpy(out,"Protocol  EM4100\nFamily  EM-Micro");
 return ESP_OK;
}
int rfid_protocol_brief(const rfid_protocol_record_t *record,char *out,size_t n){
  assert(record->protocol==0&&record->length==5&&n==RFID_PROTOCOL_BRIEF_SIZE);
  brief_calls++;
  if(brief_error==1)return ESP_FAIL;
  if(brief_error==2){memset(out,'A',n);return ESP_OK;}
  if(brief_error==3){out[0]='\0';return ESP_OK;}
  strcpy(out,"Variant  EM4100/64");
  return ESP_OK;
}
static unsigned summary_calls;
int rfid_protocol_summary(const rfid_protocol_record_t *record,char *out,size_t n){
  summary_calls++;
  return rfid_protocol_brief(record,out,n);
}
static unsigned display_calls;
int rfid_protocol_display_summary(const rfid_protocol_record_t *record,char *out,size_t n){
  display_calls++;
  return rfid_protocol_brief(record,out,n);
}
int rfid_protocol_find(const char *name,rfid_protocol_id_t *out){if(strcmp(name,"EM4100"))return ESP_ERR_INVALID_ARG;*out=0;return ESP_OK;}
esp_err_t rfid_service_suggest_name(rfid_protocol_id_t protocol,char *out,size_t size){
 const rfid_protocol_info_t *info=rfid_protocol_info(protocol);
 assert(info&&size==RFID_FILE_NAME_SIZE);
 snprintf(out,size,"%s_A5B607D8.rfid",info->name);
 return ESP_OK;
}
int rfid_service_start(const rfid_service_request_t *r,uint32_t *ticket){if(start_error)return start_error;submitted=*r;*ticket=++starts;snapshot=(rfid_service_snapshot_t){.ticket=*ticket,.stage=RFID_STAGE_STARTING,.active=true,.operation=r->operation};return ESP_OK;}
static esp_err_t name_error;
esp_err_t rfid_service_suggest_name_style(rfid_protocol_id_t protocol,rfid_name_style_t style,
                                         char *out,size_t n){
 assert(protocol==0&&style<RFID_NAME_COUNT&&n==RFID_FILE_NAME_SIZE);
 if(name_error)return name_error;
 if(style==RFID_NAME_TOKEN)return rfid_service_suggest_name(protocol,out,n);
 snprintf(out,n,"Test%d.rfid",style);return ESP_OK;
}
static unsigned adjustments;
static rfid_service_drive_t adjusted;
int rfid_service_adjust(rfid_client_t client,uint32_t ticket,const rfid_service_drive_t *drive){
 if(client!=submitted.client || ticket!=snapshot.ticket || snapshot.operation!=RFID_OPERATION_TUNE ||
    !snapshot.active || snapshot.stage!=RFID_STAGE_READING) return ESP_ERR_INVALID_STATE;
 if(drive->frequency_hz<62500 || drive->frequency_hz>140000 || drive->duty_permille<100 ||
    drive->duty_permille>900) return ESP_ERR_INVALID_ARG;
 adjustments++;adjusted=*drive;return ESP_OK;
}
int rfid_service_status(uint32_t ticket,rfid_service_snapshot_t *out){if(ticket!=snapshot.ticket)return ESP_ERR_NOT_FOUND;*out=snapshot;return ESP_OK;}
int rfid_service_stop(uint32_t ticket){if(ticket!=snapshot.ticket)return ESP_ERR_NOT_FOUND;stops++;return stop_error;}
int rfid_service_detach(uint32_t ticket){
  if(ticket!=snapshot.ticket)return ESP_ERR_NOT_FOUND;
  stops++;snapshot.ticket=0;return ESP_OK;
}
static void prepare_library_checks(void) {
  unsigned before=starts,stopped=stops;
  uint8_t input[16]={1,15,255},output[1024],ticket[5]={0};
  host_rf_request_t q={.command=SPI_ID_RFID_START,.payload=input,.length=12,
                        .out=output,.capacity=sizeof(output)};
  for(unsigned i=0;i<12;i++){
    if(i==1)continue;
    uint8_t original=input[i];
    input[i]=i==0?2:i==2?0:1;
    q.length=(i==8||i==9||i==10)?13:12;
    assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length&&starts==before);
    input[i]=original;
  }
  q.length=12;
  idle=false;
  assert(host_rfid_handle(&q)==SPI_STATUS_BUSY&&!q.out_length&&starts==before);
  idle=true;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==4&&starts==before+1);
  assert(submitted.client==RFID_CLIENT_HOST_LINK&&submitted.operation==RFID_OPERATION_PREPARE);
  assert(submitted.protocol==RFID_PROTOCOL_AUTO&&!submitted.timeout_ms&&!submitted.target);
  assert(!submitted.include_folders&&!*submitted.folder&&!*submitted.name&&!*submitted.destination);
  memcpy(ticket,output,4);
  q.command=SPI_ID_RFID_POLL;q.payload=ticket;q.length=5;
  for(ticket[4]=2;ticket[4]<=7;++ticket[4]){
    assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
  }
  q.length=4;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==24&&output[1]==1&&output[3]==1);
  assert(output[2]==15&&!memcmp(output+4,ticket,4));
  q.command=SPI_ID_RFID_STOP;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&output[0]==1&&stops==stopped+1);
  snapshot.stage=RFID_STAGE_STOPPING;snapshot.cleanup_error=ESP_FAIL;
  q.command=SPI_ID_RFID_POLL;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&output[1]==6&&output[12]&&output[3]==1);
  snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;snapshot.cleanup_error=ESP_OK;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==24&&output[1]==7);
  for(unsigned i=8;i<24;i++)assert(!output[i]);
  snapshot.pulses=1;
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  host_rfid_disconnect();host_rfid_disconnect();
  assert(stops==stopped+2&&host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
  q.command=SPI_ID_RFID_START;q.payload=input;q.length=12;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&memcmp(ticket,output,4));
  host_rfid_disconnect();assert(stops==stopped+3);
  char *prepare[]={"rfid","prepare","extra"},*folder[]={"rfid","folder","A","prepare"};
  char *job[]={"rfid","job"};
  assert(cmd_rfid_native_run(3,prepare)==1&&cmd_rfid_native_run(4,folder)==1&&starts==before+2);
  assert(!cmd_rfid_native_run(2,prepare)&&starts==before+3);
  assert(submitted.client==RFID_CLIENT_CONSOLE&&submitted.operation==RFID_OPERATION_PREPARE);
  assert(submitted.protocol==RFID_PROTOCOL_AUTO&&!submitted.timeout_ms&&!*submitted.name);
  assert(!cmd_rfid_native_run(2,job)&&!cmd_rfid_native_interrupt()&&stops==stopped+3);
  snapshot.active=false;snapshot.stage=RFID_STAGE_FAILED;snapshot.error=ESP_ERR_INVALID_STATE;
  assert(cmd_rfid_native_run(2,job)==1&&starts==before+3);
  assert(!cmd_rfid_native_run(2,prepare)&&starts==before+4);
  snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;
  assert(!cmd_rfid_native_run(2,job)&&stops==stopped+3);
}
static void favorites_checks(void) {
  uint8_t input[]={2,23,255,0,0,0,0,0,2,5,3,0,1,0,'A','.','r','a','w','B','o','x'};
  uint8_t output[603],ticket[4];
  unsigned before=starts,stopped=stops;
  host_rf_request_t q={.command=SPI_ID_RFID_START,.payload=input,.length=sizeof(input),
                       .out=output,.capacity=sizeof(output)};
  for(unsigned i=0;i<sizeof(input);i++){
    uint8_t saved=input[i];
    input[i]=i==1?RFID_OPERATION_COUNT:saved?0:1;
    assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length&&starts==before);
    input[i]=saved;
  }
  input[0]=1;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);input[0]=2;
  input[12]=5;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);input[12]=1;
  idle=false;assert(host_rfid_handle(&q)==SPI_STATUS_BUSY);idle=true;
  assert(!host_rfid_handle(&q)&&q.out_length==4&&starts==++before);
  assert(submitted.operation==RFID_OPERATION_FAVORITES&&!submitted.include_folders);
  assert(!strcmp(submitted.folder,"Box")&&!strcmp(submitted.name,"A.raw"));
  assert(submitted.favorite.action==RFID_FAVORITE_PIN&&!submitted.favorite.page);
  memcpy(ticket,output,4);q.command=SPI_ID_RFID_POLL;q.payload=ticket;q.length=4;
  assert(!host_rfid_handle(&q)&&q.out_length==24&&!output[22]&&!output[23]);
  snapshot.favorites.action=RFID_FAVORITE_PIN;
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  snapshot.stage=RFID_STAGE_DONE;snapshot.active=false;
  snapshot.favorites.total=1;snapshot.favorites.paths.count=1;
  rfid_file_path_t *path=&snapshot.favorites.paths.entries[0];
  strcpy(path->folder,"Box");strcpy(path->name,"B.raw");
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  strcpy(path->name,"A.raw");assert(!host_rfid_handle(&q)&&q.out_length==37);
  assert(output[22]==1&&!output[23]&&!memcmp(output+24,"\001\000\001\003Box\005A.raw",13));
  host_rfid_disconnect();assert(stops==++stopped&&host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
  q.command=SPI_ID_RFID_START;q.payload=input;q.length=14;
  input[9]=input[10]=input[12]=0;input[13]=8;
  assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);input[13]=7;
  assert(!host_rfid_handle(&q)&&q.out_length==4&&starts==++before&&submitted.favorite.page==7);
  host_rfid_disconnect();assert(stops==++stopped);
  char *list[]={"rfid","favorites","0","x"},*job[]={"rfid","job"};
  char *pin[]={"rfid","folder","Box","pin","A.raw","extra"};
  assert(cmd_rfid_native_run(3,list)==1&&cmd_rfid_native_run(4,list)==1);
  list[2]="9";assert(cmd_rfid_native_run(3,list)==1);
  list[2]="-1";assert(cmd_rfid_native_run(3,list)==1);
  assert(cmd_rfid_native_run(4,pin)==1&&cmd_rfid_native_run(6,pin)==1);
  pin[4]="../A.raw";assert(cmd_rfid_native_run(5,pin)==1);
  pin[4]="A.raw";pin[3]="favorites";assert(cmd_rfid_native_run(4,pin)==1);
  list[2]="8";
  assert(!cmd_rfid_native_run(3,list)&&starts==++before&&submitted.favorite.page==7);
  assert(!cmd_rfid_native_run(2,job)&&cmd_rfid_native_interrupt()&&stops==++stopped);
  snapshot.active=false;snapshot.stage=RFID_STAGE_CANCELLED;assert(!cmd_rfid_native_run(2,job));
  assert(!cmd_rfid_native_run(2,list)&&starts==++before);
  snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;
  snapshot.favorites.total=5;
  snapshot.favorites.paths=(rfid_file_paths_t){.count=4,.has_more=true,.entries={
     {.name="A.raw"},{.folder="Box",.name="A.raw"},{.name="Z.rfid"},{.name="C.raw"}}};
  assert(!cmd_rfid_native_run(2,job));snapshot.favorites.total=3;assert(cmd_rfid_native_run(2,job));
  pin[3]="pin";assert(!cmd_rfid_native_run(5,pin)&&starts==++before);
  snapshot.active=false;snapshot.stage=RFID_STAGE_FAILED;
  const int errors[]={ESP_ERR_NOT_FOUND,ESP_ERR_INVALID_SIZE,ESP_ERR_NO_MEM,ESP_ERR_NOT_ALLOWED,ESP_FAIL};
  for(unsigned i=0;i<sizeof(errors)/sizeof(*errors);i++){
    snapshot.error=errors[i];assert(cmd_rfid_native_run(2,job)==1);
  }
  snapshot.ticket++;assert(cmd_rfid_native_run(2,job)==1&&starts==before&&!cmd_rfid_native_interrupt());
}
static void organization_checks(void) {
  unsigned before=starts,stopped=stops;
  uint8_t create[]={2,21,255,0,0,0,0,0,0,0,5,0,'B','o','x','/','A'};
  uint8_t move[]={2,22,255,0,0,0,0,0,3,5,5,0,'B','o','x','A','.','r','a','w','B','o','x','/','A'};
  uint8_t rename_raw[]={2,24,255,0,0,0,0,0,5,5,5,0,'B','.','R','A','W','A','.','r','a','w','B','o','x','/','A'};
  uint8_t delete_raw[]={2,25,255,0,0,0,0,0,0,5,5,0,'B','.','R','A','W','B','o','x','/','A'};
  uint8_t *requests[]={create,move,rename_raw,delete_raw};
  size_t lengths[]={sizeof(create),sizeof(move),sizeof(rename_raw),sizeof(delete_raw)};
  const char *names[]={"","A.raw","A.raw","B.RAW"},*destinations[]={"","Box","B.RAW",""};
  uint8_t output[603],ticket[4];
  for(unsigned i=0;i<sizeof(requests)/sizeof(*requests);i++){
    uint8_t *input=requests[i];
    host_rf_request_t q={.command=SPI_ID_RFID_START,.payload=input,.length=lengths[i],
                         .out=output,.capacity=sizeof(output)};
    for(unsigned j=0;j<q.length;j++){
      uint8_t saved=input[j];
      input[j]=j==1?RFID_OPERATION_COUNT:saved?0:1;
      assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length&&starts==before);
      input[j]=saved;
    }
    input[0]=1;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);input[0]=2;
    input[12]='.';assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);input[12]='B';
    idle=false;assert(host_rfid_handle(&q)==SPI_STATUS_BUSY);idle=true;
    assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==4&&starts==++before);
    assert(submitted.operation==input[1]&&!submitted.include_folders&&!submitted.timeout_ms);
    assert(!strcmp(submitted.folder,"Box/A")&&!strcmp(submitted.name,names[i]));
    assert(!strcmp(submitted.destination,destinations[i])&&!submitted.record.length);
    memcpy(ticket,output,4);q.command=SPI_ID_RFID_POLL;q.payload=ticket;q.length=4;
    q.capacity=23;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
    q.capacity=sizeof(output);
    assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==24&&output[1]==RFID_STAGE_STARTING);
    snapshot.pulses=1;assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
    snapshot.pulses=0;snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;
    assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==24&&output[1]==RFID_STAGE_DONE);
    for(unsigned j=16;j<24;j++)assert(!output[j]);
    host_rfid_disconnect();assert(stops==++stopped&&host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
  }
  char *make[]={"rfid","mkdir","assets/Bad","extra"},*job[]={"rfid","job"};
  char *args[]={"rfid","folder","Box","move","A.raw","/","--confirm","extra"};
  assert(cmd_rfid_native_run(2,make)==1&&cmd_rfid_native_run(3,make)==1);
  make[2]="Box/B";assert(cmd_rfid_native_run(4,make)==1);
  assert(cmd_rfid_native_run(6,args)==1&&cmd_rfid_native_run(8,args)==1);
  const char *bad[]={"","box","assets","/root","..","A//B"};
  for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++){
    args[5]=(char *)bad[i];assert(cmd_rfid_native_run(7,args)==1);
  }
  args[5]="/";args[6]="--bad";assert(cmd_rfid_native_run(7,args)==1);
  args[6]="--confirm";assert(starts==before);
  assert(!cmd_rfid_native_run(3,make)&&starts==++before);
  assert(cmd_rfid_native_interrupt()&&stops==++stopped);
  snapshot.active=false;snapshot.stage=RFID_STAGE_CANCELLED;
  assert(!cmd_rfid_native_run(2,job));
  assert(!cmd_rfid_native_run(7,args)&&starts==++before&&!submitted.destination[0]);
  assert(!cmd_rfid_native_run(2,job)&&cmd_rfid_native_interrupt()&&stops==++stopped);
  snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;
  assert(!cmd_rfid_native_run(2,job)&&!cmd_rfid_native_interrupt());
  snapshot.stage=RFID_STAGE_FAILED;
  const int errors[]={RFID_FILE_ERR_NAME_IN_USE,ESP_ERR_NOT_FOUND,ESP_FAIL,ESP_ERR_INVALID_RESPONSE};
  for(unsigned i=0;i<sizeof(errors)/sizeof(*errors);i++){
    snapshot.error=errors[i];assert(cmd_rfid_native_run(2,job)==1);
  }
  snapshot.ticket++;
  assert(cmd_rfid_native_run(2,job)==1&&starts==before&&stops==stopped);
  for(unsigned i=0;i<2;i++){
    char *rename_command[]={"rfid","folder","Lab","raw_rename","One.raw","Two.RAW","--confirm","x"};
    char *delete_command[]={"rfid","folder","Lab","raw_delete","Two.RAW","--confirm","x"};
    char **argv=i?delete_command:rename_command;
    int count=i?6:7;
    assert(cmd_rfid_native_run(count-1,argv)==1&&cmd_rfid_native_run(count+1,argv)==1);
    argv[count-1]="--wrong";assert(cmd_rfid_native_run(count,argv)==1);argv[count-1]="--confirm";
    argv[2]="Assets";assert(cmd_rfid_native_run(count,argv)==1);argv[2]="Lab";
    argv[4]="One.rfid";assert(cmd_rfid_native_run(count,argv)==1);argv[4]=i?"Two.RAW":"One.raw";
    if(!i){
      argv[5]="one.RAW";assert(cmd_rfid_native_run(count,argv)==1);
      argv[5]="../X.raw";assert(cmd_rfid_native_run(count,argv)==1);argv[5]="Two.RAW";
    }
    assert(starts==before&&!cmd_rfid_native_run(count,argv)&&starts==++before);
    assert(submitted.operation==(i?RFID_OPERATION_RAW_DELETE:RFID_OPERATION_RAW_RENAME));
    assert(!strcmp(submitted.name,argv[4])&&!strcmp(submitted.folder,"Lab"));
    assert(!strcmp(submitted.destination,i?"":"Two.RAW")&&!submitted.timeout_ms);
    assert(!cmd_rfid_native_run(2,job)&&cmd_rfid_native_interrupt()&&stops==++stopped);
    snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;
    assert(!cmd_rfid_native_run(2,job)&&!cmd_rfid_native_interrupt());
    snapshot.stage=RFID_STAGE_FAILED;
    int faults[]={ESP_ERR_NOT_FOUND,RFID_FILE_ERR_NAME_IN_USE,ESP_ERR_INVALID_RESPONSE,ESP_FAIL};
    for(unsigned j=0;j<sizeof(faults)/sizeof(*faults);j++){
      snapshot.error=faults[j];assert(cmd_rfid_native_run(2,job)==1);
    }
    snapshot.ticket++;assert(cmd_rfid_native_run(2,job)==1&&starts==before&&stops==stopped);
  }
}

static void search_checks(void) {
  unsigned before=starts,stopped=stops;
  uint8_t input[32]={2,20,255,0,0,0,0,0,2,6,3,0,'A','B','A','B','.','r','a','w','B','o','x'};
  uint8_t output[603],ticket[5]={0};
  host_rf_request_t q={.command=SPI_ID_RFID_START,.payload=input,.length=23,
                       .out=output,.capacity=sizeof(output)};
  for(unsigned i=0;i<23;i++){
    uint8_t saved=input[i];
    input[i]=i==1?RFID_OPERATION_COUNT:saved?0:1;
    assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length&&starts==before);
    input[i]=saved;
  }
  input[12]='Z';assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);input[12]='A';
  input[13]='*';assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);input[13]='B';
  idle=false;assert(host_rfid_handle(&q)==SPI_STATUS_BUSY);idle=true;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==4);
  assert(submitted.operation==RFID_OPERATION_SEARCH&&!submitted.include_folders);
  assert(!strcmp(submitted.folder,"Box")&&!strcmp(submitted.name,"AB.raw")&&!strcmp(submitted.query,"AB"));
  memcpy(ticket,output,4);q.command=SPI_ID_RFID_POLL;q.payload=ticket;q.length=4;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==24&&!output[22]&&!output[23]);
  snapshot.paths.count=1;assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  snapshot.stage=RFID_STAGE_DONE;snapshot.active=false;
  strcpy(snapshot.paths.entries[0].folder,"Box");
  strcpy(snapshot.paths.entries[0].name,"AB.raw");
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  strcpy(snapshot.paths.entries[0].name,"AB.rfid");
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==36&&!output[20]&&output[22]==1);
  assert(!memcmp(output+24,"\003Box\007AB.rfid",12));
  snapshot.paths.count=4;snapshot.paths.has_more=true;
  for(unsigned i=0;i<4;i++){
    rfid_file_path_t *path=&snapshot.paths.entries[i];
    memset(path->folder,'C'+i,63);path->folder[63]=0;
    memset(path->name,'X',56);strcpy(path->name+56,"ab.rfid");
  }
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==536&&output[22]==4&&output[23]==1);
  snapshot.paths.entries[0].name[56]='z';
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  host_rfid_disconnect();assert(stops==stopped+1&&host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
  char *search[]={"rfid","search","AB","AB.raw","Box","extra"},*job[]={"rfid","job"};
  assert(cmd_rfid_native_run(2,search)==1&&cmd_rfid_native_run(6,search)==1);
  search[2]="A/B";assert(cmd_rfid_native_run(3,search)==1);
  search[2]="Other";assert(cmd_rfid_native_run(4,search)==1);
  search[2]="AB";assert(!cmd_rfid_native_run(5,search)&&starts==before+2);
  assert(!strcmp(submitted.query,"AB")&&!strcmp(submitted.folder,"Box")&&!submitted.timeout_ms);
  assert(!cmd_rfid_native_run(2,job)&&cmd_rfid_native_interrupt()&&stops==stopped+2);
  snapshot.active=false;snapshot.stage=RFID_STAGE_CANCELLED;assert(!cmd_rfid_native_run(2,job));
  assert(!cmd_rfid_native_run(3,search)&&starts==before+3);
  snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;
  assert(!cmd_rfid_native_run(2,job));
  snapshot.paths=(rfid_file_paths_t){.count=4,.has_more=true,.entries={
    {.name="Aba.raw"},{.name="Abc.rfid"},{.folder="Box",.name="Abc.rfid"},
    {.folder="My Lab",.name="Abc Test.raw"}}};
  assert(!cmd_rfid_native_run(2,job));
  snapshot.paths.entries[3]=snapshot.paths.entries[2];assert(cmd_rfid_native_run(2,job)==1);
  memset(&snapshot.paths,0,sizeof(snapshot.paths));snapshot.stage=RFID_STAGE_FAILED;
  const int errors[]={ESP_ERR_INVALID_SIZE,ESP_ERR_NO_MEM,ESP_FAIL};
  for(unsigned i=0;i<sizeof(errors)/sizeof(*errors);i++){
    snapshot.error=errors[i];assert(cmd_rfid_native_run(2,job)==1);
  }
  assert(starts==before+3);
}
static void file_information_checks(void) {
  unsigned before=starts,stopped=stops;
  uint8_t input[24]={2,19,255,0,0,0,0,0,0,6,3,0,'A','.','R','F','I','D','B','o','x'};
  uint8_t output[603],ticket[5]={0};
  host_rf_request_t q={.command=SPI_ID_RFID_START,.payload=input,.length=21,
                       .out=output,.capacity=sizeof(output)};
  for(unsigned i=0;i<21;i++){
    uint8_t saved=input[i];
    input[i]=i==1?RFID_OPERATION_COUNT:saved?0:1;
    assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length&&starts==before);
    input[i]=saved;
  }
  input[10]=0;q.length=18;input[0]=1;
  assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
  input[0]=2;input[12]='/';assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);input[12]='A';
  input[17]='X';assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);input[17]='D';
  idle=false;assert(host_rfid_handle(&q)==SPI_STATUS_BUSY);idle=true;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==4);
  assert(submitted.operation==RFID_OPERATION_FILE_INFO&&!submitted.include_folders);
  assert(!*submitted.folder&&!strcmp(submitted.name,"A.RFID")&&!submitted.record.length);
  memcpy(ticket,output,4);q.command=SPI_ID_RFID_POLL;q.payload=ticket;q.length=4;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==26&&!output[24]);
  snapshot.pulses=1;assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);snapshot.pulses=0;
  strcpy(snapshot.report,"RFID  EM4100");
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  snapshot.stage=RFID_STAGE_DONE;snapshot.active=false;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==38&&!memcmp(output+26,"RFID  EM4100",12));
  snapshot.has_record=true;assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  host_rfid_disconnect();assert(stops==stopped+1);
  char *info[]={"rfid","file_info","A.txt","extra"},*job[]={"rfid","job"};
  char *nested[]={"rfid","folder","Box","file_info","A.raw"};
  assert(cmd_rfid_native_run(2,info)==1&&cmd_rfid_native_run(3,info)==1);
  info[2]="../X.rfid";assert(cmd_rfid_native_run(3,info)==1);
  info[2]="A.RFID";assert(cmd_rfid_native_run(4,info)==1&&starts==before+1);
  assert(!cmd_rfid_native_run(3,info)&&!submitted.timeout_ms);
  assert(!cmd_rfid_native_run(2,job)&&cmd_rfid_native_interrupt()&&stops==stopped+2);
  snapshot.active=false;snapshot.stage=RFID_STAGE_CANCELLED;
  assert(!cmd_rfid_native_run(2,job));
  assert(!cmd_rfid_native_run(5,nested)&&!strcmp(submitted.folder,"Box")&&!strcmp(submitted.name,"A.raw"));
  snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;strcpy(snapshot.report,"Header  RAW v1");
  assert(!cmd_rfid_native_run(2,job));
  snapshot.stage=RFID_STAGE_FAILED;snapshot.report[0]=0;
  const int errors[]={ESP_ERR_NOT_FOUND,ESP_ERR_NO_MEM,ESP_FAIL};
  for(unsigned i=0;i<sizeof(errors)/sizeof(*errors);i++){
    snapshot.error=errors[i];assert(cmd_rfid_native_run(2,job)==1);
  }
  assert(starts==before+3);
}
static void raw_pair_checks(void) {
  uint8_t input[32]={2,27,255,0,0,0,0,0,0,9,3,0},output[603],ticket[5]={0,0,0,0,8};
  unsigned before=starts;
  memcpy(input+12,"A.AsK.RAWBox",12);
  host_rf_request_t q={.command=SPI_ID_RFID_START,.payload=input,.length=24,
                       .out=output,.capacity=sizeof(output)};
  for(unsigned i=0;i<24;i++){
    uint8_t saved=input[i];input[i]=i==1?RFID_OPERATION_COUNT:saved?0:1;
    assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length&&starts==before);
    input[i]=saved;
  }
  input[14]='B';assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);input[14]='A';
  input[0]=1;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);input[0]=2;
  idle=false;assert(host_rfid_handle(&q)==SPI_STATUS_BUSY);idle=true;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==4&&starts==before+1);
  assert(submitted.operation==RFID_OPERATION_RAW_PAIR&&!submitted.is_archive);
  assert(!strcmp(submitted.name,"A.AsK.RAW")&&!strcmp(submitted.folder,"Box"));
  memcpy(ticket,output,4);q.command=SPI_ID_RFID_POLL;q.payload=ticket;q.length=5;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==36&&output[0]==8&&output[2]==27);
  for(unsigned i=24;i<36;i++)assert(!output[i]);
  snapshot.raw.part=RFID_RAW_PART_ASK;
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  snapshot.raw.size=4096;snapshot.raw.offset=2048;
  for(unsigned part=0;part<=RFID_RAW_PART_COUNT;part++){
    snapshot.raw.part=part;
    if(part==RFID_RAW_PART_NONE||part==RFID_RAW_PART_COUNT){
      assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
    }else{
      assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==36&&output[33]==part);
      assert(output[25]==16&&output[29]==8&&!output[32]&&!output[34]&&!output[35]);
    }
  }
  snapshot.raw.part=RFID_RAW_PART_PSK;
  snapshot.raw.issue=RFID_RAW_ISSUE_BLOCK_LENGTH;
  snapshot.stage=RFID_STAGE_FAILED;snapshot.active=false;snapshot.error=ESP_ERR_INVALID_RESPONSE;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==36&&output[33]==2&&output[32]==9);
  assert(rfid_service_can_inspect_file(&snapshot));
  snapshot.raw=(rfid_file_raw_progress_t){.part=RFID_RAW_PART_PSK};
  snapshot.error=ESP_ERR_NOT_FOUND;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==36&&output[33]==2&&!output[32]);
  assert(!rfid_service_can_inspect_file(&snapshot));
  snapshot.stage=RFID_STAGE_DONE;snapshot.error=ESP_OK;
  strcpy(snapshot.report,"ASK\nPSK");
  snapshot.raw=(rfid_file_raw_progress_t){.size=26,.offset=26,.part=RFID_RAW_PART_ASK};
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  snapshot.raw.part=RFID_RAW_PART_PSK;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==43&&output[33]==2&&output[34]==7);
  assert(!memcmp(output+36,"ASK\nPSK",7));
  q.length=4;assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==33&&output[24]==7);
  assert(!memcmp(output+26,"ASK\nPSK",7));
  host_rfid_disconnect();
  input[0]=3;input[11]=1;q.command=SPI_ID_RFID_START;q.payload=input;q.length=24;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&submitted.is_archive&&q.out_length==4);
  memcpy(ticket,output,4);q.command=SPI_ID_RFID_STOP;q.payload=ticket;q.length=4;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==1&&output[0]);
  host_rfid_disconnect();
  q.command=SPI_ID_RFID_POLL;
  assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
}
static void archive_checks(void) {
  unsigned before=starts,stopped=stops;
  uint8_t input[32]={3,19,255,0,0,0,0,0,0,6,3,1,'A','.','R','F','I','D','B','o','x'};
  uint8_t output[603];
  host_rf_request_t q={.command=SPI_ID_RFID_START,.payload=input,.length=21,
                       .out=output,.capacity=sizeof(output)};
  for(unsigned i=0;i<RFID_OPERATION_COUNT;i++){
    if(rfid_service_allows_archive(i))continue;
    input[1]=i;
    assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length&&starts==before);
  }
  input[1]=19;
  for(unsigned i=0;i<21;i++){
    uint8_t saved=input[i];input[i]=saved?0:1;
    assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length&&starts==before);
    input[i]=saved;
  }
  input[11]=2;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);input[11]=1;
  input[0]=2;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);input[0]=3;
  memcpy(input+18,"ASSETS",6);input[10]=6;q.length=24;
  assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length&&starts==before);
  memcpy(input+18,"Box",3);input[10]=3;q.length=21;
  idle=false;assert(host_rfid_handle(&q)==SPI_STATUS_BUSY&&starts==before);idle=true;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==4);
  assert(submitted.is_archive&&submitted.operation==RFID_OPERATION_FILE_INFO);
  assert(!strcmp(submitted.folder,"Box")&&!strcmp(submitted.name,"A.RFID"));
  host_rfid_disconnect();
  input[1]=18;input[9]=5;input[10]=0;q.length=17;memcpy(input+12,"A.raw",5);
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==4);
  assert(submitted.is_archive&&submitted.operation==RFID_OPERATION_RAW_ANALYZE);
  assert(!*submitted.folder&&!strcmp(submitted.name,"A.raw"));
  host_rfid_disconnect();
  input[0]=2;input[11]=0;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&!submitted.is_archive&&q.out_length==4);
  host_rfid_disconnect();
  input[0]=3;input[1]=20;input[8]=1;input[9]=0;input[11]=1;input[12]='.';q.length=13;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==4);
  assert(submitted.is_archive&&submitted.operation==RFID_OPERATION_SEARCH);
  assert(!strcmp(submitted.query,".")&&!*submitted.folder&&!*submitted.name);
  uint8_t ticket[4];memcpy(ticket,output,sizeof(ticket));
  q.command=SPI_ID_RFID_POLL;q.payload=ticket;q.length=sizeof(ticket);
  snapshot.stage=RFID_STAGE_DONE;snapshot.active=false;snapshot.paths.count=1;
  strcpy(snapshot.paths.entries[0].folder,"Box/ASSETS");
  strcpy(snapshot.paths.entries[0].name,"Test.raw");
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  strcpy(snapshot.paths.entries[0].folder,"Box");
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==37&&output[22]==1);
  host_rfid_disconnect();
  assert(starts==before+4&&stops==stopped+4);
}

static void raw_library_checks(void) {
  unsigned before=starts,stopped=stops;
  uint8_t input[24]={2,18,255,0,0,0,0,0,0,5,3,0,'A','.','r','a','w','B','o','x'};
  uint8_t output[603],ticket[5]={0};
  host_rf_request_t q={.command=SPI_ID_RFID_START,.payload=input,.length=20,
                       .out=output,.capacity=sizeof(output)};
  for(unsigned i=0;i<20;i++){
    uint8_t saved=input[i];
    input[i]=saved?0:1;
    assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length&&starts==before);
    input[i]=saved;
  }
  input[12]='/';assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);input[12]='A';
  idle=false;assert(host_rfid_handle(&q)==SPI_STATUS_BUSY);idle=true;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==4);
  assert(!submitted.include_folders&&submitted.operation==RFID_OPERATION_RAW_ANALYZE);
  assert(!strcmp(submitted.folder,"Box")&&!strcmp(submitted.name,"A.raw"));
  memcpy(ticket,output,4);q.command=SPI_ID_RFID_POLL;q.payload=ticket;q.length=4;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==26&&!output[24]&&!output[25]);
  snapshot.pulses=1;assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);snapshot.pulses=0;
  ticket[4]=8;q.length=5;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==35&&output[0]==8);
  for(unsigned i=24;i<35;i++)assert(!output[i]);
  snapshot.raw=(rfid_file_raw_progress_t){.size=4194304,.offset=0x123456};
  const uint8_t expected[]={0,0,64,0,0x56,0x34,0x12,0,0,0,0};
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==35&&!memcmp(output+24,expected,11));
  snapshot.raw.size++;assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  snapshot.raw.size--;snapshot.raw.offset=23;
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  snapshot.raw.offset=4194304;
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  snapshot.active=false;snapshot.stage=RFID_STAGE_FAILED;
  snapshot.error=ESP_ERR_INVALID_RESPONSE;
  const unsigned sizes[]={0,9,26,26,26,26,26,20,22,26,25,30,27,27,26};
  const unsigned offsets[]={0,9,0,4,8,12,16,20,22,20,25,28,25,27,26};
  for(unsigned i=1;i<RFID_RAW_ISSUE_COUNT;i++){
    snapshot.error=i==RFID_RAW_ISSUE_VERSION?ESP_ERR_NOT_SUPPORTED:ESP_ERR_INVALID_RESPONSE;
    snapshot.raw=(rfid_file_raw_progress_t){.size=sizes[i],.offset=offsets[i],.issue=i};
    assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==35&&output[0]==8);
    assert(output[24]==sizes[i]&&output[28]==offsets[i]&&output[32]==i&&!output[33]&&!output[34]);
    q.length=4;assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==26&&output[0]==1);
    assert(!output[24]&&!output[25]);
    q.length=5;snapshot.raw.offset=sizes[i]+1;
    assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
    snapshot.raw.offset=offsets[i];snapshot.error=ESP_FAIL;
    assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  }
  snapshot.raw.issue=RFID_RAW_ISSUE_COUNT;snapshot.error=ESP_ERR_INVALID_RESPONSE;
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  snapshot.error=ESP_OK;snapshot.stage=RFID_STAGE_CANCELLED;
  snapshot.raw.issue=RFID_RAW_ISSUE_NONE;
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  snapshot.raw=(rfid_file_raw_progress_t){0};
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==35);
  snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;
  strcpy(snapshot.report,"Pairs  1");
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  snapshot.raw=(rfid_file_raw_progress_t){.size=26,.offset=26};
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==43&&output[33]==8);
  assert(output[24]==26&&output[28]==26&&!output[32]&&!memcmp(output+35,"Pairs  1",8));
  snapshot.raw.part=RFID_RAW_PART_ASK;
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  snapshot.raw.part=RFID_RAW_PART_NONE;
  q.length=4;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==34&&!memcmp(output+26,"Pairs  1",8));
  ticket[4]=2;q.length=5;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
  host_rfid_disconnect();
  input[1]=17;input[9]=input[10]=0;q.command=SPI_ID_RFID_START;q.payload=input;q.length=12;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&submitted.include_folders);
  memcpy(ticket,output,4);q.command=SPI_ID_RFID_POLL;q.payload=ticket;q.length=4;
  ticket[4]=8;q.length=5;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
  q.length=4;
  snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;snapshot.files.count=1;
  strcpy(snapshot.files.names[0],"Wrong.rfid");assert(host_rfid_handle(&q)==SPI_STATUS_ERROR);
  strcpy(snapshot.files.names[0],"A.RAW");
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&output[22]==1&&q.out_length==30);
  host_rfid_disconnect();assert(stops==stopped+2);
  char *analyze[]={"rfid","raw_analyze","../A.raw","extra"};
  char *list[]={"rfid","raw_list","A.raw","extra"},*job[]={"rfid","job"};
  assert(cmd_rfid_native_run(2,analyze)==1&&cmd_rfid_native_run(3,analyze)==1);
  assert(cmd_rfid_native_run(4,list)==1&&cmd_rfid_native_run(4,analyze)==1);
  assert(starts==before+2);
  assert(!cmd_rfid_native_run(3,list)&&!strcmp(submitted.name,"A.raw")&&submitted.include_folders);
  assert(cmd_rfid_native_interrupt()&&stops==stopped+3);
  snapshot.stage=RFID_STAGE_DONE;snapshot.active=false;snapshot.files.count=1;
  strcpy(snapshot.files.names[0],"B.raw");snapshot.files.has_more=true;
  assert(!cmd_rfid_native_run(2,job));
  analyze[2]="A.raw";assert(!cmd_rfid_native_run(3,analyze)&&!submitted.timeout_ms);
  snapshot.operation=RFID_OPERATION_RAW_LIST;
  assert(!cmd_rfid_native_interrupt()&&stops==stopped+3);
  snapshot.operation=RFID_OPERATION_RAW_ANALYZE;
  snapshot.ticket++;assert(!cmd_rfid_native_interrupt()&&stops==stopped+3);snapshot.ticket--;
  assert(cmd_rfid_native_interrupt()&&stops==stopped+4);
  snapshot.stage=RFID_STAGE_STOPPING;snapshot.cleanup_error=ESP_FAIL;
  assert(cmd_rfid_native_interrupt()&&stops==stopped+5);snapshot.cleanup_error=ESP_OK;
  snapshot.stage=RFID_STAGE_FAILED;snapshot.active=false;
  assert(!cmd_rfid_native_interrupt()&&stops==stopped+5);
  const int errors[]={ESP_FAIL,ESP_ERR_INVALID_RESPONSE,ESP_ERR_NO_MEM,ESP_ERR_INVALID_SIZE,ESP_ERR_NOT_SUPPORTED,ESP_ERR_NOT_FOUND};
  for(unsigned i=0;i<sizeof(errors)/sizeof(*errors);i++){
    snapshot.error=errors[i];assert(cmd_rfid_native_run(2,job)==1);
  }
  assert(starts==before+4);
}
static void locate_library_checks(bool raw) {
  unsigned before=starts,stopped=stops;
  const uint8_t operation=raw?26:16;
  uint8_t input[80]={2,operation,255,0,0,0,0,0,0,1,0,0,'B'};
  uint8_t output[603],ticket[5]={0};
  host_rf_request_t q={.command=SPI_ID_RFID_START,.payload=input,.length=13,
                       .out=output,.capacity=sizeof(output)};
  for(unsigned i=0;i<13;i++){
    uint8_t saved=input[i];
    input[i]=i==1?RFID_OPERATION_COUNT:i==2||i==9||i==12?0:1;
    q.length=(i==8||i==10)?14:i==9?12:13;
    assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length&&starts==before);
    input[i]=saved;
  }
  q.length=13;idle=false;
  assert(host_rfid_handle(&q)==SPI_STATUS_BUSY&&!q.out_length&&starts==before);
  idle=true;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==4&&starts==before+1);
  assert(submitted.client==RFID_CLIENT_HOST_LINK&&submitted.operation==operation);
  assert(submitted.include_folders&&!submitted.timeout_ms&&!*submitted.folder&&!strcmp(submitted.name,"B"));
  assert(!submitted.record.length&&!submitted.target&&submitted.protocol==RFID_PROTOCOL_AUTO);
  memcpy(ticket,output,4);
  q.command=SPI_ID_RFID_POLL;q.payload=ticket;q.length=5;
  for(ticket[4]=2;ticket[4]<=7;++ticket[4]){
    assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
  }
  q.length=4;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==24&&output[1]==1&&output[2]==operation);
  snapshot.files.position=8;
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  q.command=SPI_ID_RFID_STOP;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&output[0]==1&&stops==stopped+1);
  snapshot.files.position=0;snapshot.stage=RFID_STAGE_STOPPING;snapshot.cleanup_error=ESP_FAIL;
  q.command=SPI_ID_RFID_POLL;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==24&&output[1]==6&&output[12]);
  snapshot.active=false;snapshot.stage=RFID_STAGE_CANCELLED;snapshot.cleanup_error=ESP_OK;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==24&&output[1]==8);
  for(unsigned i=16;i<24;i++)assert(!output[i]);
  host_rfid_disconnect();assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
  q.command=SPI_ID_RFID_START;q.payload=input;q.length=16;
  input[10]=3;memcpy(input+13,"Box",3);
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&!strcmp(submitted.folder,"Box"));
  memcpy(ticket,output,4);input[12]='Z';
  q.command=SPI_ID_RFID_POLL;q.length=4;q.payload=ticket;
  snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;
  snapshot.files.count=1;snapshot.files.is_folder[0]=true;
  strcpy(snapshot.files.names[0],"B");
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==29&&output[20]==1&&output[22]==1);
  assert(!output[23]&&!output[24]&&!output[25]&&!output[26]&&output[27]==1&&output[28]=='B');
  for(unsigned i=0;i<8;i++){
    rfid_service_snapshot_t previous=snapshot;
    if(i==0)snapshot.files.position=1;
    if(i==1)snapshot.files.position=8;
    if(i==2)snapshot.files.has_more=true;
    if(i==3)strcpy(snapshot.files.cursor,"A");
    if(i==4)strcpy(snapshot.files.names[0],"Z");
    if(i==5)snapshot.pulses=1;
    if(i==6)snapshot.files.count=0;
    if(i==7)snapshot.record.length=1;
    assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
    snapshot=previous;
  }
  host_rfid_disconnect();
  const char *suffix=raw?".RAW":".rfid";
  size_t stem=63-strlen(suffix);
  input[9]=63;input[10]=0;memset(input+12,'8',stem);memcpy(input+12+stem,suffix,63-stem);
  q.command=SPI_ID_RFID_START;q.payload=input;q.length=75;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK);
  memcpy(ticket,output,4);
  q.command=SPI_ID_RFID_POLL;q.payload=ticket;q.length=4;
  snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;
  snapshot.files.count=8;snapshot.files.position=4095;
  memset(snapshot.files.cursor,'0',stem);strcpy(snapshot.files.cursor+stem,suffix);
  for(unsigned i=0;i<8;i++){
    memset(snapshot.files.names[i],'1'+i,stem);strcpy(snapshot.files.names[i]+stem,suffix);
  }
  q.capacity=601;
  assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
  q.capacity=602;output[602]=0x5a;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==602&&output[602]==0x5a);
  assert(!output[20]&&!output[21]&&output[22]==8&&!output[23]&&output[24]==255&&output[25]==15);
  assert(output[26]==63&&!memcmp(output+27,snapshot.files.cursor,63));
  for(unsigned i=0;i<8;i++){
    assert(output[90+64*i]==63&&!memcmp(output+91+64*i,snapshot.files.names[i],63));
  }
  host_rfid_disconnect();host_rfid_disconnect();
  assert(starts==before+3&&host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
  char *command=raw?"raw_locate":"locate",*office=raw?"Office.raw":"Office.rfid";
  char *locate[]={"rfid",command,office,"extra"};
  char *folder[]={"rfid","folder","Box",command,"Café","extra"};
  char *job[]={"rfid","job"};
  before=starts;
  assert(cmd_rfid_native_run(2,locate)==1&&cmd_rfid_native_run(4,locate)==1);
  assert(cmd_rfid_native_run(4,folder)==1&&cmd_rfid_native_run(6,folder)==1&&starts==before);
  assert(!cmd_rfid_native_run(5,folder)&&starts==before+1);
  assert(submitted.operation==operation&&submitted.client==RFID_CLIENT_CONSOLE);
  assert(!submitted.timeout_ms&&submitted.include_folders&&!strcmp(submitted.name,"Café"));
  assert(!strcmp(submitted.folder,"Box")&&!cmd_rfid_native_run(2,job));
  snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;
  snapshot.files.count=2;snapshot.files.position=9;snapshot.files.is_folder[1]=true;
  strcpy(snapshot.files.cursor,raw?"Anchor.raw":"Anchor.rfid");
  strcpy(snapshot.files.names[0],raw?"B.raw":"B.rfid");strcpy(snapshot.files.names[1],"Café");
  assert(!cmd_rfid_native_run(2,job));
  strcpy(snapshot.files.names[1],"BadPage");
  assert(cmd_rfid_native_run(2,job)==1);
  assert(!cmd_rfid_native_run(3,locate)&&!strcmp(submitted.name,office)&&!*submitted.folder);
  snapshot.active=false;snapshot.stage=RFID_STAGE_FAILED;snapshot.error=ESP_ERR_NOT_FOUND;
  assert(cmd_rfid_native_run(2,job)==1);
  snapshot.error=ESP_ERR_NO_MEM;assert(cmd_rfid_native_run(2,job)==1&&starts==before+2);
}
int main(void){
 cmd_rfid_native_help();
 assert(!cmd_rfid_native_interrupt() && !stops && !field_stops && !starts);
 char *off[]={"rfid","off","extra"};
 assert(cmd_rfid_native_run(3,off)==1 && !field_stops);
 field_error=ESP_ERR_INVALID_STATE;
 assert(cmd_rfid_native_run(2,off)==1 && field_stops==1 && !errors);
 field_error=LF_RFID_ERR_OUTPUT_HIGH;
 assert(cmd_rfid_native_run(2,off)==1 && field_stops==2 && errors==1);
 field_error=ESP_OK;
 assert(cmd_rfid_native_run(2,off)==0 && field_stops==3 && errors==1);
 uint8_t bytes[128]={1,0,255,0,0x98,0x3A},output[1024];host_rf_request_t q={.command=SPI_ID_RFID_START,.payload=bytes,.length=12,.out=output,.capacity=sizeof(output)};
 assert(host_rfid_handle(NULL)==SPI_STATUS_INVALID_ARG);
 for(unsigned length=0;length<12;length++){q.length=length;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!starts);}
 q.length=12;for(unsigned index=0;index<3;index++){unsigned offset=index==0?0:index==1?10:11;uint8_t saved=bytes[offset];bytes[offset]=2;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);bytes[offset]=saved;}
 for (unsigned op = 0; op <= RFID_OPERATION_COUNT; op++) {
   bytes[1] = op;
   bytes[8] = (op == RFID_OPERATION_READ || op == RFID_OPERATION_LIST || op == RFID_OPERATION_FIELD);
   q.length = 12 + bytes[8];
   assert(host_rfid_handle(&q) == SPI_STATUS_INVALID_ARG && !starts);
 }
 bytes[1]=RFID_OPERATION_READ;bytes[8]=0;bytes[9]=1;bytes[12]='x';q.length=13;
 assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG && !starts);
 bytes[9]=0;bytes[3]=RFID_PROGRAM_COUNT;q.length=12;
 assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG && !starts);bytes[3]=0;
 idle=false;assert(host_rfid_handle(&q)==SPI_STATUS_BUSY&&!starts);idle=true;
 start_error=ESP_ERR_INVALID_STATE;
 assert(host_rfid_handle(&q)==SPI_STATUS_BUSY&&!starts&&!q.out_length);
 start_error=ESP_ERR_NO_MEM;
 assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!starts&&!q.out_length);
 start_error=ESP_ERR_NOT_SUPPORTED;assert(host_rfid_handle(&q)==SPI_STATUS_UNSUPPORTED);start_error=0;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==4&&output[0]==1&&submitted.timeout_ms==15000&&submitted.client==RFID_CLIENT_HOST_LINK);
 uint8_t ticket[4]={1};q.command=SPI_ID_RFID_POLL;q.payload=ticket;q.length=4;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==24&&output[3]==1);
 snapshot.stage=RFID_STAGE_READING;snapshot.read_flags=RFID_READ_AUTO|RFID_READ_ASK|RFID_READ_SIGNAL;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==24&&output[20]==21&&!output[21]);
 uint8_t progress[6]={1,0,0,0,2,0};
 q.payload=progress;q.length=5;
 snapshot.read_activity=(rfid_service_read_activity_t){.ask_starts=2,.psk_starts=1,.candidate_starts=1,
                                                       .signal_starts=0x10203,.last_mode=RFID_READ_ASK};
 snapshot.pulses=0x2000000;
 const uint8_t totals[8]={3,2,1,0,2,1,1,1};
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==32&&output[0]==2);
 assert(output[20]==21&&!memcmp(output+24,totals,8));
 q.length=6;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
 q.length=5;progress[4]=6;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
 progress[4]=5;assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
 progress[4]=4;
 assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
 snapshot.read_activity.event_count=0x2040a;
 const uint8_t history[12]={10,4,2,0,4,3,4,3,4,3,4,3};
 memcpy(snapshot.read_activity.events,history+4,8);
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==45&&output[0]==4);
 assert(output[20]==21&&!memcmp(output+24,totals,8)&&!output[32]&&!memcmp(output+33,history,12));
 progress[4]=8;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
 for(unsigned version=5;version<=7;version+=2){
  progress[4]=version;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==45&&output[0]==version);
  assert(!summary_calls&&!display_calls&&!output[32]&&!memcmp(output+33,history,12));
  progress[0]=2;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
  progress[0]=1;
  for(unsigned i=1;i<RFID_OPERATION_COUNT;i++){
   if(i==RFID_OPERATION_LOAD)continue;
   snapshot.operation=i;
   assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
  }
  snapshot.operation=RFID_OPERATION_READ;
 }
 progress[4]=4;
 for(unsigned i=0;i<8;i++){
  for(unsigned j=0;j<3;j++){
   snapshot.read_activity.events[i]=(uint8_t[]){0,7,8}[j];
   assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  }
  snapshot.read_activity.events[i]=history[4+i];
 }
 for(unsigned i=1;i<RFID_OPERATION_COUNT;i++){
  snapshot.operation=i;
  assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
 }
 snapshot.operation=RFID_OPERATION_READ;
 snapshot.read_flags=0;
 for(unsigned i=0;i<2;i++){
   progress[4]=i;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
 }
 progress[4]=3;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&output[0]==3&&q.out_length==33&&!output[32]);
 assert(!brief_calls&&!memcmp(output+24,totals,8));
 q.capacity=567;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
 q.capacity=sizeof(output);progress[0]=2;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
 progress[0]=1;q.command=SPI_ID_RFID_STOP;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!stops);
 q.command=SPI_ID_RFID_POLL;snapshot.operation=RFID_OPERATION_TUNE;
 assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
 snapshot.operation=RFID_OPERATION_READ;
 progress[4]=2;progress[0]=2;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
 progress[0]=1;q.command=SPI_ID_RFID_STOP;
 assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!stops);
 q.command=SPI_ID_RFID_POLL;snapshot.operation=RFID_OPERATION_FIELD;
 assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
 snapshot.operation=RFID_OPERATION_READ;
 snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;snapshot.has_record=true;snapshot.record=(rfid_protocol_record_t){.length=5,.data={0,1,2,3,4}};
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==37&&output[0]==2);
 assert(!memcmp(output+24,snapshot.record.data,5)&&!memcmp(output+29,totals,8));
 progress[4]=3;
 progress[4]=9;
 assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
 progress[4]=3;
 const char *summary="Variant  EM4100/64";
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==38+strlen(summary)&&output[0]==3);
 assert(!memcmp(output+24,snapshot.record.data,5)&&!memcmp(output+29,totals,8));
 assert(output[37]==strlen(summary)&&!memcmp(output+38,summary,strlen(summary))&&brief_calls==1);
 progress[4]=4;
 snapshot.read_activity.event_count+=2;
 snapshot.read_activity.events[6]=4;snapshot.read_activity.events[7]=7;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==50+strlen(summary)&&output[0]==4);
 assert(output[q.out_length-12]==12&&output[q.out_length-1]==7);
 snapshot.read_activity.events[7]=4;
 assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
 snapshot.read_activity.events[7]=7;
 progress[4]=3;
 assert(brief_calls==3&&!summary_calls);
 progress[4]=5;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&output[0]==5&&q.out_length==50+strlen(summary));
 assert(output[37]==strlen(summary)&&!memcmp(output+38,summary,strlen(summary)));
 assert(output[q.out_length-12]==12&&output[q.out_length-1]==7&&summary_calls==1);
 progress[4]=7;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&output[0]==7&&q.out_length==50+strlen(summary));
 assert(output[37]==strlen(summary)&&!memcmp(output+38,summary,strlen(summary)));
 assert(output[q.out_length-12]==12&&output[q.out_length-1]==7&&display_calls==1);
 progress[4]=3;
 snapshot.operation=RFID_OPERATION_LOAD;
 assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
 uint8_t file_request[18]={1,RFID_OPERATION_LOAD,255,0,0,0,0,0,0,6,0,0,'A','.','r','f','i','d'};
 host_rf_request_t admission={.command=SPI_ID_RFID_START,.payload=file_request,
                              .length=sizeof(file_request),.out=ticket,.capacity=sizeof(ticket)};
 assert(!host_rfid_handle(&admission)&&admission.out_length==4);
 memcpy(progress,ticket,4);
 snapshot.stage=RFID_STAGE_DONE;snapshot.active=false;snapshot.has_record=true;
 snapshot.record=(rfid_protocol_record_t){.length=5,.data={0,1,2,3,4}};
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==30+strlen(summary)&&output[0]==3);
 assert(output[29]==strlen(summary)&&!memcmp(output+30,summary,strlen(summary))&&brief_calls==6);
 progress[4]=5;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&output[0]==5&&q.out_length==30+strlen(summary));
 assert(output[29]==strlen(summary)&&!memcmp(output+30,summary,strlen(summary))&&summary_calls==2);
 progress[4]=7;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&output[0]==7&&q.out_length==30+strlen(summary));
 assert(output[29]==strlen(summary)&&!memcmp(output+30,summary,strlen(summary))&&display_calls==2);
 snapshot.stage=RFID_STAGE_STOPPING;snapshot.active=true;
 assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
 snapshot.has_record=false;
 for(unsigned version=5;version<=7;version+=2){
  progress[4]=version;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==25&&!output[24]&&output[0]==version);
 }
 snapshot.stage=RFID_STAGE_DONE;snapshot.active=false;
 assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length&&brief_calls==8&&summary_calls==2&&display_calls==2);
 snapshot.has_record=true;snapshot.active=true;
 assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
 snapshot.active=false;snapshot.cleanup_error=ESP_FAIL;
 assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
 snapshot.cleanup_error=0;
 for(unsigned version=3;version<=7;version+=2){
  progress[4]=version;
  for(brief_error=1;brief_error<=3;brief_error++)
    assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
 }
 brief_error=0;progress[4]=9;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&output[0]==9&&q.out_length==33+strlen(summary));
 assert(!memcmp(output+30,summary,strlen(summary))&&display_calls>2);
 assert(!memcmp(output+q.out_length-3,"\0\0\0",3));
 snapshot.file_problem=(rfid_file_problem_t){.code=RFID_FILE_PROBLEM_PROTOCOL,.line=1};
 assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
 snapshot.stage=RFID_STAGE_FAILED;snapshot.error=ESP_ERR_NOT_SUPPORTED;
 snapshot.record=(rfid_protocol_record_t){0};snapshot.has_record=false;
 for(unsigned code=1;code<=RFID_FILE_PROBLEM_NUL;code++){
  snapshot.file_problem=(rfid_file_problem_t){.code=code,.line=512};
  snapshot.error=code<=RFID_FILE_PROBLEM_PROTOCOL?ESP_ERR_NOT_SUPPORTED:ESP_ERR_INVALID_RESPONSE;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==28&&output[0]==9&&!output[24]);
  assert(output[25]==code&&!output[26]&&output[27]==2);
  snapshot.file_problem.line=513;
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  snapshot.file_problem.line=0;
  if(code==RFID_FILE_PROBLEM_SYNTAX)assert(!host_rfid_handle(&q)&&q.out_length==28);
  else assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  snapshot.file_problem.line=1;
  snapshot.error=snapshot.error==ESP_ERR_NOT_SUPPORTED?ESP_ERR_INVALID_RESPONSE:ESP_ERR_NOT_SUPPORTED;
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
 }
 snapshot.file_problem.code=RFID_FILE_PROBLEM_EDIT_PROTOCOL;
 snapshot.error=ESP_ERR_INVALID_ARG;
 assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
 snapshot.error=ESP_ERR_NOT_SUPPORTED;
 snapshot.file_problem.code=RFID_FILE_PROBLEM_COUNT;
 assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
 snapshot.file_problem.code=RFID_FILE_PROBLEM_NONE;
 assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
 snapshot.file_problem.code=RFID_FILE_PROBLEM_LEGACY;
 progress[4]=7;
 assert(!host_rfid_handle(&q)&&output[0]==7&&q.out_length==25&&!output[24]);
 q.length=4;
 assert(!host_rfid_handle(&q)&&output[0]==1&&q.out_length==24);
 q.length=5;progress[4]=2;
 assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
 q.length=4;q.payload=ticket;
 admission.payload=bytes;admission.length=12;
 bytes[2]=RFID_PROTOCOL_EM4100;
 assert(!host_rfid_handle(&admission)&&admission.out_length==4);
 bytes[2]=RFID_PROTOCOL_AUTO;
 snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;snapshot.has_record=true;
 snapshot.record=(rfid_protocol_record_t){.length=5,.data={0,1,2,3,4}};
 snapshot.record.protocol=1;
 assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
 snapshot.record.protocol=0;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==29&&output[24]==0&&output[28]==4);
 rfid_service_snapshot_t good=snapshot;
 assert(!rfid_service_status_matches(good.ticket,good.operation,NULL,&good));
 assert(!rfid_service_status_valid(0,good.operation,0,&good));
 assert(!rfid_service_status_valid(good.ticket+1,good.operation,0,&good));
 assert(!rfid_service_status_valid(good.ticket,good.operation,0,NULL));
 assert(rfid_service_status_valid(good.ticket,good.operation,RFID_PROTOCOL_ASK,&good));
 assert(!rfid_service_status_valid(good.ticket,good.operation,RFID_PROTOCOL_PSK,&good));
 for(unsigned i=0;i<21;i++){
   snapshot=good;
   switch(i){
   case 0:snapshot.stage=RFID_STAGE_IDLE;break;
   case 1:snapshot.stage=RFID_STAGE_COUNT;break;
   case 2:snapshot.operation=RFID_OPERATION_COUNT;break;
   case 3:snapshot.operation=RFID_OPERATION_SAVE;break;
   case 4:snapshot.has_record=false;break;
   case 5:snapshot.record.protocol=RFID_PROTOCOL_COUNT;break;
   case 6:snapshot.record.length=RFID_PROTOCOL_DATA_MAX+1;break;
   case 7:snapshot.write_submitted=true;break;
   case 8:snapshot.active=true;break;
   case 9:snapshot.error=ESP_FAIL;break;
   case 10:snapshot.cleanup_error=ESP_FAIL;break;
   case 11:snapshot.stage=RFID_STAGE_FAILED;break;
   case 12:snapshot.operation=RFID_OPERATION_WRITE;break;
   case 13:snapshot.operation=RFID_OPERATION_WRITE;snapshot.write_submitted=true;snapshot.has_record=false;break;
   case 14:snapshot.operation=RFID_OPERATION_WRITE;snapshot.write_submitted=true;snapshot.stage=RFID_STAGE_CANCELLED;break;
   case 15:snapshot.operation=RFID_OPERATION_WRITE;snapshot.stage=RFID_STAGE_FAILED;snapshot.error=ESP_FAIL;break;
   case 16:snapshot.operation=RFID_OPERATION_WRITE;snapshot.active=true;snapshot.stage=RFID_STAGE_WRITING;snapshot.has_record=false;break;
   case 17:snapshot.operation=RFID_OPERATION_WRITE;snapshot.active=true;snapshot.stage=RFID_STAGE_VERIFYING;snapshot.has_record=false;break;
   case 18:snapshot.operation=RFID_OPERATION_WRITE;snapshot.active=true;snapshot.stage=RFID_STAGE_STARTING;snapshot.write_submitted=true;snapshot.has_record=false;break;
   case 19:snapshot.operation=RFID_OPERATION_LOAD;snapshot.active=true;snapshot.stage=RFID_STAGE_READING;snapshot.has_record=false;break;
   case 20:snapshot.active=true;snapshot.stage=RFID_STAGE_EMULATING;snapshot.has_record=false;break;
   }
   assert(!rfid_service_status_valid(good.ticket,snapshot.operation,RFID_PROTOCOL_AUTO,&snapshot));
   assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
 }
 uint8_t diagnostic[17]={1,RFID_OPERATION_WRITE,0,0,1,0,0,0,5};
 admission.payload=diagnostic;admission.length=sizeof(diagnostic);
 assert(!host_rfid_handle(&admission)&&admission.out_length==4);
 snapshot.has_record=true;snapshot.record=good.record;snapshot.write_submitted=true;
 snapshot.active=true;snapshot.stage=RFID_STAGE_STOPPING;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==29&&output[3]==7);
 snapshot.active=false;snapshot.stage=RFID_STAGE_FAILED;snapshot.error=ESP_ERR_INVALID_RESPONSE;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==29&&output[3]==6);
 q.command=SPI_ID_RFID_STOP;ticket[0]++;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!stops);ticket[0]--;
 snapshot.active=true;snapshot.stage=RFID_STAGE_STOPPING;assert(host_rfid_handle(&q)==SPI_STATUS_OK&&output[0]==1&&stops==1);
 host_rfid_disconnect();assert(stops==2);assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);q.length=0;q.payload=NULL;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&output[0]==0&&stops==2);
 q.command=SPI_ID_RFID_CATALOG;assert(host_rfid_handle(&q)==SPI_STATUS_OK&&output[1]==26);
 q.capacity=1;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);q.capacity=sizeof(output);
 uint8_t variant[]={2,0};
 q.payload=variant;q.length=1;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&output[0]==2&&output[1]==26&&output[12]==15);
 assert(!memcmp(output+13,"EM-Micro EM4100",15));
 q.capacity=626;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
 q.capacity=sizeof(output);q.length=2;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
 q.length=1;variant[0]=3;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
 char *labels[]={"rfid","catalog","labels"};assert(!cmd_rfid_native_run(3,labels));
 labels[2]="extra";assert(cmd_rfid_native_run(3,labels)==1);
 q.command=SPI_ID_RFID_START;q.length=12;q.payload=bytes;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK);
 snapshot.ticket++;
 q.command=SPI_ID_RFID_STOP;q.payload=NULL;q.length=0;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK && output[0]==0 && snapshot.active && stops==2);
 host_rfid_disconnect();assert(stops==2);
 char *scan[]={"rfid","scan","EM4100","25000"};assert(cmd_rfid_native_run(4,scan)==0&&submitted.operation==RFID_OPERATION_READ&&submitted.timeout_ms==25000&&submitted.client==RFID_CLIENT_CONSOLE);
 char *invalid[][7]={{"rfid","scan","EM4100","-1"},{"rfid","scan","unknown"},{"rfid","emulate","EM4100","01"},{"rfid","emulate","EM4100","00112233GG"},{"rfid","write","wrong","EM4100","0011223344","--confirm"},{"rfid","delete","x.rfid"},{"rfid","files","a.rfid","b.rfid"},{"rfid","job","extra"}};
 int counts[]={4,3,4,4,6,3,4,3};unsigned before=starts;
 for(unsigned i=0;i<sizeof(counts)/sizeof(*counts);i++)assert(cmd_rfid_native_run(counts[i],invalid[i])==1);
 assert(starts==before);
 char *write[]={"rfid","write","em4305","EM4100","0011223344","--confirm"};assert(cmd_rfid_native_run(6,write)==0&&submitted.target==RFID_PROGRAM_EM4305&&submitted.record.data[4]==0x44);
  char *raw_read[]={"rfid","raw_read","ask","Tag.ask.raw","5000"};
  assert(cmd_rfid_native_run(5,raw_read)==0&&submitted.operation==RFID_OPERATION_RAW_CAPTURE&&
         submitted.protocol==RFID_PROTOCOL_ASK&&submitted.is_archive&&submitted.timeout_ms==5000&&
         !strcmp(submitted.name,"Tag.ask.raw"));
 char *raw_capture[]={"rfid","raw_capture","psk","Tag.psk.raw","5000"};
 assert(cmd_rfid_native_run(5,raw_capture)==0&&submitted.operation==RFID_OPERATION_RAW_CAPTURE&&
        submitted.protocol==RFID_PROTOCOL_PSK&&submitted.is_archive&&submitted.timeout_ms==5000&&
        !strcmp(submitted.name,"Tag.psk.raw"));
  char *raw_emulate[]={"rfid","raw_emulate","Tag.psk.raw","6000"};
  assert(cmd_rfid_native_run(4,raw_emulate)==0&&submitted.operation==RFID_OPERATION_RAW_EMULATE&&
         submitted.is_archive&&submitted.timeout_ms==6000&&!strcmp(submitted.name,"Tag.psk.raw"));
  char *memory_read[]={"rfid","em4305_read","4","DEADBEEF"};
  assert(cmd_rfid_native_run(4,memory_read)==0&&submitted.operation==RFID_OPERATION_EM4305_READ&&
         submitted.memory_address==4&&submitted.password==0xDEADBEEFU&&submitted.has_password);
  char *memory_write[]={"rfid","em4305_write","5","12345678","CAFEBABE","--confirm"};
  assert(cmd_rfid_native_run(6,memory_write)==0&&submitted.operation==RFID_OPERATION_EM4305_WRITE&&
         submitted.memory_address==5&&submitted.password==0xCAFEBABEU&&submitted.memory_data==0x12345678U);
  raw_read[3]="Tag.psk.raw";assert(cmd_rfid_native_run(5,raw_read)==1);
  memory_read[2]="16";assert(cmd_rfid_native_run(4,memory_read)==1);
  assert(cmd_rfid_native_run(6,write)==0&&submitted.record.length==5);
 char *stop[]={"rfid","stop"};assert(cmd_rfid_native_run(2,stop)==0);
 char *job[]={"rfid","job"};assert(cmd_rfid_native_run(2,job)==0);
 snapshot.active=false;snapshot.write_submitted=true;snapshot.stage=RFID_STAGE_FAILED;snapshot.error=ESP_FAIL;
 assert(cmd_rfid_native_run(2,job)==1);
 snapshot.error=ESP_ERR_TIMEOUT;assert(cmd_rfid_native_run(2,job)==1);
 snapshot.error=ESP_OK;snapshot.stage=RFID_STAGE_CANCELLED;assert(cmd_rfid_native_run(2,job)==1);
 snapshot.active=true;snapshot.stage=RFID_STAGE_STOPPING;assert(cmd_rfid_native_run(2,job)==0);
 snapshot.active=false;snapshot.stage=RFID_STAGE_FAILED;snapshot.write_submitted=false;
 snapshot.error=ESP_ERR_NOT_SUPPORTED;assert(cmd_rfid_native_run(2,job)==1);
 snapshot.stage=RFID_STAGE_DONE;snapshot.error=ESP_OK;assert(cmd_rfid_native_run(2,job)==1);
 snapshot.write_submitted=true;assert(cmd_rfid_native_run(2,job)==1);
 snapshot.has_record=true;snapshot.record=submitted.record;snapshot.record.length=RFID_PROTOCOL_DATA_MAX+1;
 assert(cmd_rfid_native_run(2,job)==1);
 snapshot.stage=RFID_STAGE_FAILED;snapshot.error=ESP_ERR_INVALID_RESPONSE;
 snapshot.record=submitted.record;snapshot.record.data[0]=0xFE;
 assert(cmd_rfid_native_run(2,job)==1);
 snapshot.error=ESP_OK;snapshot.stage=RFID_STAGE_DONE;snapshot.has_record=true;snapshot.record=submitted.record;
 assert(cmd_rfid_native_run(2,job)==0);
 snapshot.ticket++;assert(cmd_rfid_native_run(2,stop)==1);
 char *save[]={"rfid","save","test.rfid","EM4100","0011223344"};assert(cmd_rfid_native_run(5,save)==0&&submitted.operation==RFID_OPERATION_SAVE&&!strcmp(submitted.name,"test.rfid"));
 start_error=ESP_ERR_NOT_SUPPORTED;
 save[2]="日本.rfid";
 assert(cmd_rfid_native_run(5,save)==1&&warnings);
 start_error=0;
 char *legacy[]={"rfid","field"};assert(cmd_rfid_native_run(2,legacy)==-1);
 char *rename_args[]={"rfid","rename","old.rfid","new.rfid"};
 assert(!cmd_rfid_native_run(4,rename_args)&&submitted.operation==RFID_OPERATION_RENAME);
 assert(!strcmp(submitted.name,"old.rfid")&&!strcmp(submitted.destination,"new.rfid"));
 snapshot.active=false;snapshot.stage=RFID_STAGE_FAILED;snapshot.error=ESP_ERR_INVALID_RESPONSE;
 assert(cmd_rfid_native_run(2,job)==1);snapshot.ticket++;assert(cmd_rfid_native_run(2,job)==1);
 assert(!cmd_rfid_native_run(4,rename_args));
 for(unsigned i=0;i<2;i++){
  if(i){save[2]="test.rfid";assert(!cmd_rfid_native_run(5,save));}
  snapshot.stage=RFID_STAGE_STOPPING;snapshot.error=ESP_ERR_NOT_ALLOWED;
  assert(cmd_rfid_native_run(2,job)==1);
  snapshot.stage=RFID_STAGE_FAILED;snapshot.active=false;
  assert(cmd_rfid_native_run(2,job)==1);
  snapshot.error=ESP_ERR_INVALID_STATE;assert(cmd_rfid_native_run(2,job)==1);
  snapshot.error=ESP_FAIL;assert(cmd_rfid_native_run(2,job)==1);
 }
 char *edit_args[]={"rfid","edit","new.rfid","EM4100","0011223344","--confirm"};
 assert(cmd_rfid_native_run(5,edit_args)==1);
 assert(!cmd_rfid_native_run(6,edit_args)&&submitted.operation==RFID_OPERATION_EDIT);
 snapshot.stage=RFID_STAGE_FAILED;snapshot.active=false;snapshot.error=ESP_ERR_INVALID_ARG;
 assert(cmd_rfid_native_run(2,job)==1);
 snapshot.file_problem=(rfid_file_problem_t){.code=RFID_FILE_PROBLEM_EDIT_PROTOCOL,.line=3};
 assert(cmd_rfid_native_run(2,job)==1);
 char *detail[]={"rfid","info","EM4100","0011223344"};
 assert(!cmd_rfid_native_run(4,detail)&&submitted.operation==RFID_OPERATION_INFO);
 snapshot.stage=RFID_STAGE_DONE;snapshot.active=false;strcpy(snapshot.report,"Protocol  EM4100");
 assert(!cmd_rfid_native_run(2,job));
 detail[1]="layout";
 assert(cmd_rfid_native_run(4,detail)==1);
 assert(!cmd_rfid_native_run(3,detail)&&submitted.operation==RFID_OPERATION_LAYOUT&&!submitted.record.length);
 snapshot.stage=RFID_STAGE_DONE;snapshot.active=false;strcpy(snapshot.report,"Layout test");
 assert(!cmd_rfid_native_run(2,job));
 const char *bad_reports[]={"","BadReport\t","BadReport\r","BadReport\x1b[0m","BadReport\x7f",
                            "BadReport\xc0\xaf","BadReport\xed\xa0\x80","BadReport\xf4\x90\x80\x80",
                            "BadReport\xc2","BadReport\xe2\x82","BadReport\xf0\x90\x80"};
 for(unsigned i=0;i<sizeof(bad_reports)/sizeof(*bad_reports);i++){
  strcpy(snapshot.report,bad_reports[i]);
  assert(cmd_rfid_native_run(2,job)==1);
 }
 memset(snapshot.report,'R',sizeof(snapshot.report));
 assert(cmd_rfid_native_run(2,job)==1);
 snapshot.report[sizeof(snapshot.report)-1]=0;
 assert(!cmd_rfid_native_run(2,job));
 strcpy(snapshot.report,"Curaçao / 🇨🇼\nTemperature > 10 °C");
 assert(!cmd_rfid_native_run(2,job));
 snapshot.stage=RFID_STAGE_FAILED;snapshot.error=ESP_ERR_INVALID_RESPONSE;
 assert(cmd_rfid_native_run(2,job)==1);
 char *cfg[]={"rfid","config","bad","extra"};
 assert(cmd_rfid_native_run(2,cfg)==1&&cmd_rfid_native_run(3,cfg)==1);
 cfg[2]="t5577";start_error=ESP_ERR_NOT_SUPPORTED;
 assert(cmd_rfid_native_run(3,cfg)==1);
 start_error=0;cfg[2]="em4305";
 assert(cmd_rfid_native_run(4,cfg)==1);
 assert(!cmd_rfid_native_run(3,cfg)&&submitted.operation==RFID_OPERATION_CONFIG);
 assert(!submitted.timeout_ms&&submitted.target==RFID_PROGRAM_EM4305&&submitted.protocol==RFID_PROTOCOL_AUTO);
 assert(!submitted.record.length&&!submitted.name[0]&&!submitted.destination[0]);
 snapshot.stage=RFID_STAGE_FAILED;snapshot.active=false;snapshot.error=ESP_FAIL;
 assert(cmd_rfid_native_run(2,job)==1);
 char *signal[]={"rfid","signal","auto","test.txt"};
 assert(cmd_rfid_native_run(4,signal)==1);
 for(unsigned mode=RFID_PROTOCOL_ASK;mode<=RFID_PROTOCOL_PSK;mode++){
   scan[2]=signal[2]=mode==RFID_PROTOCOL_ASK?"ask":"psk";
   assert(!cmd_rfid_native_run(3,scan)&&submitted.protocol==mode);
   assert(!cmd_rfid_native_run(4,signal)&&submitted.protocol==mode&&submitted.operation==RFID_OPERATION_SIGNAL);
   assert(!strcmp(submitted.name,"test.txt")&&submitted.timeout_ms==RFID_SIGNAL_DEFAULT_MS);
   snapshot.active=false;snapshot.stage=RFID_STAGE_FAILED;
   int errors[]={RFID_FILE_ERR_REPORT_IN_USE,LF_RFID_ERR_OUTPUT_HIGH,ESP_ERR_INVALID_STATE,ESP_FAIL};
   for(unsigned i=0;i<sizeof(errors)/sizeof(*errors);i++){
     snapshot.error=errors[i];assert(cmd_rfid_native_run(2,job)==1);
   }
   snapshot.error=0;snapshot.stage=RFID_STAGE_DONE;strcpy(snapshot.report,"Signal totals");
   assert(!cmd_rfid_native_run(2,job));
   snapshot.ticket++;
   assert(cmd_rfid_native_run(2,job)==1);
 }
 q.command=SPI_ID_RFID_START;q.payload=bytes;bytes[1]=RFID_OPERATION_RENAME;
 bytes[8]=63;bytes[9]=8;q.length=12+63+8;
 memset(bytes+12,'a',58);memcpy(bytes+70,".rfidold.rfid",13);
 assert(host_rfid_handle(&q)==SPI_STATUS_OK && strlen(submitted.destination)==63);
 assert(!strcmp(submitted.name,"old.rfid")&&!submitted.record.length);
 bytes[16]=0;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
 bytes[8]=64;q.length++;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
 bytes[1]=RFID_OPERATION_EDIT;bytes[2]=0;bytes[8]=5;bytes[9]=8;q.length=25;
 memcpy(bytes+17,"old.rfid",8);
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&submitted.record.length==5);
 memcpy(progress,output,4);progress[4]=9;
 host_rf_request_t edit_status={.command=SPI_ID_RFID_POLL,.payload=progress,.length=5,
                                 .out=output,.capacity=sizeof(output)};
 assert(!host_rfid_handle(&edit_status)&&edit_status.out_length==27&&output[0]==9);
 assert(!memcmp(output+24,"\0\0\0",3));
 snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;
 assert(!host_rfid_handle(&edit_status)&&edit_status.out_length==27&&!output[24]);
 snapshot.stage=RFID_STAGE_FAILED;snapshot.error=ESP_ERR_INVALID_RESPONSE;
 snapshot.file_problem=(rfid_file_problem_t){.code=RFID_FILE_PROBLEM_NUL,.line=257};
 assert(!host_rfid_handle(&edit_status)&&edit_status.out_length==27);
 assert(output[24]==RFID_FILE_PROBLEM_NUL&&output[25]==1&&output[26]==1);
 snapshot.error=ESP_ERR_INVALID_ARG;
 assert(!rfid_service_can_inspect_file(&snapshot));
 assert(host_rfid_handle(&edit_status)==SPI_STATUS_ERROR&&!edit_status.out_length);
 snapshot.file_problem.code=RFID_FILE_PROBLEM_EDIT_PROTOCOL;
 assert(rfid_service_can_inspect_file(&snapshot));
 assert(!host_rfid_handle(&edit_status)&&edit_status.out_length==27&&output[24]==8);
 snapshot.file_problem.line=0;
 assert(!rfid_service_can_inspect_file(&snapshot));
 assert(host_rfid_handle(&edit_status)==SPI_STATUS_ERROR&&!edit_status.out_length);
 snapshot.file_problem.line=257;
 edit_status.length=4;
 assert(!host_rfid_handle(&edit_status)&&edit_status.out_length==24&&output[0]==1);
 bytes[1]=RFID_OPERATION_CONFIG;bytes[2]=RFID_PROTOCOL_AUTO;bytes[3]=RFID_PROGRAM_EM4305;
 q.length=12;bytes[8]=bytes[9]=0;bytes[4]=1;
 assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
 memset(bytes+4,0,4);
 bytes[2]=0;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
 bytes[2]=RFID_PROTOCOL_AUTO;q.length=13;bytes[8]=1;
 assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
 bytes[8]=0;bytes[9]=1;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
 bytes[1]=RFID_OPERATION_LAYOUT;bytes[2]=RFID_PROTOCOL_EM4100;bytes[3]=0;
 bytes[8]=bytes[9]=0;q.length=12;
 for(size_t i=2;i<=9;i++){
   bytes[i]=i==2?RFID_PROTOCOL_AUTO:1;
   if(i>=8)q.length=13;
   assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
   bytes[i]=0;q.length=12;
 }
 for(unsigned op=RFID_OPERATION_INFO;op<=RFID_OPERATION_CONFIG;op++){
   bool record=op==RFID_OPERATION_INFO;
   bytes[1]=op;bytes[2]=(record||op==RFID_OPERATION_LAYOUT)?0:op==RFID_OPERATION_SIGNAL?RFID_PROTOCOL_PSK:RFID_PROTOCOL_AUTO;
   bytes[3]=op==RFID_OPERATION_CONFIG?1:0;
   bytes[8]=record?5:0;bytes[9]=0;
   q.command=SPI_ID_RFID_START;q.payload=bytes;q.length=12+bytes[8];
   assert(host_rfid_handle(&q)==SPI_STATUS_OK);
   q.command=SPI_ID_RFID_POLL;q.payload=ticket;ticket[0]=snapshot.ticket;q.length=4;
   memset(snapshot.report,'X',300);snapshot.report[300]=0;
   assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==26&&!output[24]&&!output[25]);
   snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;
   assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==326&&!output[22]&&!output[23]);
   assert(output[24]==44&&output[25]==1&&!memcmp(output+26,snapshot.report,300));
   memset(output,0xCC,sizeof(output));
   snapshot.has_record=true;snapshot.record.length=5;
   assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length&&output[24]==0xCC);
   snapshot.has_record=false;snapshot.record.length=0;snapshot.write_submitted=true;
   assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length&&output[24]==0xCC);
   snapshot.write_submitted=false;
   snapshot.report[0]=0;
   assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
   memset(snapshot.report,'X',sizeof(snapshot.report));
   assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
   memset(output,0xCC,sizeof(output));
   for(unsigned i=0;i<sizeof(bad_reports)/sizeof(*bad_reports);i++){
    strcpy(snapshot.report,bad_reports[i]);
    assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length&&output[0]==0xCC);
   }
   snapshot.stage=RFID_STAGE_STOPPING;snapshot.active=true;
   assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==26&&!output[24]&&!output[25]);
 }
 q.command=SPI_ID_RFID_START;q.payload=bytes;q.length=12;
 bytes[1]=RFID_OPERATION_LIST;bytes[2]=RFID_PROTOCOL_AUTO;bytes[8]=bytes[9]=0;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK);
 q.command=SPI_ID_RFID_POLL;q.payload=ticket;q.length=4;ticket[0]=snapshot.ticket;
 snapshot.stage=RFID_STAGE_STOPPING;snapshot.files.count=2;
 strcpy(snapshot.files.names[0],"A.rfid");strcpy(snapshot.files.names[1],"B.rfid");
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==24&&!output[22]&&!output[23]);
 snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==38&&output[22]==2);
 rfid_file_page_t bad_pages[16];
 for(unsigned i=0;i<16;i++)bad_pages[i]=snapshot.files;
 strcpy(bad_pages[0].names[1],"A.rfid");
 strcpy(bad_pages[1].names[1],"0.rfid");
 bad_pages[2].count=0;bad_pages[2].has_more=true;
 bad_pages[3].count=RFID_FILE_PAGE_SIZE+1;
 bad_pages[4].names[1][0]=0;
 memset(bad_pages[5].names[1],'X',RFID_FILE_NAME_SIZE);
 strcpy(bad_pages[6].names[1],"BadPage.txt");
 strcpy(bad_pages[7].names[1],"BadPage\x1b.rfid");
 strcpy(bad_pages[8].names[1],"BadPage\xff.rfid");
 strcpy(bad_pages[9].names[1],"BadPage/Folder.rfid");
 strcpy(bad_pages[10].names[1],"BadPage.");
 strcpy(bad_pages[11].names[1],"BadPage/Sub");
 strcpy(bad_pages[12].names[1],"BadPage ");
 for(unsigned i=10;i<15;i++)bad_pages[i].is_folder[1]=true;
 strcpy(bad_pages[13].names[1],"BadPage");
 strcpy(bad_pages[14].names[1],"assets");
 strcpy(bad_pages[15].names[1],"BadPage.RfId");
 for(unsigned i=0;i<16;i++){
  snapshot.files=bad_pages[i];memset(output,0xCC,sizeof(output));
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length&&output[0]==0xCC);
 }
 snapshot.files=(rfid_file_page_t){0};
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==24&&!output[22]&&!output[23]);
 char *files[]={"rfid","files"};
 assert(!cmd_rfid_native_run(2,files));
 snapshot.stage=RFID_STAGE_DONE;snapshot.active=false;
 for(unsigned i=0;i<16;i++){
  snapshot.files=bad_pages[i];
  assert(cmd_rfid_native_run(2,job)==1);
 }
 snapshot.files=(rfid_file_page_t){0};
 assert(!cmd_rfid_native_run(2,job));
 snapshot.stage=RFID_STAGE_STOPPING;snapshot.active=true;snapshot.files.count=1;
 strcpy(snapshot.files.names[0],"OnlyAfterCleanup.rfid");
 assert(!cmd_rfid_native_run(2,job));
 snapshot.active=false;snapshot.stage=RFID_STAGE_FAILED;
 snapshot.error=ESP_ERR_INVALID_STATE;
 assert(cmd_rfid_native_run(2,job)==1);
 snapshot.error=ESP_ERR_INVALID_SIZE;
 assert(cmd_rfid_native_run(2,job)==1);
 snapshot.error=ESP_ERR_NO_MEM;
 assert(cmd_rfid_native_run(2,job)==1);
 snapshot.error=ESP_OK;snapshot.stage=RFID_STAGE_DONE;
 assert(!cmd_rfid_native_run(2,job));
 host_rfid_disconnect();
 for(unsigned op=RFID_OPERATION_FIELD;op<=RFID_OPERATION_TUNE;op++){
  bool tuning=op==RFID_OPERATION_TUNE;
  uint8_t data[20]={1,op,255,0,0xC8,0,0,0,tuning?6:0,0,0,0,0x48,0xE8,1,0,0xF4,1};
  q.command=SPI_ID_RFID_START;q.payload=data;q.length=12+data[8];
  for(unsigned i=2;i<=9;i++){
   if(i>4&&i<8)continue;
   uint8_t old=data[i];data[i]=i==2?0:1;q.length=12+data[8]+data[9];
   assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
   data[i]=old;
  }
  q.length=12+data[8];
  if(tuning){data[4]=0xc0;data[5]=0xd4;data[6]=1;}
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==4);
  assert(submitted.drive.frequency_hz==(tuning?125000:0)&&submitted.drive.duty_permille==(tuning?500:0));
  assert(!submitted.record.length&&!submitted.name[0]&&submitted.timeout_ms==(tuning?120000:200));
  uint8_t adjust[11]={output[0],0,0,0,0x08,0xE2,1,0,0xC8,1};
  q.command=SPI_ID_RFID_ADJUST;q.payload=adjust;
  for(unsigned i=0;i<12;i++){
   if(i==10)continue;
   q.length=i;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
  }
  q.length=10;q.capacity=3;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
  q.capacity=sizeof(output);adjust[0]++;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);adjust[0]--;
  assert(host_rfid_handle(&q)==SPI_STATUS_BUSY);
  snapshot.stage=RFID_STAGE_READING;
  assert(host_rfid_handle(&q)==(tuning?SPI_STATUS_OK:SPI_STATUS_BUSY));
  if(tuning){
    assert(q.out_length==4&&output[0]==snapshot.ticket&&adjustments==1);
    assert(adjusted.frequency_hz==123400&&adjusted.duty_permille==456);
    adjust[9]=255;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
    adjust[9]=1;
  }
  q.command=SPI_ID_RFID_POLL;q.length=4;
  memset(output,0xCC,sizeof(output));
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==46);
  for(unsigned i=20;i<46;i++)assert(!output[i]);
  snapshot.field.data_edges=1;
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  snapshot.field.data_edges=0;
  snapshot.stage=RFID_STAGE_DONE;snapshot.active=false;strcpy(snapshot.report,"Empty");
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  snapshot.stage=RFID_STAGE_READING;snapshot.active=true;snapshot.report[0]=0;
  q.payload=progress;q.length=5;progress[0]=adjust[0];
  progress[4]=6;
  if(tuning){
   snapshot.adjustment_window=2;
   assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==52&&output[0]==6);
   for(unsigned i=20;i<52;i++)assert(output[i]==(i==42?2:0));
   for(unsigned n=0;n<3;n++){
    const uint16_t bad[]={1,3,65535};
    snapshot.adjustment_window=bad[n];
    assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
   }
   snapshot.adjustment_window=2;
   snapshot.stage=RFID_STAGE_STARTING;
   assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
   snapshot.stage=RFID_STAGE_READING;
  }else assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
  progress[4]=2;
  if(tuning){
   assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==52&&output[0]==2);
   for(unsigned i=20;i<52;i++)assert(!output[i]);
  }else assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
  snapshot.stage=RFID_STAGE_FAILED;snapshot.error=LF_RFID_ERR_OUTPUT_HIGH;snapshot.active=false;
  q.payload=tuning?progress:adjust;q.length=tuning?5:4;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==(tuning?52:46));
  assert(output[0]==(tuning?2:1)&&output[1]==RFID_STAGE_FAILED&&output[2]==op&&!output[3]);
  for(unsigned i=0;i<4;i++)assert(output[8+i]==(uint8_t)(LF_RFID_ERR_OUTPUT_HIGH>>(8*i)));
  for(unsigned i=20;i<q.out_length;i++)assert(!output[i]);
  snapshot.stage=RFID_STAGE_READING;snapshot.error=ESP_OK;snapshot.active=true;
  q.payload=adjust;q.length=4;
  snapshot.field=(rfid_service_field_t){.drive=submitted.drive,.windows=1,.measured_hz=125010,
                                        .data_edges=301,.has_carrier=true,.timer=submitted.drive};
  const rfid_service_field_t original=snapshot.field;
  for(unsigned bad=0;bad<11;bad++){
   snapshot.field=original;
   switch(bad){
   case 0:snapshot.field.has_carrier=false;break;
   case 1:snapshot.field.measured_hz=tuning?140001:200001;break;
   case 2:snapshot.field.windows=1201;break;
   case 3:snapshot.field.drive.frequency_hz=140001;break;
   case 4:snapshot.field.drive.duty_permille=99;break;
   case 5:snapshot.field.timer.frequency_hz=UINT32_MAX;break;
   case 6:snapshot.field.timer.frequency_hz=124874;break;
   case 7:snapshot.field.timer.frequency_hz=125126;break;
   case 8:snapshot.field.timer.duty_permille=501;break;
   case 9:snapshot.pulses=1;break;
   default:snapshot.stage=RFID_STAGE_STARTING;break;
   }
   assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
   snapshot.pulses=0;snapshot.stage=RFID_STAGE_READING;
  }
  snapshot.field=original;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==46);
  assert(output[24]==(tuning?0x48:0)&&output[28]==0x52&&output[32]==45&&output[33]==1);
  assert(output[36]==(tuning?0xF4:0)&&output[38]==1&&output[40]==1);
  snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;strcpy(snapshot.report,"Done");
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==50&&output[44]==4&&!memcmp(output+46,"Done",4));
  if(tuning){
   q.payload=progress;q.length=5;
   for(uint32_t hz=124875;hz<=125125;hz+=250){
    snapshot.field.timer.frequency_hz=hz;
    assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==56);
   }
   snapshot.field=original;
   snapshot.field.timer.duty_permille=499;
   for(unsigned v=2;v<=6;v+=4){
    progress[4]=v;
    assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
   }
   snapshot.field=original;progress[4]=2;
   assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==56&&output[0]==2);
   const uint8_t timer[]={0x48,0xE8,1,0,0xF4,1};
   assert(!memcmp(output+44,timer,6)&&output[50]==4&&!output[51]&&!memcmp(output+52,"Done",4));
   assert(!output[41]&&!output[42]&&!output[43]);
   progress[4]=6;
   snapshot.field.windows=1199;snapshot.adjustment_window=1200;
   assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==56&&output[0]==6);
   assert(!output[41]&&output[42]==0xB0&&output[43]==4&&!memcmp(output+44,timer,6));
   assert(output[50]==4&&!memcmp(output+52,"Done",4));
   snapshot.field.windows=1200;snapshot.adjustment_window=1201;
   assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
   snapshot.field.windows=1;snapshot.adjustment_window=2;progress[4]=2;
   q.payload=adjust;q.length=4;
   assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==50&&output[0]==1&&output[44]==4);
  }
  q.command=SPI_ID_RFID_ADJUST;q.length=10;assert(host_rfid_handle(&q)==SPI_STATUS_BUSY);
  // A bad measurement cannot block stopping a live ticket and confirming release.
  q.command=SPI_ID_RFID_START;q.length=12+data[8];q.payload=data;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==4);
  memcpy(adjust,output,4);
  q.command=SPI_ID_RFID_POLL;q.length=4;q.payload=adjust;
  snapshot.stage=RFID_STAGE_READING;snapshot.field.data_edges=1;
  assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
  unsigned prior=stops;
  q.command=SPI_ID_RFID_STOP;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==1&&output[0]==1&&stops==prior+1);
  snapshot.stage=RFID_STAGE_CANCELLED;snapshot.active=false;
  assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==1&&!output[0]&&stops==prior+2);
  host_rfid_disconnect();assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
 }
 char *detect[]={"rfid","detect","300","extra"};
 assert(!cmd_rfid_native_run(2,detect)&&submitted.operation==RFID_OPERATION_FIELD&&submitted.timeout_ms==5000);
 snapshot.stage=RFID_STAGE_FAILED;snapshot.error=LF_RFID_ERR_OUTPUT_HIGH;snapshot.active=false;
 assert(cmd_rfid_native_run(2,job)==1);
 assert(!cmd_rfid_native_run(3,detect)&&submitted.timeout_ms==300);
 assert(cmd_rfid_native_run(4,detect)==1);
 char *tune[]={"rfid","tune","123400","456","200","extra"};
 char *adjust_command[]={"rfid","adjust","140000","900","extra"};
 assert(cmd_rfid_native_run(4,adjust_command)==1);
 assert(!cmd_rfid_native_run(4,tune)&&submitted.timeout_ms==15000&&submitted.drive.frequency_hz==123400);
 snapshot.stage=RFID_STAGE_FAILED;snapshot.error=LF_RFID_ERR_OUTPUT_HIGH;snapshot.active=false;
 assert(cmd_rfid_native_run(2,job)==1);
 assert(!cmd_rfid_native_run(5,tune)&&submitted.timeout_ms==200&&submitted.drive.duty_permille==456);
 assert(cmd_rfid_native_run(3,tune)==1&&cmd_rfid_native_run(6,tune)==1);
 assert(cmd_rfid_native_run(5,adjust_command)==1);
 snapshot.stage=RFID_STAGE_READING;assert(!cmd_rfid_native_run(2,job));
 snapshot.field=(rfid_service_field_t){.windows=1,.drive=submitted.drive,.timer={123457,456},.measured_hz=123390,
                                      .has_carrier=true,.data_edges=7};
 assert(cmd_rfid_native_run(2,job)==1);
 unsigned stopped_invalid=stops;
 assert(cmd_rfid_native_interrupt()&&stops==stopped_invalid+1);
 snapshot.stage=RFID_STAGE_CANCELLED;snapshot.active=false;
 assert(!cmd_rfid_native_run(5,tune));
 snapshot.stage=RFID_STAGE_READING;
 snapshot.field=(rfid_service_field_t){.windows=1,.drive=submitted.drive,.timer={123457,457},
                                       .measured_hz=123390,.has_carrier=true,.data_edges=7};
 assert(!cmd_rfid_native_run(2,job));
 assert(!cmd_rfid_native_run(4,adjust_command)&&adjusted.frequency_hz==140000&&adjusted.duty_permille==900);
 assert(adjustments==2);
 snapshot.adjustment_window=2;
 assert(!cmd_rfid_native_run(2,job));
 snapshot.field.windows=2;snapshot.field.drive=adjusted;
 snapshot.field.timer=(rfid_service_drive_t){140105,898};
 assert(!cmd_rfid_native_run(2,job));
 snapshot.stage=RFID_STAGE_CANCELLED;snapshot.active=false;
 assert(!cmd_rfid_native_run(5,tune));
 snapshot.stage=RFID_STAGE_READING;
 snapshot.field=(rfid_service_field_t){.windows=1,.drive=submitted.drive,.timer={123457,457}};
 assert(!cmd_rfid_native_run(4,adjust_command));
 snapshot.adjustment_window=2;
 snapshot.stage=RFID_STAGE_CANCELLED;snapshot.active=false;
 assert(!cmd_rfid_native_run(2,job));
 const char *invalid_timing[]={"0","99","101","120100","100ms","+100","100 ","","42949672960000000000"};
 for(unsigned i=0;i<sizeof(invalid_timing)/sizeof(*invalid_timing);i++){
  detect[2]=tune[4]=(char *)invalid_timing[i];
  assert(cmd_rfid_native_run(3,detect)==1&&cmd_rfid_native_run(5,tune)==1);
 }
 tune[3]="901";assert(cmd_rfid_native_run(4,tune)==1);
 tune[3]="99";assert(cmd_rfid_native_run(4,tune)==1);
 tune[3]="100";tune[2]="62499";assert(cmd_rfid_native_run(4,tune)==1);
 tune[2]="140001";assert(cmd_rfid_native_run(4,tune)==1);
 scan[2]="auto";
 assert(!cmd_rfid_native_run(3,scan));
 snapshot.stage=RFID_STAGE_READING;
 assert(!cmd_rfid_native_run(2,job));
 snapshot.read_flags=RFID_READ_PSK|RFID_READ_AUTO|RFID_READ_CANDIDATE;
 snapshot.read_activity=(rfid_service_read_activity_t){.ask_starts=1,.psk_starts=1,.last_mode=RFID_READ_PSK,
                                                       .signal_starts=3,.candidate_starts=1,
                                                       .event_count=9,.events={3,4,3,4,2,3,4,5}};
 assert(!cmd_rfid_native_run(2,job));
 snapshot.stage=RFID_STAGE_CANCELLED;snapshot.active=false;snapshot.read_flags=0;
 snapshot.read_activity.event_count=10;
 memmove(snapshot.read_activity.events,snapshot.read_activity.events+1,7);
 snapshot.read_activity.events[7]=6;
 scan[2]="EM4100";start_error=ESP_ERR_INVALID_STATE;
 assert(cmd_rfid_native_run(4,scan)==1);
 start_error=0;
 assert(!cmd_rfid_native_run(2,job));
 assert(!cmd_rfid_native_run(4,scan)&&!cmd_rfid_native_run(2,job));
 snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;snapshot.has_record=true;
 snapshot.record=(rfid_protocol_record_t){.length=5};
 unsigned before_brief=brief_calls,before_display=display_calls;
 assert(!cmd_rfid_native_run(2,job)&&brief_calls==before_brief+1&&display_calls==before_display+1);
 snapshot.record.protocol=1;
 assert(cmd_rfid_native_run(2,job)==1&&brief_calls==before_brief+1);
 snapshot.operation=RFID_OPERATION_LOAD;snapshot.record.protocol=0;
 assert(cmd_rfid_native_run(2,job)==1&&brief_calls==before_brief+1);
 char *load_args[]={"rfid","load","A.rfid"};
 assert(!cmd_rfid_native_run(3,load_args));
 snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;snapshot.has_record=true;
 snapshot.record=(rfid_protocol_record_t){.length=5};
 assert(!cmd_rfid_native_run(2,job)&&brief_calls==before_brief+2);
 brief_error=1;assert(cmd_rfid_native_run(2,job)==1);brief_error=0;
 fail_record_details=true;assert(cmd_rfid_native_run(2,job)==1);fail_record_details=false;
 char *review[]={"rfid","folder","Café","load","Office.rfid"};
 assert(!cmd_rfid_native_run(5,review)&&!cmd_rfid_native_run(2,job));
 snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;snapshot.has_record=true;
 snapshot.record=(rfid_protocol_record_t){.length=5};
 assert(!cmd_rfid_native_run(2,job));
 review[4]="Rejected.rfid";start_error=ESP_ERR_INVALID_STATE;
 assert(cmd_rfid_native_run(5,review)==1);
 start_error=ESP_ERR_NO_MEM;
 assert(cmd_rfid_native_run(5,review)==1);start_error=0;
 assert(!cmd_rfid_native_run(2,job));
 uint8_t suggest[]={1,0,0};q.command=SPI_ID_RFID_SUGGEST;q.payload=suggest;q.length=2;
 unsigned baseline=starts;idle=false;
 {
  unsigned before_adjust=adjustments, before_stop=stops;
  uint8_t timer[25]={1,0,0x48,0xe8,1,0,0xf4,1};
  const uint8_t expected[]={1,0,0x48,0xe8,1,0,0xf4,1, 0x48,0xe8,1,0,0xf4,1,
                            0x48,0xe8,1,0,0xf4,1, 0x80,2,0x80,0};
  host_rf_request_t query={.command=SPI_ID_RFID_TIMER,.payload=timer,.length=8,
                           .out=timer,.capacity=24};
  assert(!host_rfid_handle(&query)&&query.out_length==24&&!memcmp(timer,expected,24));
  timer[1]=1;timer[2]=0x80;timer[3]=2;timer[4]=0;timer[6]=0x80;timer[7]=0;
  for(size_t n=0;n<=24;n++){
   query.length=n;
   assert(host_rfid_handle(&query)==(n==8?SPI_STATUS_OK:SPI_STATUS_INVALID_ARG));
   assert(query.out_length==(n==8?24:0));
  }
  query.length=8;
  for(size_t n=0;n<24;n++){
   query.capacity=n;
   assert(host_rfid_handle(&query)==SPI_STATUS_INVALID_ARG&&!query.out_length);
  }
  query.capacity=24;
  assert(!host_rfid_handle(&query)&&query.out_length==24&&!memcmp(timer+8,expected+8,16));
  for(size_t i=0;i<8;i++){
   uint8_t saved=timer[i];timer[i]=0xff;
   if(i==2)timer[i]=0;
   assert(host_rfid_handle(&query)==SPI_STATUS_INVALID_ARG&&!query.out_length);
   timer[i]=saved;
  }
  char *clock_input[]={"rfid","timer","125000","500","extra"};
  char *ticks_input[]={"rfid","timer","ticks","571","230","extra"};
  for(int n=2;n<=5;n++)assert(cmd_rfid_native_run(n,clock_input)==(n!=4));
  for(int n=2;n<=6;n++)assert(cmd_rfid_native_run(n,ticks_input)==(n!=5));
  clock_input[2]="-1";assert(cmd_rfid_native_run(4,clock_input)==1);
  clock_input[2]="4295092296";assert(cmd_rfid_native_run(4,clock_input)==1);
  ticks_input[4]="65664";assert(cmd_rfid_native_run(5,ticks_input)==1);
  ticks_input[4]="25";assert(cmd_rfid_native_run(5,ticks_input)==1);
  assert(starts==baseline&&adjustments==before_adjust&&stops==before_stop);
 }
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==22&&!memcmp(output+2,"EM4100_A5B607D8.rfid",20));
 assert(output[0]==1&&!output[1]&&starts==baseline);
 q.capacity=21;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);q.capacity=sizeof(output);
 q.length=1;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
 q.length=3;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);q.length=2;
 suggest[0]=2;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);suggest[0]=1;
 suggest[1]=255;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
 q.length=3;suggest[0]=2;suggest[1]=0;
 for(unsigned i=0;i<=255;i++){
  suggest[2]=i;
  if(i>0&&i<RFID_NAME_COUNT){
   assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==13&&!memcmp(output,suggest,3));
   q.capacity=12;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
   q.capacity=sizeof(output);
  }else assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG&&!q.out_length);
 }
 suggest[2]=RFID_NAME_DATE;name_error=ESP_ERR_INVALID_STATE;
 assert(host_rfid_handle(&q)==SPI_STATUS_BUSY&&!q.out_length);
 char *dated[]={"rfid","name","date","EM4100"};
 assert(cmd_rfid_native_run(4,dated)==1);
 name_error=ESP_FAIL;assert(cmd_rfid_native_run(4,dated)==1);name_error=0;
 assert(!cmd_rfid_native_run(4,dated)&&starts==baseline);
 dated[2]="missing";assert(cmd_rfid_native_run(4,dated)==1);
 suggest[1]=255;assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
 idle=true;
 char *suggest_cli[]={"rfid","name","EM4100","extra"};
 assert(!cmd_rfid_native_run(3,suggest_cli)&&starts==baseline);
 assert(cmd_rfid_native_run(2,suggest_cli)==1&&cmd_rfid_native_run(4,suggest_cli)==1);
 suggest_cli[2]="unknown";assert(cmd_rfid_native_run(3,suggest_cli)==1&&starts==baseline);
 char *aliases[]={"ask","normal","psk","indala"};
 for(unsigned index=0;index<4;index++){
  char *args[]={"rfid","read",aliases[index],"2000","extra"};
  assert(!cmd_rfid_native_run(4,args)&&submitted.operation==RFID_OPERATION_READ&&submitted.timeout_ms==2000);
  assert(submitted.protocol==(index<2?RFID_PROTOCOL_ASK:RFID_PROTOCOL_PSK));
  assert(!cmd_rfid_native_run(2,job));
  assert(cmd_rfid_native_run(5,args)==1);
  args[1]="scan";assert(!cmd_rfid_native_run(3,args)&&submitted.protocol==(index<2?RFID_PROTOCOL_ASK:RFID_PROTOCOL_PSK));
 }
 char *legacy_read[]={"rfid","read","1200"};
 assert(cmd_rfid_native_run(2,legacy_read)==-1&&cmd_rfid_native_run(3,legacy_read)==-1);
 char *browse[]={"rfid","browse","after","extra"};
 assert(!cmd_rfid_native_run(2,browse)&&submitted.include_folders&&!*submitted.folder&&!submitted.name[0]);
 assert(!cmd_rfid_native_run(3,browse)&&!strcmp(submitted.name,"after"));
 assert(cmd_rfid_native_run(4,browse)==1);
 char *in_folder[]={"rfid","folder","Top/Box","browse","A","--confirm"};
 assert(cmd_rfid_native_run(2,in_folder)==1&&cmd_rfid_native_run(3,in_folder)==1);
 assert(!cmd_rfid_native_run(5,in_folder)&&submitted.include_folders&&!strcmp(submitted.folder,"Top/Box"));
 assert(!strcmp(submitted.name,"A")&&submitted.operation==RFID_OPERATION_LIST);
 snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;snapshot.files.count=1;
 snapshot.files.is_folder[0]=true;strcpy(snapshot.files.names[0],"B");snapshot.files.has_more=true;
 assert(!cmd_rfid_native_run(2,job));
 strcpy(snapshot.files.names[0],"A");
 assert(cmd_rfid_native_run(2,job)==1);
 strcpy(snapshot.files.names[0],"assets");
 assert(cmd_rfid_native_run(2,job)==1);
 memset(snapshot.files.names[0],'D',56);snapshot.files.names[0][56]=0;
 assert(cmd_rfid_native_run(2,job)==1);
 snapshot.files.names[0][55]=0;
 assert(!cmd_rfid_native_run(2,job));
 snapshot.files.is_folder[0]=false;strcpy(snapshot.files.names[0],"Item.RFID");
 assert(!cmd_rfid_native_run(2,job));
 snapshot.stage=RFID_STAGE_FAILED;snapshot.error=ESP_ERR_NOT_FOUND;
 assert(cmd_rfid_native_run(2,job)==1);
 snapshot.error=ESP_ERR_INVALID_RESPONSE;
 assert(cmd_rfid_native_run(2,job)==1);
 const int file_errors[]={ESP_ERR_NOT_SUPPORTED,ESP_ERR_INVALID_RESPONSE,ESP_ERR_INVALID_SIZE,ESP_ERR_NOT_FOUND};
 for(unsigned i=0;i<sizeof(file_errors)/sizeof(*file_errors);i++){
   assert(!cmd_rfid_native_run(3,load_args));
   snapshot.active=false;snapshot.stage=RFID_STAGE_FAILED;
   snapshot.error=file_errors[i];assert(cmd_rfid_native_run(2,job)==1);
   assert(!cmd_rfid_native_run(6,edit_args));
   snapshot.active=false;snapshot.stage=RFID_STAGE_FAILED;
   snapshot.error=file_errors[i];assert(cmd_rfid_native_run(2,job)==1);
 }
 in_folder[3]="load";in_folder[4]="Old file.rfid";
 assert(!cmd_rfid_native_run(5,in_folder));
 snapshot.active=false;snapshot.stage=RFID_STAGE_FAILED;snapshot.error=ESP_ERR_NOT_SUPPORTED;
 assert(cmd_rfid_native_run(2,job)==1);
 in_folder[3]="delete";in_folder[4]="Pair.rfid";
 assert(cmd_rfid_native_run(5,in_folder)==1&&!cmd_rfid_native_run(6,in_folder));
 assert(!submitted.include_folders&&submitted.operation==RFID_OPERATION_DELETE&&!strcmp(submitted.folder,"Top/Box"));
 in_folder[3]="tune";assert(cmd_rfid_native_run(6,in_folder)==1);
 in_folder[3]="browse";in_folder[2]="";assert(cmd_rfid_native_run(4,in_folder)==1);
 char long_folder[65];memset(long_folder,'x',64);long_folder[64]=0;
 in_folder[2]=long_folder;assert(cmd_rfid_native_run(4,in_folder)==1);
 idle=true;
 uint8_t scoped[80]={2,RFID_OPERATION_LIST,255,0,0,0,0,0,0,1,3,0,'A','B','o','x'};
 q.command=SPI_ID_RFID_START;q.length=16;q.payload=scoped;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&submitted.include_folders&&!strcmp(submitted.folder,"Box"));
 uint8_t issued[4];memcpy(issued,output,4);
 snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;snapshot.files.count=8;
 for(int i=0;i<8;i++){snprintf(snapshot.files.names[i],RFID_FILE_NAME_SIZE,"Item%d.rfid",i);snapshot.files.is_folder[i]=i==0||i==7;}
 q.command=SPI_ID_RFID_POLL;q.length=4;q.payload=issued;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&output[20]==129&&output[22]==8);
 snapshot.files.count=1;
 strcpy(snapshot.files.names[0],"A");
 assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
 strcpy(snapshot.files.names[0],"assets");
 assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
 memset(snapshot.files.names[0],'B',60);snapshot.files.names[0][60]=0;
 assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
 snapshot.files.names[0][59]=0;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&output[20]==1);
 snapshot.files.is_folder[0]=false;strcpy(snapshot.files.names[0],"Item.RFID");
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&!output[20]&&output[22]==1);
 q.command=SPI_ID_RFID_START;q.payload=scoped;q.length=16;
 for(unsigned i=0;i<8;i++){
   uint8_t bad_request[80];memcpy(bad_request,scoped,sizeof(scoped));q.payload=bad_request;
   q.length=16;
   if(i==0)bad_request[0]=1;
   if(i==1)bad_request[1]=RFID_OPERATION_READ;
   if(i==2)bad_request[3]=1;
   if(i==3)bad_request[11]=1;
   if(i==4)bad_request[14]=0;
   if(i==5)q.length=15;
   if(i==6){bad_request[1]=RFID_OPERATION_LOAD;bad_request[10]=0;q.length=13;}
   if(i==7){bad_request[10]=64;q.length=77;}
   assert(host_rfid_handle(&q)==SPI_STATUS_INVALID_ARG);
 }
 q.command=SPI_ID_RFID_STOP;q.payload=issued;q.length=4;
 for(unsigned fault=0;fault<4;fault++){
   rfid_service_snapshot_t previous=snapshot;
   if(fault==0)snapshot.active=true;
   if(fault==1)snapshot.cleanup_error=ESP_FAIL;
   if(fault==2)snapshot.stage=RFID_STAGE_STOPPING;
   if(fault==3)snapshot.operation=RFID_OPERATION_SAVE;
   assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
   snapshot=previous;
 }
 snapshot.active=true;snapshot.stage=RFID_STAGE_STOPPING;snapshot.cleanup_error=ESP_FAIL;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==1&&output[0]==1);
 snapshot.active=false;snapshot.stage=RFID_STAGE_DONE;snapshot.cleanup_error=ESP_OK;
 snapshot.has_record=true;
 assert(host_rfid_handle(&q)==SPI_STATUS_OK&&q.out_length==1&&!output[0]);
 q.command=SPI_ID_RFID_POLL;
 assert(host_rfid_handle(&q)==SPI_STATUS_ERROR&&!q.out_length);
 unsigned original_stops=stops;
 assert(!cmd_rfid_native_interrupt() && stops==original_stops);
 assert(cmd_rfid_native_run(2,scan)==0 && submitted.client==RFID_CLIENT_CONSOLE);
 unsigned original_starts=starts;
 assert(snapshot.active && cmd_rfid_native_interrupt() && stops==++original_stops);
 for (unsigned i=0;i<RFID_OPERATION_COUNT;i++) {
   snapshot.operation=(rfid_operation_t)i;
   bool is_radio=i==RFID_OPERATION_READ || i==RFID_OPERATION_EMULATE || i==RFID_OPERATION_WRITE ||
                 i==RFID_OPERATION_CONFIG || i==RFID_OPERATION_SIGNAL || i==RFID_OPERATION_FIELD ||
                 i==RFID_OPERATION_TUNE || i==RFID_OPERATION_RAW_CAPTURE ||
                 i==RFID_OPERATION_RAW_EMULATE || i==RFID_OPERATION_EM4305_READ ||
                 i==RFID_OPERATION_EM4305_WRITE;
   assert(rfid_service_uses_radio(i)==is_radio);
   assert(cmd_rfid_native_interrupt()==(i==RFID_OPERATION_READ));
   original_stops+=i==RFID_OPERATION_READ;
   assert(stops==original_stops && starts==original_starts);
 }
 char *active_job[]={"rfid","emulate","EM4100","0000000000"};
 tune[2]="123400";tune[3]="456";
 const struct {int argc;char **argv;rfid_operation_t op;} jobs[]={
  {6,write,RFID_OPERATION_WRITE},{3,signal,RFID_OPERATION_SIGNAL},{3,cfg,RFID_OPERATION_CONFIG},
  {2,detect,RFID_OPERATION_FIELD},{4,tune,RFID_OPERATION_TUNE},{4,active_job,RFID_OPERATION_EMULATE}
 };
 for(size_t i=0;i<sizeof(jobs)/sizeof(*jobs);i++){
  assert(!cmd_rfid_native_run(jobs[i].argc,jobs[i].argv)&&starts==++original_starts);
  assert(snapshot.operation==jobs[i].op&&cmd_rfid_native_interrupt()&&stops==++original_stops);
  snapshot.stage=RFID_STAGE_DONE;
  assert(!cmd_rfid_native_interrupt()&&stops==original_stops);
 }
 assert(!cmd_rfid_native_run(2,browse)&&starts==++original_starts);
 assert(snapshot.active&&!cmd_rfid_native_interrupt()&&stops==original_stops);
 assert(!cmd_rfid_native_run(4,active_job)&&starts==++original_starts);
 snapshot.stage=RFID_STAGE_EMULATING;
 assert(!cmd_rfid_native_run(2,job));
 snapshot.stage=RFID_STAGE_STOPPING;
 assert(!cmd_rfid_native_run(2,job));
 assert(cmd_rfid_native_interrupt() && stops==++original_stops);
 stop_error=ESP_ERR_NOT_FOUND;
 assert(cmd_rfid_native_interrupt() && stops==++original_stops);
 stop_error=ESP_OK;
 snapshot.active=false;
 for (unsigned i=RFID_STAGE_DONE;i<RFID_STAGE_COUNT;i++) {
   snapshot.stage=(rfid_stage_t)i;
   snapshot.error=i==RFID_STAGE_FAILED ? ESP_FAIL : ESP_OK;
   assert(cmd_rfid_native_run(2,job)==(i==RFID_STAGE_FAILED));
   assert(!cmd_rfid_native_interrupt() && stops==original_stops);
 }
 snapshot.active=true;
 snapshot.ticket++;
 assert(!cmd_rfid_native_interrupt() && stops==original_stops && starts==original_starts);
 assert(field_stops==3 && errors==1);
 prepare_library_checks();
 locate_library_checks(false);
 locate_library_checks(true);
 raw_library_checks();
 raw_pair_checks();
 archive_checks();
 file_information_checks();
 search_checks();
 organization_checks();
 favorites_checks();
 puts("PASS: production LF Host Link/terminal admission, wire bounds, ownership, session cleanup, malformed commands, confirmation and authoritative completion");
}
