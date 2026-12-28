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

/* Reuse the real Host Link fixture, then call the actual registered console handler. */
#define main host_contract_tests
#include "test_stock_host.c"
#undef main
#include "quartermaster_commands.h"
#include "qm_console.h"
#include "esp_console.h"
static esp_console_cmd_t registered;
static unsigned screen_requests;
static char printed[4096];
static int record_puts(const char *text) {snprintf(printed,sizeof(printed),"%s",text);return 0;}
static int record_fputs(const char *text,FILE *stream) {(void)stream;return record_puts(text);}
esp_err_t esp_console_cmd_register(const esp_console_cmd_t *cmd) {registered=*cmd;return ESP_OK;}
void ui_switch_screen(int screen) {assert(screen==100);screen_requests++;}
int ui_current_screen(void) {return screen_requests?100:0;}
#define puts record_puts
#define fputs record_fputs
#include "../../firmware_p4/components/Service/console/commands/cmd_quartermaster.c"
#undef puts
#undef fputs
static int run(const char *line) {
 char buffer[600];assert(strlen(line)<sizeof(buffer));strcpy(buffer,line);
 char *argv[8];int argc=0;char *token=strtok(buffer," ");
 while(token){assert(argc<8);argv[argc++]=token;token=strtok(NULL," ");}
 printed[0]=0;return registered.func(argc,argv);
}
int main(void) {
 host_contract_tests();register_quartermaster_commands();
 assert(!strcmp(registered.command,"quartermaster")&&registered.func&&strstr(registered.help,"help"));
 expected_owner=QUARTERMASTER_OWNER_CONSOLE;control_error=ESP_OK;allocation_failure=false;
 unsigned keepalives=polls,mutations=calls;active=true;view.running=true;view.alert_count=7;view.observations=99;
 assert(!run("quartermaster help")&&strstr(printed,"node pair")&&strstr(printed,"resume"));
 assert(!run("quartermaster open")&&screen_requests==1);
 assert(!run("quartermaster open")&&screen_requests==1); /* Do not reopen and tear down a native drive. */
 const char *readers[]={"quartermaster","quartermaster status","quartermaster alerts 1","quartermaster alerts 8","quartermaster devices 8","quartermaster keys status","quartermaster theme","quartermaster upload status","quartermaster lora status","quartermaster lora packet 4","quartermaster sdr status","quartermaster sdr aircraft 16","quartermaster node status"};
 for(unsigned i=0;i<sizeof(readers)/sizeof(*readers);i++)assert(!run(readers[i]));
 assert(polls==keepalives&&calls==mutations&&active&&view.running&&view.alert_count==7&&view.observations==99);
 assert(!run("quartermaster start"));
 assert(!run("quartermaster pause")&&last_control==QUARTERMASTER_PAUSE_ON);
 assert(!run("quartermaster pause")&&last_control==QUARTERMASTER_PAUSE_ON);
 assert(!run("quartermaster resume")&&last_control==QUARTERMASTER_PAUSE_OFF);
 assert(!run("quartermaster quiet on")&&last_control==QUARTERMASTER_QUIET_ON);
 assert(!run("quartermaster quiet off")&&last_control==QUARTERMASTER_QUIET_OFF);
 assert(!run("quartermaster gps next")&&last_control==QUARTERMASTER_BAUD);
 assert(!run("quartermaster stop")&&last_control==QUARTERMASTER_STOP&&active);
 assert(strstr(printed,"\"active\":1")); /* Admission is not completion. */
 assert(!run("quartermaster logs 4294967295")&&upload_view.cursor==UINT32_MAX&&upload_view.owner==3);
 assert(!run("quartermaster upload start wardrift 4294967295")&&upload_view.file_id==UINT32_MAX&&upload_view.site==2);
 assert(!run("quartermaster upload cancel"));
 assert(!run("quartermaster keys set wigle-token PRIVATE_TEST_VALUE")&&!strstr(printed,"PRIVATE_TEST_VALUE"));
 assert(!run("quartermaster keys remove wigle-token confirm")&&!(keys.present&2));
 assert(!run("quartermaster theme light")&&theme_id==QM_THEME_LIGHT);
 const char *radio[]={"lora start","lora stop","lora preset","sdr start","sdr stop","sdr mode","sdr preset","sdr down","sdr up","sdr step","sdr gain","node start jcmk","node start biscuit","node pair 1","node pair 4","node stop"};
 for(unsigned i=0;i<sizeof(radio)/sizeof(*radio);i++){char line[100];snprintf(line,sizeof(line),"quartermaster %s",radio[i]);assert(!run(line));}
 mutations=calls;unsigned writes=key_writes;
 const char *invalid[]={"quartermaster start extra","quartermaster alerts 0","quartermaster alerts 9","quartermaster alerts -1","quartermaster devices 1x","quartermaster logs 4294967296","quartermaster upload start wigle 0","quartermaster upload start fake 1","quartermaster quiet maybe","quartermaster node pair 0","quartermaster node pair 5","quartermaster node start unknown","quartermaster sdr aircraft 17","quartermaster lora packet 0","quartermaster lora mode","quartermaster theme unknown","quartermaster keys set wigle-name name:bad","quartermaster keys remove wigle-token","quartermaster keys remove wigle-token yes","quartermaster keys set missing PRIVATE_TEST_VALUE"};
 for(unsigned i=0;i<sizeof(invalid)/sizeof(*invalid);i++){assert(run(invalid[i])==1);assert(!strstr(printed,"PRIVATE_TEST_VALUE"));}
 assert(calls==mutations&&key_writes==writes&&polls==keepalives);
 char key[QM_KEY_MAX_BYTES+2];memset(key,'x',sizeof(key));key[sizeof(key)-1]=0;
 char *args[]={"quartermaster","keys","set","wardrift",key};
 assert(registered.func(5,args)==1);key[QM_KEY_MAX_BYTES]=0;assert(!registered.func(5,args));key[0]=0;assert(registered.func(5,args)==1);
 qm_console_request_t parsed;assert(!qm_console_parse(0,NULL,&parsed));assert(!qm_console_parse(1,args,NULL));
 control_error=ESP_ERR_INVALID_STATE;assert(run("quartermaster stop")==1&&strstr(printed,"busy")&&active);
 control_error=ESP_FAIL;assert(run("quartermaster start")==1&&strstr(printed,"unconfirmed"));control_error=ESP_OK;
 mutations=calls;allocation_failure=true;assert(run("quartermaster start")==1&&calls==mutations&&strstr(printed,"not executed"));allocation_failure=false;
 uint8_t command[]={13,1};uint16_t size=123;
 assert(quartermaster_command_handle(QUARTERMASTER_OWNER_NONE,SPI_ID_HOST_QUARTERMASTER_CONTROL,command,2,response,sizeof(response),&size)==SPI_STATUS_INVALID_ARG&&size==0);
 command[1]=2;assert(quartermaster_command_handle(QUARTERMASTER_OWNER_CONSOLE,SPI_ID_HOST_QUARTERMASTER_CONTROL,command,2,response,sizeof(response),&size)==SPI_STATUS_INVALID_ARG);
 command[1]=1;assert(quartermaster_command_handle(QUARTERMASTER_OWNER_CONSOLE,SPI_ID_HOST_QUARTERMASTER_CONTROL,command,1,response,sizeof(response),&size)==SPI_STATUS_INVALID_ARG);
 expected_owner=QUARTERMASTER_OWNER_COMPANION;
 assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_CONTROL,command,2,response,sizeof(response),&size)==SPI_STATUS_OK&&last_control==QUARTERMASTER_PAUSE_ON&&polls==keepalives+1);
 puts("PASS: registered console, all command families, exact bounds, redacted keys, async admission, allocation/busy errors, console owner and independent Companion lease");return 0;
}
