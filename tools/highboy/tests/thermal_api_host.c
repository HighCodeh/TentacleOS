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
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "thermal_usb_host_stubs.h"
#include "tos_api.h"
#include "tos_app_ctx.h"
#include "thermal_service.h"

static bool ready=true, allow_lock=true, held, running, stopping;
static void *task=(void *)(uintptr_t)1;
static tos_app_ctx_t context;
static bool bound=true;
static esp_err_t start_error, get_error;
static thermal_snapshot_t native_frame;
static unsigned starts, stops, get_calls, locks, unlocks, delays, infos, errors;
static unsigned created, removed, mkdirs;
static int fail_io;
static const char *test_file;

bool host_local_rf_is_ready(void) { return ready; }
bool host_local_rf_lock(unsigned timeout) { (void)timeout; if(!allow_lock) return false;assert(!held);held=true;locks++;return true; }
void host_local_rf_unlock(void) { assert(held);held=false;unlocks++; }
void *xTaskGetCurrentTaskHandle(void) { return task; }
void vTaskDelay(unsigned ticks) { (void)ticks;delays++;assert(delays<5); }
int64_t esp_timer_get_time(void) { return 1234567; }
const char *esp_err_to_name(esp_err_t err) { (void)err;return "stub"; }
void led_signal_info(void) { infos++; }
void led_signal_error(void) { errors++; }
tos_app_ctx_t *tos_app_ctx_current(void) { return bound?&context:NULL; }
bool tos_app_cap_check(uint32_t cap) { return !bound || (context.granted_caps&cap)==cap; }
static int requested_stop(void) { return stopping; }
static const tos_api_t api={.should_stop=requested_stop};
const tos_api_t *tos_api_get(void) { return &api; }
esp_err_t thermal_service_start(void) { starts++;if(!start_error)running=true;return start_error; }
void thermal_service_stop(void) { stops++; /* Native worker deliberately remains draining. */ }
bool thermal_service_running(void) { return running; }
esp_err_t thermal_service_get(thermal_snapshot_t *out) { get_calls++;if(!get_error)*out=native_frame;return get_error; }

static int mock_mkdir(const char *path,mode_t mode) {
  assert(strcmp(path,"/sdcard/thermal")==0 && mode==S_IRWXU);mkdirs++;
  if(fail_io==1) {errno=EIO;return -1;} return 0;
}
static int mock_open(const char *path,int flags,...) {
  assert(strcmp(path,"/sdcard/thermal/frame-1234567-99.csv")==0);
  assert(flags==(O_WRONLY|O_CREAT|O_EXCL));
  if(fail_io==2) {errno=EEXIST;return -1;}
  int fd=open(test_file,flags,S_IRUSR|S_IWUSR);assert(fd>=0);created++;return fd;
}
static int mock_unlink(const char *path) {
  assert(strcmp(path,"/sdcard/thermal/frame-1234567-99.csv")==0);removed++;return unlink(test_file);
}
static FILE *mock_fdopen(int fd,const char *mode) { return fail_io==3?NULL:fdopen(fd,mode); }
static int mock_fprintf(FILE *file,const char *format,...) {
  if(fail_io==4) return -1;
  va_list args;va_start(args,format);int n=vfprintf(file,format,args);va_end(args);return n;
}
static int mock_fsync(int fd) { return fail_io==5?-1:fsync(fd); }
static int mock_fclose(FILE *file) { int status=fclose(file);return fail_io==6?EOF:status; }
#define mkdir mock_mkdir
#define open mock_open
#define unlink mock_unlink
#define fdopen mock_fdopen
#define fprintf mock_fprintf
#define fsync mock_fsync
#define fclose mock_fclose
#include "tos_api_thermal.c"
#undef mkdir
#undef open
#undef unlink
#undef fdopen
#undef fprintf
#undef fsync
#undef fclose

static void balanced(void) { assert(!held && locks==unlocks); }
static tos_thermal_snapshot_t frame;
int main(int argc,char **argv) {
  assert(argc==2);test_file=argv[1];
  bound=false;
  assert(tos_thermal_api_impl.start()==ESP_ERR_NOT_SUPPORTED && starts==0);
  bound=true;context.granted_caps=0;
  assert(tos_thermal_api_impl.start()==ESP_ERR_NOT_SUPPORTED && starts==0);
  context.granted_caps=TOS_CAP_USB_HOST;
  ready=false;assert(tos_thermal_api_impl.start()==ESP_ERR_TIMEOUT);ready=true;
  allow_lock=false;assert(tos_thermal_api_impl.start()==ESP_ERR_TIMEOUT);allow_lock=true;
  stopping=true;assert(tos_thermal_api_impl.start()==ESP_ERR_INVALID_STATE);stopping=false;
  start_error=ESP_ERR_NO_MEM;assert(tos_thermal_api_impl.start()==start_error && s_owner==NULL);
  start_error=ESP_OK;assert(tos_thermal_api_impl.start()==ESP_OK && s_owner==task);
  assert(tos_thermal_api_impl.start()==ESP_ERR_INVALID_STATE);
  assert(tos_thermal_api_impl.get(NULL)==ESP_ERR_INVALID_ARG);
  struct { uint64_t before;tos_thermal_snapshot_t snapshot;uint64_t after; } guarded;
  guarded.before=guarded.after=0x1122334455667788ULL;
  memset(&native_frame,0xa7,sizeof(native_frame));
  assert(tos_thermal_api_impl.get(&guarded.snapshot)==ESP_OK);
  assert(memcmp(&guarded.snapshot,&native_frame,sizeof(native_frame))==0);
  assert(guarded.before==0x1122334455667788ULL && guarded.after==guarded.before);
  get_error=ESP_FAIL;memset(&guarded.snapshot,0x33,sizeof(guarded.snapshot));
  assert(tos_thermal_api_impl.get(&guarded.snapshot)==ESP_FAIL);
  assert(guarded.snapshot.state==0x33333333);get_error=ESP_OK;
  task=(void *)(uintptr_t)2;
  assert(tos_thermal_api_impl.get(&frame)==ESP_ERR_INVALID_STATE);
  assert(tos_thermal_api_impl.stop()==ESP_ERR_INVALID_STATE);
  assert(tos_thermal_api_impl.start()==ESP_ERR_INVALID_STATE);
  tos_api_thermal_cancel_owner(task);assert(stops==0);
  task=(void *)(uintptr_t)1;
  frame.has_frame=true;frame.width=32;frame.height=24;frame.sequence=99;
  frame.ambient_centi_c=4000;
  for(unsigned i=0;i<768;i++)frame.pixels_centi_c[i]=(int)i-100;
  char path[160];strcpy(path,"untouched");
  assert(tos_thermal_api_impl.save(&frame,path,sizeof(path))==ESP_ERR_NOT_SUPPORTED && !*path);
  assert(created==0 && mkdirs==0);
  context.granted_caps=TOS_CAP_USB_HOST|TOS_CAP_FS_WRITE;
  assert(tos_thermal_api_impl.save(NULL,path,sizeof(path))==ESP_ERR_INVALID_ARG);
  assert(tos_thermal_api_impl.save(&frame,NULL,sizeof(path))==ESP_ERR_INVALID_ARG);
  assert(tos_thermal_api_impl.save(&frame,path,159)==ESP_ERR_INVALID_ARG);
  frame.width=33;assert(tos_thermal_api_impl.save(&frame,path,sizeof(path))==ESP_ERR_INVALID_ARG);frame.width=32;
  frame.height=25;assert(tos_thermal_api_impl.save(&frame,path,sizeof(path))==ESP_ERR_INVALID_ARG);frame.height=24;
  frame.has_frame=false;assert(tos_thermal_api_impl.save(&frame,path,sizeof(path))==ESP_ERR_INVALID_ARG);frame.has_frame=true;
  task=(void *)(uintptr_t)2;assert(tos_thermal_api_impl.save(&frame,path,sizeof(path))==ESP_ERR_INVALID_STATE);task=(void *)(uintptr_t)1;
  assert(tos_thermal_api_impl.save(&frame,path,sizeof(path))==ESP_OK);
  assert(!strcmp(path,"/sdcard/thermal/frame-1234567-99.csv") && created==1 && infos==1);
  FILE *saved=fopen(test_file,"r");assert(saved);
  char line[2048];unsigned rows=0,columns=0,total=0;
  while(fgets(line,sizeof(line),saved)) {
    if(line[0]=='#')continue;
    columns=0;char *cursor=line;
    while(*cursor && *cursor!='\n') {
      char *end;long value=strtol(cursor,&end,10);assert(end!=cursor);
      assert(value==(long)total-100);total++;columns++;cursor=end;
      if(*cursor==',')cursor++;else assert(*cursor=='\n');
    }
    assert(columns==32);rows++;
  }
  fclose(saved);assert(rows==24 && total==768);assert(unlink(test_file)==0);
  for(fail_io=1;fail_io<=6;fail_io++) {
    unsigned prior_removed=removed;
    strcpy(path,"before");
    assert(tos_thermal_api_impl.save(&frame,path,sizeof(path))==ESP_FAIL && path[0]==0);
    assert(access(test_file,F_OK)!=0);
    assert(removed==prior_removed+(fail_io>=3));balanced();
  }
  assert(errors==6);fail_io=0;
  assert(tos_thermal_api_impl.stop()==ESP_OK && running && s_owner==task);
  tos_api_thermal_cancel_owner(task);
  assert(running && !s_owner && delays==0); /* App can unload while native worker drains. */
  task=(void *)(uintptr_t)2;
  assert(tos_thermal_api_impl.start()==ESP_ERR_INVALID_STATE);running=false;
  assert(tos_thermal_api_impl.start()==ESP_OK);
  tos_api_thermal_cancel_owner(task);balanced();
  puts("Thermal ABI and file cleanup assertions passed");
  return 0;
}
