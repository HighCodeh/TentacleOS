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
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdarg.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>
#include <dirent.h>
#include "rfid_file.h"
#include "rfid_favorites.h"
#include "host_link_files.h"
#include "spi_protocol.h"
static bool mounted=true,denied,fail_alloc,fail_pending;
static unsigned locks,successes,failures,allocations,leases;
static int failure;
static unsigned unlink_calls, rename_calls, read_calls;
static bool short_read, fail_restore;
static const char *expected_path;
void test_log(const char *tag,const char *format,...){(void)tag;(void)format;}
const char *esp_err_to_name(int error){(void)error;return "injected";}
void *heap_caps_malloc(size_t n,unsigned caps){
 assert(caps==3&&(n<=513||n==sizeof(rfid_file_page_t)||n==sizeof(rfid_file_paths_t)||
                  n==sizeof(rfid_favorites_catalog_t)));
 if(fail_alloc||(fail_pending&&allocations))return NULL;
 void *p=malloc(n);if(p)allocations++;return p;
}
static void tracked_free(void *p){if(p)allocations--;free(p);}
bool vfs_sdcard_try_acquire(void){if(denied)return false;assert(!locks);locks++;leases++;return true;}
bool vfs_sdcard_is_mounted(void){return mounted;}
void vfs_sdcard_release(void){assert(locks==1);locks--;}
void led_signal_warning(void){}
void led_signal_info(void){successes++;}
void led_signal_error(void){failures++;}
static unsigned mkdir_calls;
static bool mkdir_conflict, mkdir_lost;
int storage_mkdir_recursive(const char *name){
 assert(locks==1&&!strcmp(name,"./rfid"));++mkdir_calls;
 if(failure==1)return ESP_FAIL;
 if(mkdir_lost)return ESP_OK;
 if(mkdir_conflict){
  int fd=open(name,O_WRONLY|O_CREAT|O_EXCL,0600);
  assert(fd>=0&&!close(fd));return ESP_OK;
 }
 return mkdir(name,0700)==0||errno==EEXIST?ESP_OK:ESP_FAIL;
}
static int test_open(const char *path,int flags,...){
  assert(locks==1);
  if(failure==13){assert(flags&O_EXCL);errno=EEXIST;return -1;}
  if(expected_path){assert(!strcmp(path,expected_path));expected_path=NULL;errno=EIO;return -1;}
  if(failure==2){errno=EIO;return -1;}return open(path,flags,0600);}
static ssize_t test_write(int fd,const void *data,size_t n){if(failure==3)return write(fd,data,n/2);return write(fd,data,n);}
static int test_fsync(int fd){if(failure==4)return -1;return fsync(fd);}
static int test_close(int fd){int r=close(fd);return failure==5?-1:r;}
static int test_fclose(FILE *f){int r=fclose(f);return failure==6?-1:r;}
static size_t test_fread(void *data,size_t size,size_t count,FILE *stream){
  assert(locks==1&&size==1);
  read_calls++;
  size_t result=fread(data,size,count,stream);
  // Drop only the final newline, leaving a syntactically valid prefix.
  return short_read&&result?result-1:result;
}
static int test_unlink(const char *path){
 assert(locks==1);unlink_calls++;
 if(failure==7||(failure==12&&(strstr(path,".rfid")||strstr(path,".raw")))){errno=EIO;return -1;}
 return unlink(path);
}
static rfid_protocol_info_t info={.name="EM4100",.data_size=5};
static rfid_protocol_info_t indala_info={.name="Indala26",.data_size=4};
const rfid_protocol_info_t *rfid_protocol_info(rfid_protocol_id_t id){return id==0?&info:id==6?&indala_info:NULL;}
int rfid_protocol_find(const char *name,rfid_protocol_id_t *out){if(strcmp(name,"EM4100"))return ESP_ERR_NOT_FOUND;*out=0;return ESP_OK;}
int rfid_protocol_validate(const rfid_protocol_record_t *r){return r&&r->protocol==0&&r->length==5?ESP_OK:ESP_ERR_INVALID_ARG;}
static int test_rename(const char *from,const char *to){
  assert(locks==1);
  rename_calls++;
  if(failure==11&&(strstr(from,".rfid")||strstr(from,".raw"))){errno=EIO;return -1;}
  if(fail_restore && strstr(from,".bak"))return -1;
  if(failure==10){errno=EEXIST;return -1;}
  if(failure==8 || (failure==9 && strstr(from,".tmp"))){errno=EIO;return -1;}
  return rename(from,to);
}
static unsigned generated_entries,served_entries,stat_calls;
static bool use_stat,fail_stat,accented,shuffle_rows,folder_rows,raw_rows;
static bool fail_read_dir,fail_close_dir;
static int open_dir_error;
static bool remove_on_open;
static DIR *test_opendir(const char *path){
  assert(locks==1);
  if(remove_on_open){
   assert(!strcmp(path,"./rfid/Box")&&!rmdir(path)&&!rmdir("./rfid"));
   errno=ENOENT;return NULL;
  }
  if(open_dir_error){errno=open_dir_error;return NULL;}
  return opendir(path);
}
static int test_closedir(DIR *dir){
  assert(locks==1);
  int result=closedir(dir);
  if(fail_close_dir){errno=EIO;return -1;}
  return result;
}
static struct dirent *test_readdir(DIR *dir){
  if(fail_read_dir && served_entries){errno=EIO;return NULL;}
  if(!generated_entries)return readdir(dir);
  static struct dirent result;
  if(served_entries>=generated_entries)return NULL;
  if(accented){
#if defined(CONFIG_FATFS_API_ENCODING_ANSI_OEM)
    const char *names[]={"Caf\x82.rfid","CafA.rfid","Caf\x80.rfid"};
#else
    const char *names[]={"Café.rfid","CafA.rfid","CafÇ.rfid"};
#endif
    strcpy(result.d_name,names[served_entries++]);result.d_type=DT_REG;
    return &result;
  }
  unsigned index=generated_entries-1-served_entries++;
  if(shuffle_rows)index=(index*37U+11U)%generated_entries;
  snprintf(result.d_name,sizeof(result.d_name),raw_rows?"file%04u.raw":"file%04u.rfid",index);
  result.d_type=use_stat?DT_UNKNOWN:(folder_rows&&index%3==0?DT_DIR:DT_REG);
  return &result;
}
static int test_stat(const char *path,struct stat *info){
  stat_calls++;
  if(fail_stat){errno=EIO;return -1;}
  if(!generated_entries||!strcmp(path,"./rfid")||!strcmp(path,"./lfrfid"))return lstat(path,info);
  info->st_mode=use_stat&&strstr(path,"file0000")?S_IFDIR:S_IFREG;
  return 0;
}
#define stat(...) test_stat(__VA_ARGS__)
#define lstat(...) test_stat(__VA_ARGS__)
#define opendir test_opendir
#define closedir test_closedir
#define readdir test_readdir
#define rename test_rename
#define free tracked_free
#define open test_open
#define write test_write
#define fsync test_fsync
#define close test_close
#define fread test_fread
#define fclose test_fclose
#define unlink test_unlink
/* PRODUCTION */
#undef lstat
#undef stat
#undef opendir
#undef closedir
#undef readdir
#undef rename
#undef free
#undef open
#undef write
#undef fsync
#undef close
#undef fread
#undef fclose
#undef unlink
static bool cancel_page(uint32_t scanned){
 assert(scanned==served_entries&&locks);
 return scanned==71;
}
static void locate_check_position(unsigned target){
 rfid_file_page_t page;
 char name[RFID_FILE_NAME_SIZE],cursor[RFID_FILE_NAME_SIZE]={0};
 esp_err_t (*locate)(const char *,const char *,rfid_file_cancel_cb_t,rfid_file_page_t *)=
     raw_rows?rfid_file_locate_raw:rfid_file_locate;
 const char *suffix=raw_rows?".raw":".rfid";
 snprintf(name,sizeof(name),"file%04u%s",target,suffix);
 served_entries=stat_calls=0;
 assert(!locate("",name,NULL,&page));
 assert(!allocations&&!locks&&served_entries==generated_entries&&stat_calls==1);
 assert(page.position==target);
 assert(raw_rows?rfid_text_raw_location_is_valid(&page,"",name):rfid_text_location_is_valid(&page,"",name));
 unsigned start=target-target%8;
 if(start)snprintf(cursor,sizeof(cursor),"file%04u%s",start-1,suffix);
 assert(!strcmp(cursor,page.cursor));
 assert(page.has_more==(start+8<generated_entries));
 assert(page.count==(page.has_more?8:generated_entries-start));
 assert(!target||!(raw_rows?rfid_text_raw_page_is_valid(&page,"",cursor):rfid_text_page_is_valid(&page,"",cursor)));
 for(unsigned i=0;i<page.count;i++){
  char expected[64];snprintf(expected,sizeof(expected),"file%04u%s",start+i,suffix);
  assert(!strcmp(page.names[i],expected)&&page.is_folder[i]==((start+i)%3==0));
 }
 served_entries=0;
 assert(!(raw_rows?rfid_file_browse_raw:rfid_file_browse)("",page.cursor,NULL,&page));
 assert(!page.cursor[0]&&!page.position&&!strcmp(page.names[target%8],name));
 served_entries=0;
 assert(!locate("",page.names[target%8],NULL,&page)&&page.position==target);
 if(start){
  served_entries=0;
  assert(!locate("",page.cursor,NULL,&page)&&page.position==start-1);
  assert(page.count==8&&!strcmp(page.names[7],cursor)&&page.has_more);
 }
}
static void locate_checks(void){
 rfid_file_page_t page={0};
 const char *name="file0008.rfid";
 shuffle_rows=folder_rows=true;
 for(unsigned mode=0;mode<2;mode++){
  raw_rows=mode!=0;
  for(unsigned count=1;count<=35;count++){
   generated_entries=count;
   for(unsigned target=0;target<count;target++)locate_check_position(target);
  }
  generated_entries=RFID_FILE_SCAN_MAX;
  for(unsigned i=0;i<16;i++)locate_check_position(RFID_FILE_SCAN_MAX-1-i);
 }
 raw_rows=false;
 assert(!rfid_text_location_is_valid(NULL,"",name));
 assert(!rfid_text_location_is_valid(&page,NULL,name));
 assert(!rfid_text_location_is_valid(&page,"",NULL));
 served_entries=0;
 assert(!rfid_file_locate("",name,NULL,&page));
 assert(!rfid_text_location_is_valid(&page,"","missing.rfid"));
 assert(rfid_text_location_is_valid(&page,"",name));
 for(int i=0;i<11;i++){
  rfid_file_page_t bad=page;
  switch(i){
   case 0:bad.cursor[0]=0;break;
   case 1:strcpy(bad.cursor,"assets");break;
   case 2:strcpy(bad.cursor,name);break;
   case 3:bad.position++;break;
   case 4:bad.position=0;break;
   case 5:bad.position=4096;break;
   case 6:bad.count--;break;
   case 7:bad.position=4088;break;
   case 8:memset(bad.cursor,'X',sizeof(bad.cursor));break;
   case 9:bad.count=0;break;
   case 10:strcpy(bad.cursor,"A/B");break;
  }
  assert(!rfid_text_location_is_valid(&bad,"",name));
 }
 assert(rfid_file_locate("",NULL,NULL,&page)==ESP_ERR_INVALID_ARG&&!page.count);
 assert(rfid_file_locate("","",NULL,&page)==ESP_ERR_INVALID_ARG);
 assert(rfid_file_locate("","../X",NULL,&page)==ESP_ERR_INVALID_ARG);
 assert(rfid_file_locate("",name,NULL,NULL)==ESP_ERR_INVALID_ARG);
 generated_entries=RFID_FILE_SCAN_MAX+1;served_entries=0;shuffle_rows=folder_rows=false;
 assert(rfid_file_locate("",name,NULL,&page)==ESP_ERR_INVALID_SIZE&&!page.count&&!page.position);
 generated_entries=120;served_entries=0;
 assert(rfid_file_locate("",name,cancel_page,&page)==ESP_ERR_NOT_FINISHED&&served_entries==71);
 assert(!page.count&&!page.position&&!page.cursor[0]&&!locks&&!allocations);
 served_entries=0;fail_alloc=true;
 assert(rfid_file_locate("",name,NULL,&page)==ESP_ERR_NO_MEM&&!locks&&!allocations&&!served_entries);
 fail_alloc=false;denied=true;
 assert(rfid_file_locate("",name,NULL,&page)==ESP_ERR_INVALID_STATE&&!allocations);
 denied=false;fail_read_dir=true;
 assert(rfid_file_locate("",name,NULL,&page)==ESP_FAIL&&!page.count&&!allocations&&!locks);
 served_entries=0;fail_read_dir=false;fail_close_dir=true;
 assert(rfid_file_locate("",name,NULL,&page)==ESP_FAIL&&!page.count&&!allocations&&!locks);
 fail_close_dir=false;served_entries=0;
 assert(rfid_file_locate("","missing.rfid",NULL,&page)==ESP_ERR_NOT_FOUND);
 assert(!page.count&&!page.cursor[0]&&!page.position&&!locks&&!allocations);
 generated_entries=0;served_entries=0;
}
static void library_setup_checks(void){
 rfid_file_page_t page={0};
 assert(!rfid_file_browse("","",NULL,&page)&&!page.count&&!locks&&!mkdir_calls);
 assert(access("./rfid",F_OK)!=0&&errno==ENOENT);
 assert(rfid_file_locate("","A.rfid",NULL,&page)==ESP_ERR_NOT_FOUND);
 assert(!allocations&&!page.count&&!locks&&!mkdir_calls);
 denied=true;assert(rfid_file_prepare_library()==ESP_ERR_INVALID_STATE&&!locks);denied=false;
 mounted=false;assert(rfid_file_prepare_library()==ESP_ERR_INVALID_STATE&&!locks);mounted=true;
 fail_stat=true;assert(rfid_file_prepare_library()==ESP_FAIL&&!locks&&!mkdir_calls);fail_stat=false;
 failure=1;assert(rfid_file_prepare_library()==ESP_FAIL&&!locks&&mkdir_calls==1);failure=0;
 mkdir_lost=true;
 assert(rfid_file_prepare_library()==ESP_ERR_NOT_FOUND&&!locks&&mkdir_calls==2);
 mkdir_lost=false;mkdir_conflict=true;
 assert(rfid_file_prepare_library()==ESP_ERR_INVALID_STATE&&!locks&&mkdir_calls==3);
 mkdir_conflict=false;
 assert(rfid_file_prepare_library()==ESP_ERR_INVALID_STATE&&!locks&&mkdir_calls==3);
 assert(!unlink("./rfid")&&!symlink(".","./rfid"));
 assert(rfid_file_prepare_library()==ESP_ERR_INVALID_STATE&&!locks&&mkdir_calls==3);
 assert(!unlink("./rfid"));
 assert(!rfid_file_prepare_library()&&!locks&&mkdir_calls==4);
 assert(!mkdir("./rfid/Box",0700));
 assert(!rfid_file_prepare_library()&&!locks&&mkdir_calls==4);
 assert(!rfid_file_browse("","",NULL,&page)&&page.count==1&&page.is_folder[0]);
 // The page holding the input folder is cleared before the directory is opened.
 remove_on_open=true;
 assert(rfid_file_browse(page.names[0],"",NULL,&page)==ESP_FAIL&&!page.count&&!locks);
 remove_on_open=false;
 assert(!rfid_file_browse("","",NULL,&page)&&!page.count&&!locks&&mkdir_calls==4);
}
static void result_text_checks(void){
 rfid_file_page_t p={0};
 char invalid[RFID_FILE_NAME_SIZE];
 memset(invalid,'Z',sizeof(invalid));
 assert(!rfid_text_page_is_valid(NULL,NULL,NULL));
 assert(!rfid_text_entry_is_visible(NULL,true,true,0));
 assert(!rfid_text_entry_is_visible("Sub",true,true,SIZE_MAX));
 assert(rfid_text_entry_is_visible("Item.RFID",false,true,RFID_FILE_NAME_SIZE));
 assert(!rfid_text_entry_is_visible("B",true,true,RFID_FILE_NAME_SIZE));
 assert(!rfid_text_page_is_valid(&p,invalid,""));
 assert(!rfid_text_page_is_valid(&p,"",invalid));
 assert(rfid_text_page_is_valid(&p,NULL,NULL));
 assert(rfid_text_page_is_valid(&p,"Folder","Old.rfid"));
 assert(!rfid_text_component_is_valid(NULL,0));
 assert(!rfid_text_component_is_valid("Valid",0));
 assert(!rfid_text_component_is_valid(invalid,sizeof(invalid)));
 assert(!rfid_text_name_is_valid(NULL,false));
 assert(!rfid_text_report_is_valid(NULL));
 assert(rfid_text_report_is_valid("AB / 1:2\n🌎 Čas / 86 °F"));
 assert(!rfid_text_report_is_valid("A\xc3\x2f"));
 assert(!rfid_text_report_is_valid("A\xe0\x9f\x80"));
 assert(!rfid_text_report_is_valid("A\xf0\x8f\x80\x80"));
 for(unsigned i=1;i<32;i++){
  char text[]="A?B";
  text[1]=(char)i;
  assert(rfid_text_report_is_valid(text)==(i=='\n'));
  assert(!rfid_text_component_is_valid(text,3));
 }
 p.count=3;
 strcpy(p.names[0],"Z.rfid");strcpy(p.names[1],"á.RFID");strcpy(p.names[2],"🌎");
 p.is_folder[2]=true;
 assert(rfid_text_page_is_valid(&p,"Folder","A.rfid"));
 assert(!rfid_text_page_is_valid(&p,NULL,"A.rfid"));
 assert(!rfid_text_page_is_valid(&p,"Folder","Z.rfid"));
 assert(!rfid_text_page_is_valid(&p,"Folder","é"));
 p.count=2;
 assert(!rfid_text_page_is_valid(&p,NULL,"A.rfid"));
 assert(rfid_text_page_is_valid(&p,"","A.rfid"));
 strcpy(p.names[1],"á.rfid");
 assert(rfid_text_page_is_valid(&p,NULL,"A.rfid"));
 p.count=1;p.is_folder[0]=true;
 strcpy(p.names[0],"assets");
 assert(!rfid_text_page_is_valid(&p,"",""));
 assert(!rfid_text_page_is_valid(&p,"Box",""));
 strcpy(p.names[0],"Assets");
 assert(rfid_text_page_is_valid(&p,"Box",""));
 strcpy(p.names[0],"assets.rfid");p.is_folder[0]=false;
 assert(rfid_text_page_is_valid(&p,NULL,""));
 strcpy(p.names[0],"Z.rfid");p.count=3;
 memset(p.names[2],'Z',sizeof(p.names[2]));
 assert(!rfid_text_page_is_valid(&p,"",""));
}
static void folder_checks(const rfid_protocol_record_t *record){
 rfid_protocol_record_t copy={0},changed=*record;
 rfid_file_page_t page={0};
 char name[RFID_FILE_NAME_SIZE],limit[RFID_FILE_NAME_SIZE+1];
 const char *invalid[]={NULL,"/","..","../B","folder/../B","a//b","a/","./a","a/.",
  "a/.hidden",".hidden","  a","a ","a.","a\\b","x:0","a?b","a*b","\x1b","\xc0\x80","x/\x7f"};
 for(size_t i=0;i<sizeof(invalid)/sizeof(*invalid);i++){
  assert(rfid_file_check_folder(invalid[i],NULL)==ESP_ERR_INVALID_ARG);
  assert(rfid_file_load_in(invalid[i],"a.rfid",&copy)==ESP_ERR_INVALID_ARG&&!copy.length);
  assert(rfid_file_browse(invalid[i],"",NULL,&page)==ESP_ERR_INVALID_ARG&&!page.count&&!locks);
 }
 memset(limit,'F',sizeof(limit));limit[RFID_FILE_NAME_SIZE]=0;
 assert(rfid_file_check_folder(limit,"")==ESP_ERR_INVALID_ARG);
 limit[RFID_FILE_NAME_SIZE-1]=0;
 assert(!rfid_file_check_folder(limit,""));
 assert(!rfid_file_check_folder("Folder/A"," cursor.rfid"));
 assert(rfid_file_check_folder("Folder","next/entry")==ESP_ERR_INVALID_ARG);
 assert(rfid_file_entry_folder(NULL,name,sizeof(name))==ESP_ERR_INVALID_ARG&&!*name);
 assert(rfid_file_entry_folder("B",NULL,1)==ESP_ERR_INVALID_ARG);
 assert(rfid_file_entry_folder("B",name,1)==ESP_ERR_INVALID_SIZE&&!*name);
 assert(rfid_file_entry_folder("../A",name,sizeof(name))==ESP_ERR_INVALID_ARG&&!*name);
 assert(!rfid_file_entry_folder("",name,sizeof(name))&&!*name);
 strcpy(name,"Box/Child");
 assert(!rfid_file_entry_folder(name,name,sizeof(name))&&!strcmp(name,"Box/Child"));
 strcpy(name,"../Box");
 assert(rfid_file_entry_folder(name,name,sizeof(name))==ESP_ERR_INVALID_ARG&&!*name);
 memset(name,'Z',sizeof(name));
 assert(rfid_file_entry_folder(name,name,sizeof(name))==ESP_ERR_INVALID_ARG&&!*name);
#if defined(CONFIG_FATFS_API_ENCODING_ANSI_OEM)
 assert(!rfid_file_entry_folder("Caf\x82/B",name,sizeof(name))&&!strcmp(name,"Café/B"));
 assert(rfid_file_check_folder("日本","")==ESP_ERR_NOT_SUPPORTED);
 assert(rfid_file_check_folder("Lab","日本")==ESP_ERR_NOT_SUPPORTED);
#else
 assert(!rfid_file_entry_folder("Café/B",name,sizeof(name))&&!strcmp(name,"Café/B"));
#endif
 // A misplaced library root must never redirect any operation outside it.
 assert(!rename("./rfid","./other")&&!symlink("other","./rfid"));
 assert(rfid_file_browse("","",NULL,&page)==ESP_ERR_INVALID_STATE&&!locks&&!page.count);
 assert(rfid_file_list("",&page)==ESP_ERR_INVALID_STATE&&!locks&&!page.count);
 assert(rfid_file_load("a.rfid",&copy)==ESP_ERR_INVALID_STATE&&!locks&&!copy.length);
 assert(rfid_file_edit("a.rfid",record)==ESP_ERR_INVALID_STATE&&!locks);
 assert(rfid_file_rename("a.rfid","moved.rfid")==ESP_ERR_INVALID_STATE&&!locks);
 assert(rfid_file_delete("a.rfid")==ESP_ERR_INVALID_STATE&&!locks);
 assert(rfid_file_save("new.rfid",record)==ESP_ERR_INVALID_STATE&&!locks);
 assert(rfid_file_save_report("new.txt","data")==ESP_ERR_INVALID_STATE&&!locks);
 assert(rfid_file_check_report_destination("new.txt")==ESP_ERR_INVALID_STATE&&!locks);
 assert(!unlink("./rfid"));
 assert(rfid_file_check_report_destination("new.txt")==ESP_OK&&!locks&&access("./rfid",F_OK));
 assert(rfid_file_browse("missing","",NULL,&page)==ESP_ERR_NOT_FOUND&&!locks);
 assert(!rfid_file_browse("","",NULL,&page)&&!page.count&&!locks);
 assert(!rename("./other","./rfid"));
 assert(rfid_file_browse("missing","",NULL,&page)==ESP_ERR_NOT_FOUND&&!locks);
 assert(rfid_file_browse("a.rfid","",NULL,&page)==ESP_ERR_INVALID_STATE&&!locks);
 assert(!mkdir("./rfid/Box",0700)&&!mkdir("./rfid/Box/A",0700));
 assert(!mkdir("./rfid/Box/.hidden",0700)&&!mkdir("./rfid/Box/assets",0700));
 assert(!symlink("A","./rfid/Box/link"));
 assert(rfid_file_save_in("Box/link","a.rfid",record)==ESP_ERR_INVALID_STATE&&!locks);
 assert(rfid_file_browse("Box/link","",NULL,&page)==ESP_ERR_INVALID_STATE&&!locks);
 assert(rfid_file_save_in("Box/A","../a.rfid",record)==ESP_ERR_INVALID_ARG);
 assert(rfid_file_save_in("Box/missing","a.rfid",record)==ESP_ERR_NOT_FOUND&&!locks);
 assert(!rfid_file_save("Item.RfId",record));
 assert(rfid_file_entry_name("Item.RFID",name,sizeof(name))==ESP_OK&&!strcmp(name,"Item.RFID"));
 assert(!rfid_file_list("",&page)&&page.count==1&&!strcmp(page.names[0],"a.rfid"));
 assert(!rfid_file_browse("","",NULL,&page)&&page.count==3);
 assert(!strcmp(page.names[0],"Box")&&page.is_folder[0]);
 assert(!strcmp(page.names[1],"Item.RfId")&&!page.is_folder[1]&&!page.is_folder[2]);
 unsigned reads_before=read_calls;
 assert(rfid_file_locate("Box","assets",NULL,&page)==ESP_ERR_NOT_FOUND&&!locks);
 assert(rfid_file_locate("","item.rfid",NULL,&page)==ESP_ERR_NOT_FOUND&&!allocations);
 assert(!rfid_file_locate("Box","A",NULL,&page)&&page.count==1&&page.is_folder[0]);
 assert(!rfid_file_locate("","Item.RfId",NULL,&page)&&page.position==1&&page.count==3);
 assert(!strcmp(page.names[0],"Box")&&!page.cursor[0]&&read_calls==reads_before);
 char too_deep[]="./rfid/Box/QQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQ";
 assert(strlen(too_deep+sizeof("./rfid/")-1)==RFID_FILE_NAME_SIZE&&!mkdir(too_deep,0700));
 assert(!rfid_file_browse(page.names[0],"",NULL,&page)&&page.count==1);
 assert(!rmdir(too_deep));
 assert(page.is_folder[0]&&!strcmp(page.names[0],"A"));
 assert(!rfid_file_delete("Item.RfId"));
 assert(!rfid_file_save_in("Box/A","a.rfid",record));
 assert(rfid_file_save_in("Box/A","a.rfid",record)==ESP_ERR_NOT_ALLOWED);
 assert(!rfid_file_browse("Box","",NULL,&page)&&page.count==1&&page.is_folder[0]);
 assert(!strcmp(page.names[0],"A"));
 assert(!rfid_file_browse("Box",page.names[0],NULL,&page)&&!page.count);
 assert(!rfid_file_browse("Box/A","",NULL,&page)&&page.count==1&&!page.is_folder[0]);
 assert(!strcmp(page.names[0],"a.rfid"));
 assert(rfid_file_browse("Box","A/B",NULL,&page)==ESP_ERR_INVALID_ARG&&!page.count);
 assert(rfid_file_browse("Box",NULL,NULL,&page)==ESP_ERR_INVALID_ARG);
 assert(rfid_file_browse("Box","",NULL,NULL)==ESP_ERR_INVALID_ARG);
 changed.data[0]^=1;
 assert(!rfid_file_edit_in("Box/A","a.rfid",&changed));
 assert(!rfid_file_rename_in("Box/A","a.rfid","b.rfid"));
 assert(!rfid_file_load_in("Box/A","b.rfid",&copy)&&!memcmp(copy.data,changed.data,5));
 assert(!rfid_file_load("a.rfid",&copy)&&!memcmp(record->data,copy.data,5));
 assert(!rfid_file_delete_in("Box/A","b.rfid"));
 assert(!unlink("./rfid/Box/link")&&!rmdir("./rfid/Box/A")&&!rmdir("./rfid/Box/.hidden"));
 assert(!rmdir("./rfid/Box/assets")&&!rmdir("./rfid/Box")&&!locks&&!allocations);
}
static void organization_checks(void){
 const char *bad[]={NULL,"/","../A","A/B/","ASSETS","Lab/Assets/A",".Temp","A//B"," A","A. "};
 for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++){
  assert(rfid_file_create_folder(bad[i])==ESP_ERR_INVALID_ARG);
  assert(rfid_file_move("","a.rfid",bad[i])==ESP_ERR_INVALID_ARG);
  assert(rfid_file_move(bad[i],"a.rfid","Box")==ESP_ERR_INVALID_ARG);
 }
 assert(rfid_file_create_folder("")==ESP_ERR_INVALID_ARG);
 assert(rfid_file_move("BOX","A.raw","Box")==ESP_ERR_INVALID_ARG);
 assert(rfid_file_move("","A.txt","Box")==ESP_ERR_INVALID_ARG);
 assert(rfid_file_move("","../A.rfid","Box")==ESP_ERR_INVALID_ARG);
 assert(rfid_file_create_folder("Missing/Child")==ESP_ERR_NOT_FOUND);
 assert(rfid_file_move("","a.rfid","Missing")==ESP_ERR_NOT_FOUND);
 assert(rfid_file_create_folder("a.rfid")==RFID_FILE_ERR_NAME_IN_USE);
 assert(rfid_file_create_folder("a.rfid/Child")==ESP_ERR_INVALID_STATE);
 assert(rfid_file_move("","a.rfid","a.rfid")==ESP_ERR_INVALID_STATE);
 mounted=false;assert(rfid_file_create_folder("Box")==ESP_ERR_INVALID_STATE);mounted=true;
 denied=true;assert(rfid_file_move("","a.rfid","Box")==ESP_ERR_INVALID_STATE);denied=false;
 fail_stat=true;assert(rfid_file_create_folder("Box")==ESP_FAIL);fail_stat=false;
 assert(!rfid_file_create_folder("Box"));
 assert(rfid_file_create_folder("Box")==RFID_FILE_ERR_NAME_IN_USE);
 assert(!rfid_file_create_folder("Box/A")&&!symlink("A","./rfid/Box/alias"));
 assert(rfid_file_create_folder("Box/alias/Hidden")==ESP_ERR_INVALID_STATE);
 assert(rfid_file_move("","a.rfid","Box/alias")==ESP_ERR_INVALID_STATE);
 assert(rfid_file_move("Box/alias","a.rfid","")==ESP_ERR_INVALID_STATE);
 assert(rfid_file_move("Box","a.rfid","")==ESP_ERR_NOT_FOUND);
 assert(!mkdir("./rfid/Box/dir.rfid",0700));
 assert(rfid_file_move("Box","dir.rfid","")==ESP_ERR_INVALID_ARG);
 assert(!rmdir("./rfid/Box/dir.rfid"));
 unsigned reads=read_calls;
 failure=8;assert(rfid_file_move("","a.rfid","Box")==ESP_FAIL);failure=0;
 failure=10;assert(rfid_file_move("","a.rfid","Box")==RFID_FILE_ERR_NAME_IN_USE);failure=0;
 assert(!access("./rfid/a.rfid",F_OK)&&access("./rfid/Box/a.rfid",F_OK));
 assert(!rfid_file_move("","a.rfid","Box/A"));
 assert(access("./rfid/a.rfid",F_OK)&&!access("./rfid/Box/A/a.rfid",F_OK));
 FILE *f=fopen("./rfid/a.rfid","wb");assert(f&&fputs("keep",f)>=0&&!fclose(f));
 assert(rfid_file_move("Box/A","a.rfid","")==RFID_FILE_ERR_NAME_IN_USE);
 char kept[5]={0};f=fopen("./rfid/a.rfid","rb");assert(f&&fread(kept,1,4,f)==4&&!fclose(f));
 assert(!strcmp(kept,"keep")&&!unlink("./rfid/a.rfid"));
 assert(!rfid_file_move("Box/A","a.rfid",""));
 f=fopen("./rfid/Box/Demo.RAW","wb");assert(f&&fputs("opaque",f)>=0&&!fclose(f));
 assert(!rfid_file_move("Box","Demo.RAW","Box/A")&&!unlink("./rfid/Box/A/Demo.RAW"));
 assert(!unlink("./rfid/Box/alias")&&!rmdir("./rfid/Box/A")&&!rmdir("./rfid/Box"));
 assert(reads==read_calls&&!locks&&!allocations);
}
static rfid_file_favorites_t favorites;
static int favorite(rfid_favorite_action_t action,unsigned page,const char *folder,const char *name){
 rfid_file_favorite_query_t query={action,page};
 memset(&favorites,0xaa,sizeof(favorites));
 int error=rfid_file_favorites(&query,folder,name,NULL,&favorites);
 assert(!locks&&!allocations);
 if(!error)assert(rfid_text_favorites_are_valid(&favorites,&query,folder,name));
 else assert(!favorites.paths.count&&!favorites.position&&!favorites.total&&!favorites.paths.has_more);
 return error;
}
static void check_index(const char *text){
 FILE *file=fopen(FAVORITE_INDEX,"rb");assert(file);
 char buffer[RFID_FAVORITES_BUFFER_SIZE]={0};
 assert(fread(buffer,1,sizeof(buffer),file)==strlen(text)&&!ferror(file)&&!fclose(file));
 assert(!strcmp(buffer,text)&&access(FAVORITE_INDEX ".tmp",F_OK)&&access(FAVORITE_INDEX ".bak",F_OK));
}
static unsigned pin_boundaries;
static bool cancel_before_pin_write(uint32_t scanned){
 assert(locks==1);
 return !scanned&&++pin_boundaries==2;
}
static void favorite_checks(void){
 const char *upper="ÄÅÆÇÉÑÖÜΣΦ",*lower="äåæçéñöüσφ";
 assert(rfid_text_names_equal(upper,lower)&&rfid_text_names_equal(lower,upper));
 assert(rfid_text_names_equal("Café/X.RFID","CAFÉ/x.rfid"));
 assert(!rfid_text_names_equal(NULL,lower)&&!rfid_text_names_equal(upper,NULL));
 assert(!rfid_text_names_equal("a","aa")&&!rfid_text_names_equal("é","e"));
 assert(!rfid_text_names_equal("Æ","Ä")&&!rfid_text_names_equal("ß","SS"));
 assert(!rfid_text_names_equal("Ü","Y")&&!rfid_text_names_equal("🌎","🌍"));
 assert(!rfid_text_move_is_valid("Café","A.raw","CAFÉ"));
 assert(!rfid_text_raw_rename_is_valid("Lab","Ö.raw","ö.RAW"));
 char unterminated[RFID_FILE_NAME_SIZE];
 memset(unterminated,'x',sizeof(unterminated));
 assert(!rfid_text_names_equal(unterminated,unterminated));
 assert(!rfid_text_names_equal("",unterminated));
 assert(!favorite(RFID_FAVORITE_LIST,0,"","")&&!favorites.total);
 assert(favorite(RFID_FAVORITE_LIST,1,"","")==ESP_ERR_NOT_FOUND);
 assert(favorite(RFID_FAVORITE_LIST,8,"","")==ESP_ERR_INVALID_ARG);
 assert(favorite(RFID_FAVORITE_LIST,0,"Box","")==ESP_ERR_INVALID_ARG);
 assert(favorite(RFID_FAVORITE_COUNT,0,"","")==ESP_ERR_INVALID_ARG);
 assert(favorite(RFID_FAVORITE_PIN,1,"","a.rfid")==ESP_ERR_INVALID_ARG);
 assert(favorite(RFID_FAVORITE_PIN,0,"ASSETS","a.rfid")==ESP_ERR_INVALID_ARG);
 assert(favorite(RFID_FAVORITE_PIN,0,"","../a.rfid")==ESP_ERR_INVALID_ARG);
 assert(favorite(RFID_FAVORITE_PIN,0,"","gone.raw")==ESP_ERR_NOT_FOUND);
 assert(favorite(RFID_FAVORITE_UNPIN,0,"","a.rfid")==ESP_ERR_NOT_FOUND);
 assert(!symlink("a.rfid",FAVORITE_INDEX));
 assert(favorite(RFID_FAVORITE_PIN,0,"","a.rfid")==ESP_ERR_INVALID_RESPONSE);
 assert(!unlink(FAVORITE_INDEX)&&!symlink("a.rfid",FAVORITE_INDEX ".tmp"));
 assert(favorite(RFID_FAVORITE_PIN,0,"","a.rfid")==ESP_ERR_INVALID_RESPONSE);
 assert(!unlink(FAVORITE_INDEX ".tmp")&&!symlink("a.rfid","./rfid/A.raw"));
 assert(favorite(RFID_FAVORITE_PIN,0,"","A.raw")==ESP_ERR_INVALID_ARG);
 assert(!unlink("./rfid/A.raw"));
 const rfid_file_favorite_query_t pin={RFID_FAVORITE_PIN,0};
 open_dir_error=EIO;
 assert(favorite(RFID_FAVORITE_PIN,0,"","a.rfid")==ESP_FAIL);
 open_dir_error=ENOENT;
 assert(favorite(RFID_FAVORITE_PIN,0,"","a.rfid")==ESP_ERR_NOT_FOUND);
 open_dir_error=0;fail_close_dir=true;
 assert(favorite(RFID_FAVORITE_PIN,0,"","a.rfid")==ESP_FAIL);
 fail_close_dir=false;
 generated_entries=108;served_entries=0;
 assert(rfid_file_favorites(&pin,"","file0000.rfid",cancel_page,&favorites)==ESP_ERR_NOT_FINISHED);
 assert(served_entries==71&&!locks&&!allocations&&!favorites.total);
 served_entries=0;fail_read_dir=true;
 assert(favorite(RFID_FAVORITE_PIN,0,"","file0000.rfid")==ESP_FAIL);
 fail_read_dir=false;served_entries=0;
 assert(favorite(RFID_FAVORITE_PIN,0,"","Unknown.rfid")==ESP_ERR_NOT_FOUND);
 generated_entries=RFID_FILE_SCAN_MAX+1;served_entries=0;
 assert(favorite(RFID_FAVORITE_PIN,0,"","file0000.rfid")==ESP_ERR_INVALID_SIZE);
 assert(served_entries==RFID_FILE_SCAN_MAX+1);
 generated_entries=served_entries=pin_boundaries=0;
 assert(rfid_file_favorites(&pin,"","a.rfid",cancel_before_pin_write,&favorites)==ESP_ERR_NOT_FINISHED);
 assert(pin_boundaries==2&&!locks&&!allocations&&!favorites.total&&!favorites.paths.count);
 assert(access(FAVORITE_INDEX,F_OK)&&access(FAVORITE_INDEX ".tmp",F_OK));
 fail_alloc=true;assert(favorite(RFID_FAVORITE_PIN,0,"","a.rfid")==ESP_ERR_NO_MEM);fail_alloc=false;
 denied=true;assert(favorite(RFID_FAVORITE_LIST,0,"","")==ESP_ERR_INVALID_STATE);denied=false;
 for(int i=2;i<=9;i++){
  if(i==6||i==7)continue;
  failure=i;assert(favorite(RFID_FAVORITE_PIN,0,"","a.rfid")!=ESP_OK);failure=0;
  assert(access(FAVORITE_INDEX,F_OK)&&access(FAVORITE_INDEX ".tmp",F_OK));
 }
 assert(!favorite(RFID_FAVORITE_PIN,0,"","a.rfid")&&favorites.total==1&&!favorites.position);
 check_index(RFID_FAVORITES_HEADER "a.rfid\n");
 FILE *old=fopen(FAVORITE_INDEX,"wb");
 assert(old&&fputs(RFID_FAVORITES_HEADER "A.RFID\n",old)>=0&&!fclose(old));
 pin_boundaries=0;
 assert(rfid_file_favorites(&pin,"","a.rfid",cancel_before_pin_write,&favorites)==ESP_ERR_NOT_FINISHED);
 check_index(RFID_FAVORITES_HEADER "A.RFID\n");
 assert(!favorite(RFID_FAVORITE_PIN,0,"","a.rfid")&&favorites.total==1&&!favorites.position);
 check_index(RFID_FAVORITES_HEADER "a.rfid\n");
 unsigned writes=rename_calls;
 assert(!favorite(RFID_FAVORITE_PIN,0,"","a.rfid")&&favorites.total==1&&writes==rename_calls);
 assert(favorite(RFID_FAVORITE_UP,0,"","a.rfid")==ESP_ERR_NOT_ALLOWED);
 assert(favorite(RFID_FAVORITE_DOWN,0,"","a.rfid")==ESP_ERR_NOT_ALLOWED);
 assert(favorite(RFID_FAVORITE_UNPIN,0,"","Gone.raw")==ESP_ERR_NOT_FOUND);
 fail_alloc=true;assert(favorite(RFID_FAVORITE_LIST,0,"","")==ESP_ERR_NO_MEM);fail_alloc=false;
 short_read=true;assert(favorite(RFID_FAVORITE_LIST,0,"","")==ESP_FAIL);short_read=false;
 for(int i=2;i<=9;i++){
  if(i==7)continue;
  failure=i;assert(favorite(RFID_FAVORITE_UNPIN,0,"","a.rfid")!=ESP_OK);failure=0;
  check_index(RFID_FAVORITES_HEADER "a.rfid\n");
 }
 assert(!rfid_file_create_folder("Lab"));
 failure=11;assert(rfid_file_move("","a.rfid","Lab")==ESP_FAIL);failure=0;
 check_index(RFID_FAVORITES_HEADER "a.rfid\n");assert(!access("./rfid/a.rfid",F_OK));
 assert(!rfid_file_move("","a.rfid","Lab"));
 check_index(RFID_FAVORITES_HEADER "Lab/a.rfid\n");
 assert(!rfid_file_rename_in("Lab","a.rfid","B.rfid"));
 check_index(RFID_FAVORITES_HEADER "Lab/B.rfid\n");
 failure=12;assert(rfid_file_delete_in("Lab","B.rfid")==ESP_FAIL);failure=0;
 check_index(RFID_FAVORITES_HEADER "Lab/B.rfid\n");
 assert(!rfid_file_rename_in("Lab","B.rfid","a.rfid")&&!rfid_file_move("Lab","a.rfid",""));
 check_index(RFID_FAVORITES_HEADER "a.rfid\n");
 assert(!rmdir("./rfid/Lab")&&!favorite(RFID_FAVORITE_UNPIN,0,"","A.RFID")&&!favorites.total);
 check_index(RFID_FAVORITES_HEADER);assert(!unlink(FAVORITE_INDEX));
}
static void raw_change_checks(void){
 const char *invalid[]={"",".raw","../A.raw","A/.raw","A.rfid","A.raw.tmp"," leading.raw","assets"};
 for(unsigned i=0;i<sizeof(invalid)/sizeof(*invalid);i++){
  assert(rfid_file_raw_rename("",invalid[i],"B.raw")==ESP_ERR_INVALID_ARG);
  assert(rfid_file_raw_rename("","A.raw",invalid[i])==ESP_ERR_INVALID_ARG);
  assert(rfid_file_raw_delete("",invalid[i])==ESP_ERR_INVALID_ARG);
 }
 assert(rfid_file_raw_rename("","A.raw","a.RAW")==ESP_ERR_INVALID_ARG);
 assert(rfid_file_raw_rename("ASSETS","A.raw","B.raw")==ESP_ERR_INVALID_ARG);
 assert(rfid_file_raw_delete("Box/Assets","A.raw")==ESP_ERR_INVALID_ARG);
 assert(rfid_file_raw_delete("","Missing.raw")==ESP_ERR_NOT_FOUND);
 assert(rfid_file_raw_rename("","Missing.raw","B.raw")==ESP_ERR_NOT_FOUND);
 assert(!mkdir("./rfid/Box",0700)&&!mkdir("./rfid/Box/F.raw",0700));
 assert(rfid_file_raw_delete("Box","F.raw")==ESP_ERR_INVALID_ARG);
 assert(!rmdir("./rfid/Box/F.raw")&&!symlink("../a.rfid","./rfid/Box/F.raw"));
 assert(rfid_file_raw_rename("Box","F.raw","G.raw")==ESP_ERR_INVALID_ARG);
 assert(rfid_file_raw_delete("Box","F.raw")==ESP_ERR_INVALID_ARG);
 assert(!unlink("./rfid/Box/F.raw"));
 const char *source="./rfid/Box/F.raw",*dest="./rfid/Box/Renamed.RAW";
 FILE *file=fopen(source,"wb");assert(file&&fputs("untouched",file)>=0&&!fclose(file));
 file=fopen(dest,"wb");assert(file&&fputs("existing",file)>=0&&!fclose(file));
 assert(rfid_file_raw_rename("Box","F.raw","Renamed.RAW")==RFID_FILE_ERR_NAME_IN_USE);
 char kept[16]={0};file=fopen(dest,"rb");assert(file&&fgets(kept,sizeof(kept),file)&&!fclose(file));
 assert(!strcmp(kept,"existing")&&!unlink(dest));
 denied=true;assert(rfid_file_raw_delete("Box","F.raw")==ESP_ERR_INVALID_STATE);denied=false;
 unsigned before=read_calls;
 assert(!rfid_file_raw_rename("Box","F.raw","Renamed.RAW"));
 assert(!rfid_file_raw_rename("Box","Renamed.RAW","F.raw")&&before==read_calls);
 assert(!favorite(RFID_FAVORITE_PIN,0,"Box","F.raw"));
 failure=11;assert(rfid_file_raw_rename("Box","F.raw","Renamed.RAW")==ESP_FAIL);failure=0;
 check_index(RFID_FAVORITES_HEADER "Box/F.raw\n");
 failure=12;assert(rfid_file_raw_delete("Box","F.raw")==ESP_FAIL);failure=0;
 check_index(RFID_FAVORITES_HEADER "Box/F.raw\n");
 fail_alloc=true;assert(rfid_file_raw_delete("Box","F.raw")==ESP_ERR_NO_MEM);fail_alloc=false;
 assert(!access(source,F_OK)&&access(dest,F_OK));
 assert(!rfid_file_raw_rename("Box","F.raw","Renamed.RAW"));
 check_index(RFID_FAVORITES_HEADER "Box/Renamed.RAW\n");
 file=fopen(dest,"rb");assert(file&&fgets(kept,sizeof(kept),file)&&!fclose(file));
 assert(!strcmp(kept,"untouched")&&access(source,F_OK));
 assert(!rfid_file_raw_delete("Box","Renamed.RAW")&&access(dest,F_OK));
 check_index(RFID_FAVORITES_HEADER);
 assert(!unlink(FAVORITE_INDEX)&&!rmdir("./rfid/Box")&&!locks&&!allocations);
}
static void favorite_edge_checks(void){
 const char *bad[]={"","Unknown\n","Highboy RFID favorites 2\n",RFID_FAVORITES_HEADER "\n",
  RFID_FAVORITES_HEADER "/a.rfid\n",RFID_FAVORITES_HEADER "Box//a.rfid\n",
  RFID_FAVORITES_HEADER "a.rfid",RFID_FAVORITES_HEADER "a.rfid\nA.RFID\n",
  RFID_FAVORITES_HEADER "../a.raw\n",RFID_FAVORITES_HEADER "Assets/b.rfid\n",
  RFID_FAVORITES_HEADER "a.txt\n",RFID_FAVORITES_HEADER "a.raw\n\x7f.raw\n"};
 for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++){
  FILE *f=fopen(FAVORITE_INDEX,"wb");assert(f&&fputs(bad[i],f)>=0&&!fclose(f));
  assert(favorite(RFID_FAVORITE_LIST,0,"","")==ESP_ERR_INVALID_RESPONSE);
  assert(rfid_file_rename("a.rfid","x.rfid")==ESP_ERR_INVALID_RESPONSE);
  check_index(bad[i]);assert(!access("./rfid/a.rfid",F_OK)&&!unlink(FAVORITE_INDEX));
 }
 FILE *f=fopen(FAVORITE_INDEX,"wb");assert(f&&fputs(RFID_FAVORITES_HEADER,f)>=0);
 assert(fwrite("a.raw\0\n",1,7,f)==7&&!fclose(f));
 assert(favorite(RFID_FAVORITE_LIST,0,"","")==ESP_ERR_INVALID_RESPONSE&&!unlink(FAVORITE_INDEX));
 char folder[64],names[32][64],path[160];
 memset(folder,'Z',63);folder[63]=0;assert(!rfid_file_create_folder(folder));
 for(unsigned i=0;i<32;i++){
  assert(snprintf(names[i],64,"%059u.raw",i)==63);
  snprintf(path,sizeof(path),"./rfid/%s/%s",folder,names[i]);
  f=fopen(path,"wb");assert(f&&!fclose(f));
  assert(!favorite(RFID_FAVORITE_PIN,0,folder,names[i])&&favorites.position==i);
  assert(favorites.total==i+1&&!favorites.paths.has_more);
 }
 struct stat info;assert(!stat(FAVORITE_INDEX,&info)&&info.st_size==RFID_FAVORITES_BUFFER_SIZE-1);
 assert(favorite(RFID_FAVORITE_PIN,0,"","a.rfid")==ESP_ERR_INVALID_SIZE);
 assert(!favorite(RFID_FAVORITE_LIST,7,"","")&&favorites.position==28&&favorites.paths.count==4);
 assert(!favorite(RFID_FAVORITE_UP,0,folder,names[4])&&favorites.position==3&&favorites.paths.has_more);
 assert(!favorite(RFID_FAVORITE_DOWN,0,folder,names[4])&&favorites.position==4);
 assert(!favorite(RFID_FAVORITE_LIST,0,"","")&&favorites.paths.has_more);
 assert(!strcmp(favorites.paths.entries[3].name,names[3]));
 f=fopen(FAVORITE_INDEX,"ab");assert(f&&fputc('X',f)=='X'&&!fclose(f));
 assert(favorite(RFID_FAVORITE_LIST,0,"","")==ESP_ERR_INVALID_RESPONSE);
 assert(!truncate(FAVORITE_INDEX,RFID_FAVORITES_BUFFER_SIZE-1));
 for(unsigned i=0;i<32;i++){
  snprintf(path,sizeof(path),"./rfid/%s/%s",folder,names[i]);assert(!unlink(path));
 }
 snprintf(path,sizeof(path),"./rfid/%s",folder);assert(!rmdir(path));
 assert(!favorite(RFID_FAVORITE_LIST,0,"","")&&favorites.total==32);
 for(unsigned i=0;i<32;i++){
  assert(!favorite(RFID_FAVORITE_UNPIN,0,folder,names[i])&&favorites.total==31-i);
 }
 check_index(RFID_FAVORITES_HEADER);
 assert(!unlink(FAVORITE_INDEX)&&!locks&&!allocations);
}
static void search_checks(void){
 rfid_file_paths_t page={0};
 const char *invalid[]={NULL,"","A/B","A\\B","?","*","a\x7f","a\x1b","\xC2"};
 for(unsigned i=0;i<sizeof(invalid)/sizeof(*invalid);i++){
  assert(rfid_file_search(invalid[i],"","",false,NULL,&page)==ESP_ERR_INVALID_ARG&&!page.count);
 }
 assert(!rfid_text_matches("abc",NULL)&&!rfid_text_matches(NULL,"x"));
 assert(rfid_text_matches("Café.RfId","aFé.r")&&!rfid_text_matches("Café.RfId","AFÉ"));
 assert(!rfid_text_search_is_valid("x",NULL,"")&&!rfid_text_search_is_valid("x","",NULL));
 assert(!rfid_text_search_is_valid("x","assets","x.raw"));
 assert(!rfid_text_search_is_valid("x","Box/assets/A","x.raw"));
 assert(!rfid_text_search_is_valid("x","../Box","x.raw"));
 assert(!rfid_text_search_is_valid("x","Box","")&&!rfid_text_search_is_valid("x","","y.rfid"));
 assert(rfid_file_search("x","","",false,NULL,NULL)==ESP_ERR_INVALID_ARG);
 assert(rfid_file_search("x","","",false,NULL,&page)==ESP_OK&&!page.count&&!page.has_more);
 const char *folders[]={"./rfid/Box","./rfid/Box/A","./rfid/Box/assets","./rfid/.hidden",
                        "./rfid/Other","./rfid/EmptySample.rfid"};
 for(unsigned i=0;i<sizeof(folders)/sizeof(*folders);i++)assert(!mkdir(folders[i],0700));
 const char *files[]={"./rfid/Sample.rfID","./rfid/Box/Sample.rfid","./rfid/Box/A/Test-sAMple.raw",
   "./rfid/Other/Sample.rfid","./rfid/Other/oldSAMPLE.RAW","./rfid/Box/.sample.raw",
   "./rfid/Box/assets/Sample.rfid","./rfid/.hidden/Sample.rfid","./rfid/sample.txt"};
 for(unsigned i=0;i<sizeof(files)/sizeof(*files);i++){
  FILE *file=fopen(files[i],"wb");assert(file&&!fclose(file));
 }
 assert(!symlink("Box","./rfid/Z")&&!symlink("a.rfid","./rfid/sample-link.rfid"));
 unsigned reads=read_calls;
 assert(!rfid_file_search("aMp","","",false,NULL,&page)&&page.count==4&&page.has_more);
 assert(rfid_text_results_are_valid(&page,"amp","","",false));
 assert(!rfid_text_results_are_valid(&page,"nomatch","","",false));
 assert(!rfid_text_results_are_valid(&page,"amp","Box","Sample.rfid",false));
 assert(!*page.entries[0].folder&&!strcmp(page.entries[0].name,"Sample.rfID"));
 assert(!strcmp(page.entries[1].folder,"Box")&&!strcmp(page.entries[1].name,"Sample.rfid"));
 assert(!strcmp(page.entries[2].folder,"Box/A")&&!strcmp(page.entries[2].name,"Test-sAMple.raw"));
 assert(!strcmp(page.entries[3].folder,"Other")&&!strcmp(page.entries[3].name,"Sample.rfid"));
 for(unsigned i=0;i<7;i++){
  rfid_file_paths_t bad=page;
  if(i==0)bad.count=5;
  if(i==1)bad.count=3;
  if(i==2)bad.entries[2]=bad.entries[0];
  if(i==3)memset(bad.entries[3].folder,'Z',64);
  if(i==4)strcpy(bad.entries[1].name,"X.txt");
  if(i==5)strcpy(bad.entries[1].folder,"Box/assets");
  if(i==6)bad.entries[2]=bad.entries[1];
  assert(!rfid_text_results_are_valid(&bad,"amp","","",false));
 }
 assert(!rfid_file_search("aMp",page.entries[3].folder,page.entries[3].name,false,NULL,&page));
 assert(page.count==1&&!page.has_more&&!strcmp(page.entries[0].name,"oldSAMPLE.RAW"));
 assert(!rfid_file_search("aMp",page.entries[0].folder,page.entries[0].name,false,NULL,&page)&&!page.count);
 assert(!rfid_file_search(".RaW","","",false,NULL,&page)&&page.count==2&&!page.has_more);
 assert(!locks&&!allocations&&read_calls==reads);
 fail_alloc=true;assert(rfid_file_search("A","","",false,NULL,&page)==ESP_ERR_NO_MEM);fail_alloc=false;
 fail_pending=true;assert(rfid_file_search("A","","",false,NULL,&page)==ESP_ERR_NO_MEM);fail_pending=false;
 denied=true;assert(rfid_file_search("A","","",false,NULL,&page)==ESP_ERR_INVALID_STATE);denied=false;
 fail_close_dir=true;assert(rfid_file_search("A","","",false,NULL,&page)==ESP_FAIL);fail_close_dir=false;
 open_dir_error=EIO;assert(rfid_file_search("A","","",false,NULL,&page)==ESP_FAIL);open_dir_error=0;
 assert(!page.count&&!page.has_more&&!locks&&!allocations);
 assert(!unlink("./rfid/sample-link.rfid")&&!unlink("./rfid/Z"));
 for(unsigned i=0;i<sizeof(files)/sizeof(*files);i++)assert(!unlink(files[i]));
 for(unsigned i=sizeof(folders)/sizeof(*folders);i>0;i--)assert(!rmdir(folders[i-1]));
 generated_entries=4096;served_entries=0;
 assert(!rfid_file_search("FiLe40","","",false,NULL,&page)&&page.count==4&&page.has_more);
 assert(!strcmp(page.entries[0].name,"file4000.rfid")&&!strcmp(page.entries[3].name,"file4003.rfid"));
 generated_entries=4097;served_entries=0;
 assert(rfid_file_search("FiLe","","",false,NULL,&page)==ESP_ERR_INVALID_SIZE&&!page.count);
 served_entries=0;fail_read_dir=true;
 assert(rfid_file_search("FiLe","","",false,NULL,&page)==ESP_FAIL&&!page.count);
 served_entries=0;fail_read_dir=false;
 assert(rfid_file_search("FiLe","","",false,cancel_page,&page)==ESP_ERR_NOT_FINISHED&&!page.count);
 assert(served_entries==71&&!allocations&&!locks);
 generated_entries=3;served_entries=0;accented=true;
 assert(!rfid_file_search("Fé","","",false,NULL,&page)&&page.count==1);
 assert(!strcmp(page.entries[0].name,"Café.rfid"));
 generated_entries=served_entries=0;accented=false;
}
static void file_information_checks(void){
 const char *path="./rfid/Box/Sample.RFID", *name="Sample.RFID";
 char report[RFID_PROTOCOL_REPORT_SIZE];
 assert(rfid_file_describe("",NULL,false,report)==ESP_ERR_INVALID_ARG&&!report[0]);
 assert(rfid_file_describe("",name,false,NULL)==ESP_ERR_INVALID_ARG);
 assert(rfid_file_describe("",name,false,report)==ESP_ERR_NOT_FOUND&&!report[0]);
 assert(rfid_file_describe("../X",name,false,report)==ESP_ERR_INVALID_ARG&&!report[0]);
 assert(rfid_file_describe("","../X.raw",false,report)==ESP_ERR_INVALID_ARG&&!report[0]);
 assert(rfid_file_describe("","A.txt",false,report)==ESP_ERR_INVALID_ARG&&!report[0]);
 assert(!mkdir("./rfid/Box",0700)&&!mkdir(path,0700));
 assert(rfid_file_describe("Box",name,false,report)==ESP_ERR_INVALID_ARG&&!report[0]);
 assert(!rmdir(path)&&!symlink("../a.rfid",path));
 assert(rfid_file_describe("Box",name,false,report)==ESP_ERR_INVALID_ARG&&!report[0]);
 assert(!unlink(path));
 const char *types[]={"EM4100","I40134","Never echo text","EM4100","EM4100","EM4100",
                      "I40134","I40134","I40134","I40134"};
 const char *expected[]={"EM4100","Indala26\nLegacy I40134 converted","Unknown protocol",
                         "Unsupported version","Malformed","Malformed","Legacy I40134\nInvalid length",
                         "Legacy I40134\nInvalid length","Unsupported version","Malformed"};
 const char *details[]={"Version  1\nStored  5 bytes","Version  1\nStored  4 bytes",
                        "Line  2","Line  3","Issue  Invalid hex\nLine  4",
                        "Issue  Embedded NUL\nLine  5",
                        "Issue  Wrong length\nLine  4\nStored  2 bytes\nExpected  3 bytes",
                        "Issue  Wrong length\nLine  4\nStored  5 bytes\nExpected  3 bytes",
                        "Line  3","Issue  Invalid hex\nLine  4"};
 for(unsigned i=0;i<sizeof(types)/sizeof(*types);i++){
  FILE *file=fopen(path,"wb");assert(file);
  int length=fprintf(file,"Filetype: Flipper RFID key\nKey type: %s\nVersion: %u\nData: %s\n",
                     types[i],i==3||i==8?2:1,i==4||i==9?"XX":i==1?"01 02 03":i==6?"01 02":"01 02 03 04 05");
  assert(length>0);
  if(i==5){assert(fputc(0,file)==0);length++;}
  assert(!fclose(file));
  assert(!rfid_file_describe("Box",name,false,report));
  char prefix[120];
  snprintf(prefix,sizeof(prefix),"RFID  %s\nSize  %d bytes\nModified\n",expected[i],length);
  assert(!strncmp(report,prefix,strlen(prefix))&&strcspn(report+strlen(prefix),"\n")==19);
  assert(!strcmp(report+strlen(prefix)+20,details[i]));
  assert(!strstr(report,"Data")&&!strstr(report,"Never echo")&&!strstr(report,"01 02"));
  assert(!locks&&!allocations);
  const rfid_file_problem_code_t problems[]={RFID_FILE_PROBLEM_NONE,RFID_FILE_PROBLEM_NONE,
   RFID_FILE_PROBLEM_PROTOCOL,RFID_FILE_PROBLEM_VERSION,RFID_FILE_PROBLEM_SYNTAX,
   RFID_FILE_PROBLEM_NUL,RFID_FILE_PROBLEM_LEGACY_LENGTH,RFID_FILE_PROBLEM_LEGACY_LENGTH,
   RFID_FILE_PROBLEM_VERSION,RFID_FILE_PROBLEM_SYNTAX};
  const unsigned lines[]={0,0,2,3,4,5,4,4,3,4};
  const int expected_error=(!i||i==1)?ESP_OK:(i<4||i==8)?ESP_ERR_NOT_SUPPORTED:ESP_ERR_INVALID_RESPONSE;
  rfid_file_problem_t problem={.code=RFID_FILE_PROBLEM_COUNT,.line=999};
  rfid_protocol_record_t original={0};
  unsigned reads=read_calls;
  assert(rfid_file_load_checked("Box",name,&original,&problem)==expected_error);
  assert(read_calls==reads+1&&problem.code==problems[i]&&problem.line==lines[i]);
  if(!i||i==1){
   if (!i) assert(original.length==5&&original.data[4]==5);
   else assert(original.protocol==RFID_PROTOCOL_INDALA26&&original.length==4&&
               original.data[0]==1&&original.data[1]==2&&original.data[2]==3&&original.data[3]==0);
  }else{
   assert(!original.length);
   for(size_t k=0;k<sizeof(original.data);k++)assert(!original.data[k]);
   original=(rfid_protocol_record_t){.protocol=0,.length=5};
   problem=(rfid_file_problem_t){.code=RFID_FILE_PROBLEM_COUNT,.line=999};
   assert(rfid_file_edit_checked("Box",name,&original,&problem)==expected_error);
   assert(problem.code==problems[i]&&problem.line==lines[i]&&!locks&&!allocations);
   failure=6;
   assert(rfid_file_load_checked("Box",name,&original,&problem)==ESP_FAIL);
   assert(!problem.code&&!problem.line&&!original.length);
   failure=0;
  }
  if(i==5){
   rfid_protocol_record_t invalid,replace={.protocol=0,.length=5};
   memset(&invalid,0xff,sizeof(invalid));
   assert(rfid_file_load_in("Box",name,&invalid)==ESP_ERR_INVALID_RESPONSE&&!invalid.length);
   assert(rfid_file_edit_in("Box",name,&replace)==ESP_ERR_INVALID_RESPONSE);
   assert(!rfid_file_describe("Box",name,false,report)&&strstr(report,"Embedded NUL\nLine  5"));
  }
  if(!i){
   rfid_protocol_record_t scratch;
   memset(&scratch,0xff,sizeof(scratch));
   rfid_file_inspection_t inspection={0};
   assert(vfs_sdcard_try_acquire());
   assert(!read_record(path,&scratch,&inspection));
   assert(inspection.format&&!strcmp(inspection.format,"EM4100")&&!inspection.issue);
   assert(!inspection.position&&inspection.stored==5&&!inspection.expected);
   vfs_sdcard_release();
   assert(!scratch.length);
   for(size_t j=0;j<sizeof(scratch.data);j++)assert(!scratch.data[j]);
  }
 }
 for(size_t i=0;i<4;i++){
  FILE *file=fopen(path,"wb");assert(file);
  assert(fputs("Filetype: Flipper RFID key\nVersion: 1\nData:",file)>=0);
  for(size_t j=0;j<RFID_PROTOCOL_DATA_MAX+1U;j++)assert(fputs(" 00",file)>=0);
  if(i==1)assert(fputs(" ZZ",file)>=0);
  if(i==2)assert(fputs("\nData: 00",file)>=0);
  assert(fprintf(file,"\nKey type: %s\n#",i==3?"EM4100":"I40134")>0);
  long used=ftell(file);assert(used>0&&used<RFID_FILE_TEXT_MAX);
  for(long j=used;j<RFID_FILE_TEXT_MAX;j++)assert(fputc('x',file)=='x');
  assert(!fclose(file));
  assert(!rfid_file_describe("Box",name,false,report));
  assert(strstr(report,i?"RFID  Malformed\n":"RFID  Legacy I40134\nInvalid length\n"));
  const char *detail[]={"Line  3\nStored  33 bytes\nExpected  3 bytes","Invalid hex\nLine  3",
                        "Duplicate payload\nLine  4","Line  3\nStored  33 bytes\nExpected  5 bytes"};
  assert(strstr(report,detail[i]));
  assert(strstr(report,"Size  512 bytes")&&!strstr(report,"00 00")&&!strstr(report,"xxx"));
  rfid_protocol_record_t out;
  memset(&out,0xff,sizeof(out));
  assert(rfid_file_load_in("Box",name,&out)==ESP_ERR_INVALID_RESPONSE&&!out.length&&!out.data[0]);
  rfid_file_problem_t problem={0};
  assert(rfid_file_load_checked("Box",name,&out,&problem)==ESP_ERR_INVALID_RESPONSE);
  assert(problem.code==(i==3?RFID_FILE_PROBLEM_LENGTH:i?RFID_FILE_PROBLEM_SYNTAX:
                        RFID_FILE_PROBLEM_LEGACY_LENGTH));
  assert(problem.line==(i==2?4:3)&&!out.length&&!out.data[0]);
  assert(!locks&&!allocations);
 }
 const char *cases[][2]={
  {"# private\n\nprivate","Missing colon\nLine  3"},
  {"# private\r\n\r\nprivate: private\r\n","Unknown field\nLine  3"},
  {"Filetype: private","Bad file type\nLine  1"},
  {"Filetype: Flipper RFID key\nFiletype: private","Duplicate file type\nLine  2"},
  {"Version: 01","Bad version\nLine  1"},{"Version: 1p","Bad version\nLine  1"},
  {"Version: 1\n# private\nVersion: 2","Duplicate version\nLine  3"},
  {"Key type:\t","Bad key type\nLine  1"},
  {"Key type: EM4100\nKey type: private","Duplicate key type\nLine  2"},
  {"Data: 0","Invalid hex\nLine  1"},{"Data: 00p","Invalid hex\nLine  1"},
  {"# private","Missing file type"},{"Filetype: Flipper RFID key","Missing version"},
  {"Filetype: Flipper RFID key\nVersion: 1","Missing key type"},
  {"Filetype: Flipper RFID key\nVersion: 1\nKey type: private","Missing payload"},
  {"Data:\t\nFiletype: Flipper RFID key\nVersion: 1\nKey type: EM4100","Empty payload\nLine  1"},
  {"# private\r\n\r\nData: AA BB\r\nFiletype: Flipper RFID key\r\nVersion: 1\r\nKey type: EM4100",
   "Wrong length\nLine  3\nStored  2 bytes\nExpected  5 bytes"},
 };
 for(size_t i=0;i<sizeof(cases)/sizeof(*cases);i++){
  FILE *file=fopen(path,"wb");assert(file&&fputs(cases[i][0],file)>=0&&!fclose(file));
  assert(!rfid_file_describe("Box",name,false,report));
  const char *detail=strstr(report,"\nIssue  ");
  assert(detail&&!strcmp(detail+strlen("\nIssue  "),cases[i][1]));
  assert(!strstr(report,"private")&&!strstr(report,"AA BB")&&!locks&&!allocations);
  rfid_file_problem_t problem={0};rfid_protocol_record_t out;
  assert(rfid_file_load_checked("Box",name,&out,&problem)==ESP_ERR_INVALID_RESPONSE&&!out.length);
  assert(problem.code==RFID_FILE_PROBLEM_SYNTAX||problem.code==RFID_FILE_PROBLEM_LENGTH);
  const char *line=strstr(detail,"Line  ");
  assert(problem.line==(line?atoi(line+strlen("Line  ")):0));
 }
 FILE *limit_file=fopen(path,"wb");assert(limit_file);
 for(unsigned i=1;i<RFID_FILE_TEXT_MAX;i++)assert(fputc('\n',limit_file)=='\n');
 assert(fputc(0,limit_file)==0&&!fclose(limit_file));
 assert(!rfid_file_describe("Box",name,false,report)&&strstr(report,"Embedded NUL\nLine  512"));
 fail_alloc=true;assert(rfid_file_describe("Box",name,false,report)==ESP_ERR_NO_MEM&&!report[0]);fail_alloc=false;
 short_read=true;assert(rfid_file_describe("Box",name,false,report)==ESP_FAIL&&!report[0]);short_read=false;
 failure=6;assert(rfid_file_describe("Box",name,false,report)==ESP_FAIL&&!report[0]);failure=0;
 denied=true;assert(rfid_file_describe("Box",name,false,report)==ESP_ERR_INVALID_STATE&&!report[0]);denied=false;
 mounted=false;assert(rfid_file_describe("Box",name,false,report)==ESP_ERR_INVALID_STATE&&!report[0]);mounted=true;
 fail_stat=true;assert(rfid_file_describe("Box",name,false,report)==ESP_FAIL&&!report[0]);fail_stat=false;
 unsigned reads=read_calls;
 assert(!truncate(path,RFID_FILE_TEXT_MAX+1));
 assert(!rfid_file_describe("Box",name,false,report)&&strstr(report,"Over size limit"));
 assert(!truncate(path,0));
 assert(!rfid_file_describe("Box",name,false,report)&&strstr(report,"Empty\nSize  0 bytes"));
 assert(!unlink(path)&&!rmdir("./rfid/Box")&&reads==read_calls&&!locks&&!allocations);
}
static bool cancel_raw(uint32_t chunks){
 assert(locks==1);
 return chunks==1;
}
static uint32_t raw_previous,raw_callbacks;
static bool raw_progress(uint32_t chunks,const rfid_file_raw_progress_t *progress){
 assert(locks==1&&progress->issue==RFID_RAW_ISSUE_NONE&&progress->offset<=progress->size);
 assert(chunks==raw_callbacks&&progress->offset>raw_previous);
 raw_callbacks++;raw_previous=progress->offset;
 return false;
}
static bool cancel_raw_scan(uint32_t chunks,const rfid_file_raw_progress_t *progress){
 assert(progress->size>progress->offset&&progress->offset>=24&&!progress->issue);
 return cancel_raw(chunks);
}
static void files_path_checks(void){
 bool archive=true;char path[256],utf8[256];
 assert(!rfid_file_relative_path(NULL,&archive)&&!archive);
 assert(!rfid_file_relative_path("./lfrfid-old",NULL)&&!rfid_file_relative_path("./rfid-other/Box",NULL));
 assert(!rfid_file_relative_path("x/rfid",NULL)&&!rfid_file_relative_path("./",NULL));
 assert(!strcmp(rfid_file_relative_path("./LFrFiD/Box",&archive),"Box")&&archive);
 assert(!*rfid_file_relative_path("./Rfid",&archive)&&!archive);
 assert(!*rfid_file_relative_path("./lfrfid/",NULL));
 assert(rfid_file_path_to_vfs(NULL,1)==ESP_ERR_INVALID_ARG);
 strcpy(path,"./rfid/A");assert(rfid_file_path_to_vfs(path,strlen(path))==ESP_ERR_INVALID_ARG);
 assert(rfid_file_from_vfs("",NULL,0)==ESP_ERR_INVALID_ARG);
 assert(rfid_file_from_vfs(NULL,utf8,sizeof(utf8))==ESP_ERR_INVALID_ARG&&!utf8[0]);
 assert(rfid_file_from_vfs(path,path,sizeof(path))==ESP_ERR_INVALID_ARG);
 assert(rfid_file_from_vfs("abcd",utf8,4)==ESP_ERR_INVALID_SIZE&&!utf8[0]);
 assert(rfid_file_from_vfs("A\\B",utf8,5)==ESP_ERR_INVALID_ARG&&!utf8[0]);
 const char *bad[]={"./other/A","./rfid//X","./lfrfid/A//B","./rfid/../entry","./rfid/.",
                    "./rfid/B\xC0\xAF","./rfid/\xED\xA0\x80","./rfid/A\xC2","./lfrfid/\xF4\x90\x80\x80"};
 for(size_t i=0;i<sizeof(bad)/sizeof(*bad);i++){
  strcpy(path,bad[i]);assert(rfid_file_path_to_vfs(path,sizeof(path))==ESP_ERR_INVALID_ARG);
 }
 strcpy(path,"./rfid/Café/Ç──.raw");
 assert(!rfid_file_path_to_vfs(path,sizeof(path)));
#if defined(CONFIG_FATFS_API_ENCODING_ANSI_OEM)
 assert(!strcmp(path,"./rfid/Caf\x82/\x80\xC4\xC4.raw"));
#else
 assert(!strcmp(path,"./rfid/Café/Ç──.raw"));
#endif
 assert(!rfid_file_from_vfs(path,utf8,sizeof(utf8))&&!strcmp(utf8,"./rfid/Café/Ç──.raw"));
 strcpy(path,"./rfid/日本.rfid");
#if defined(CONFIG_FATFS_API_ENCODING_ANSI_OEM)
 assert(rfid_file_path_to_vfs(path,sizeof(path))==ESP_ERR_NOT_SUPPORTED);
#else
 assert(!rfid_file_path_to_vfs(path,sizeof(path)));
#endif
}
static void files_transfer_checks(void){
 uint8_t request[512]={0},out[1024];uint16_t length=0;
#if defined(CONFIG_FATFS_API_ENCODING_ANSI_OEM)
 // macOS POSIX paths require UTF-8. The in-memory FatFS suite exercises OEM directory I/O.
 const char *folder="./lfrfid/Box",*name="Bench.raw",*path="./lfrfid/Box/Bench.raw";
#else
 const char *folder="./lfrfid/Café",*name="Ç──.raw",*path="./lfrfid/Café/Ç──.raw";
#endif
 assert(!mkdir("./lfrfid",0700));
 memcpy(request,folder,strlen(folder));
 assert(!host_files_handle(SPI_ID_FILE_MKDIR,request,strlen(folder),out,sizeof(out),&length));
 assert(!host_files_handle(SPI_ID_FILE_STAT,request,strlen(folder),out,sizeof(out),&length));
 assert(length==6&&out[0]==1&&out[1]==1);
 memset(request,0,sizeof(request));request[4]=1;request[5]=strlen(path);
 memcpy(request+7,path,strlen(path));memcpy(request+7+strlen(path),"abc",3);
 assert(!host_files_handle(SPI_ID_FILE_WRITE,request,10+strlen(path),out,sizeof(out),&length));
 assert(length==4&&out[0]==3);
 memset(request,0,sizeof(request));request[4]=3;memcpy(request+6,path,strlen(path));
 assert(!host_files_handle(SPI_ID_FILE_READ,request,6+strlen(path),out,sizeof(out),&length));
 assert(length==3&&!memcmp(out,"abc",3));
 memset(request,0,sizeof(request));request[0]=1;memcpy(request+5,folder,strlen(folder));
 size_t exact=9+strlen(name);
 assert(host_files_handle(SPI_ID_FILE_LIST,request,5+strlen(folder),out,exact-1,&length)==SPI_STATUS_INVALID_ARG&&!length);
 assert(!host_files_handle(SPI_ID_FILE_LIST,request,5+strlen(folder),out,exact,&length));
 assert(length==exact&&!out[0]&&out[1]==1&&!out[2]&&!out[3]&&out[4]==3);
 assert(out[8]==strlen(name)&&!memcmp(out+9,name,strlen(name)));
 request[1]=1;
 assert(!host_files_handle(SPI_ID_FILE_LIST,request,5+strlen(folder),out,sizeof(out),&length));
 assert(length==3&&!out[0]&&!out[1]&&!out[2]);
 const char *bad="./lfrfid/Caf\x82/test.raw";
 assert(host_files_handle(SPI_ID_FILE_STAT,(const uint8_t*)bad,strlen(bad),out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG&&!length);
 assert(!host_files_handle(SPI_ID_FILE_DELETE,(const uint8_t*)path,strlen(path),out,sizeof(out),&length));
 assert(!host_files_handle(SPI_ID_FILE_DELETE,(const uint8_t*)folder,strlen(folder),out,sizeof(out),&length));
#if defined(CONFIG_FATFS_API_ENCODING_ANSI_OEM)
 char large[128]="./lfrfid/";
 memset(large+9,0xC4,86);large[95]=0;
 char text[256];
 assert(rfid_file_from_vfs(large+9,text,sizeof(text))==ESP_ERR_INVALID_SIZE&&!text[0]);
 large[94]=0;assert(!rfid_file_from_vfs(large+9,text,sizeof(text))&&strlen(text)==255);
#endif
 assert(!rmdir("./lfrfid"));
}
static void archive_checks(void){
 const char *root=RFID_FILE_ARCHIVE_DIRECTORY,*path="./lfrfid/a.rfid";
 char report[RFID_PROTOCOL_REPORT_SIZE];
 unsigned created=mkdir_calls,removed=unlink_calls,moved=rename_calls;
 assert(!rfid_file_describe("","a.rfid",false,report)&&strstr(report,"EM4100"));
 assert(rfid_file_describe("","a.rfid",true,report)==ESP_ERR_NOT_FOUND&&!report[0]);
 rfid_file_paths_t page;
 assert(rfid_file_search(".","","",true,NULL,&page)==ESP_ERR_NOT_FOUND&&!page.count);
 assert(access(root,F_OK)&&!symlink("rfid",root));
 assert(rfid_file_search(".","","",true,NULL,&page)==ESP_ERR_INVALID_STATE&&!page.count);
 assert(rfid_file_describe("","a.rfid",true,report)==ESP_ERR_INVALID_STATE&&!report[0]);
 assert(!unlink(root)&&!mkdir(root,0700)&&!mkdir("./lfrfid/Box",0700));
 assert(!symlink("../rfid","./lfrfid/Shunt"));
 assert(rfid_file_describe("Shunt","a.rfid",true,report)==ESP_ERR_INVALID_STATE);
 assert(!symlink("../rfid/a.rfid",path));
 assert(rfid_file_describe("","a.rfid",true,report)==ESP_ERR_INVALID_ARG&&!report[0]);
 assert(!unlink(path));
 const char *bad[]={NULL,"..","../rfid","/rfid","X//Y","X/","Box/.hide","Assets","X/ASSETS/Y"};
 for(size_t i=0;i<sizeof(bad)/sizeof(*bad);i++){
  assert(rfid_file_describe(bad[i],"a.rfid",true,report)==ESP_ERR_INVALID_ARG&&!report[0]);
  assert(rfid_file_analyze_raw(bad[i],"a.raw",true,NULL,report)==ESP_ERR_INVALID_ARG&&!report[0]);
 }
 const char content[]="Filetype: Flipper RFID key\nVersion: 1\nKey type: I40134\nData: 09 07 05\n";
 FILE *file=fopen(path,"wb");
 assert(file&&fwrite(content,1,sizeof(content)-1,file)==sizeof(content)-1&&!fclose(file));
 assert(!rfid_file_describe("","a.rfid",true,report)&&strstr(report,"Indala26\nLegacy I40134 converted"));
 assert(!strstr(report,"09 07")&&!strstr(report,"Data:"));
 assert(!rfid_file_describe("","a.rfid",false,report)&&strstr(report,"EM4100"));
 file=fopen(path,"rb");char copy[sizeof(content)];
 assert(file&&fread(copy,1,sizeof(copy),file)==sizeof(content)-1&&!fclose(file));
 assert(!memcmp(content,copy,sizeof(content)-1));
 const uint8_t raw[]={0x52,0x49,0x46,0x4c,1,0,0,0,0,0x24,0xf4,0x47,0,0,0,0x3f,0,8,0,0,
                      4,0,0,0,1,4,3,4,4,0,0,0,0,2,5,4};
 file=fopen("./lfrfid/Box/Sample.raw","wb");
 assert(file&&fwrite(raw,1,sizeof(raw),file)==sizeof(raw)&&!fclose(file));
 assert(!rfid_file_describe("Box","Sample.raw",true,report)&&strstr(report,"Body  Not checked"));
 assert(!mkdir("./lfrfid/Box/ASSETS",0700));
 file=fopen("./lfrfid/Box/ASSETS/Private.rfid","wb");assert(file&&!fclose(file));
 assert(!rfid_file_search(".","","",true,NULL,&page)&&page.count==2&&!page.has_more);
 assert(rfid_text_results_are_valid(&page,".","","",true));
 assert(!page.entries[0].folder[0]&&!strcmp(page.entries[0].name,"a.rfid"));
 assert(!strcmp(page.entries[1].folder,"Box")&&!strcmp(page.entries[1].name,"Sample.raw"));
 assert(!rfid_file_search(".","",page.entries[0].name,true,NULL,&page)&&page.count==1);
 assert(!strcmp(page.entries[0].folder,"Box")&&!strcmp(page.entries[0].name,"Sample.raw"));
 assert(!rfid_file_search(".","Box","Sample.raw",true,NULL,&page)&&!page.count);
 assert(!rfid_text_results_are_valid(&page,".","Box/ASSETS","Private.rfid",true));
 assert(rfid_file_search(".","Box/ASSETS","Private.rfid",true,NULL,&page)==ESP_ERR_INVALID_ARG);
 assert(!unlink("./lfrfid/Box/ASSETS/Private.rfid")&&!rmdir("./lfrfid/Box/ASSETS"));
 fail_pending=true;
 assert(rfid_file_search(".","","",true,NULL,&page)==ESP_ERR_NO_MEM&&!page.count);
 fail_pending=false;
 generated_entries=128;served_entries=0;
 assert(!rfid_file_search(".","","file0095.rfid",true,NULL,&page)&&page.count==4&&page.has_more);
 assert(!strcmp(page.entries[0].name,"file0096.rfid")&&!strcmp(page.entries[3].name,"file0099.rfid"));
 served_entries=0;
 assert(rfid_file_search(".","","",true,cancel_page,&page)==ESP_ERR_NOT_FINISHED&&!page.count);
 assert(served_entries==71&&!allocations&&!locks);
 generated_entries=served_entries=0;
 rfid_file_raw_scan_t scan={.is_cancelled=cancel_raw_scan};
 assert(rfid_file_analyze_raw("Box","Sample.raw",true,&scan,report)==ESP_ERR_NOT_FINISHED&&!report[0]);
 scan.is_cancelled=NULL;
 assert(!rfid_file_analyze_raw("Box","Sample.raw",true,&scan,report)&&strstr(report,"Pairs  4"));
 assert(scan.progress.size==sizeof(raw)&&scan.progress.offset==sizeof(raw)&&!scan.progress.issue);
 assert(rfid_file_analyze_raw("Box","Sample.raw",false,&scan,report)==ESP_ERR_NOT_FOUND&&!report[0]);
 assert(!scan.progress.size&&!scan.progress.offset&&!scan.progress.issue);
 denied=true;assert(rfid_file_describe("","a.rfid",true,report)==ESP_ERR_INVALID_STATE);denied=false;
 assert(!unlink(path)&&!unlink("./lfrfid/Shunt")&&!unlink("./lfrfid/Box/Sample.raw"));
 assert(!rmdir("./lfrfid/Box")&&!rmdir(root));
 assert(created==mkdir_calls&&removed==unlink_calls&&moved==rename_calls&&!locks&&!allocations);
}
static unsigned pair_injection,pair_ask,pair_psk;
static bool observe_pair(uint32_t chunks,const rfid_file_raw_progress_t *progress){
 assert(locks==1&&allocations==1&&progress->size>=progress->offset&&!progress->issue);
 if(progress->part==RFID_RAW_PART_ASK){
  assert(!pair_psk&&pair_ask++==chunks);
  if(progress->size==progress->offset){
   if(pair_injection==1)return true;
   if(pair_injection==2)fail_alloc=true;
   if(pair_injection==3)short_read=true;
  }
 }else{
  assert(progress->part==RFID_RAW_PART_PSK&&pair_ask==2&&pair_psk++==chunks);
  if(pair_injection==4)failure=6;
  if(pair_injection==5&&chunks==0)return true;
  if(pair_injection==6&&progress->offset==progress->size)return true;
 }
 return false;
}
static void raw_pair_checks(void){
 const char *invalid[]={NULL,"",".ask.raw","../A.psk.raw","A.raw","A.PS.raw","A.raw.ask","A.ask.raw.tmp",
                        "A.ask.raw/","A.ask.rfid","A.psk.rawx","A.psk.raw ","A.askXraw",".A.psk.raw"};
 char name[RFID_FILE_NAME_SIZE],report[RFID_PROTOCOL_REPORT_SIZE];
 rfid_file_raw_scan_t scan={.is_pair=true};
 const unsigned before=leases;
 for(size_t i=0;i<sizeof(invalid)/sizeof(*invalid);i++){
  assert(!rfid_text_raw_part(invalid[i]));
  assert(rfid_text_raw_part_name(invalid[i],RFID_RAW_PART_PSK,name)==ESP_ERR_INVALID_ARG&&!name[0]);
  assert(rfid_file_analyze_raw("",invalid[i],false,&scan,report)==ESP_ERR_INVALID_ARG&&!report[0]);
 }
 assert(leases==before);
 assert(rfid_text_raw_part("A.Café.AsK.rAW")==RFID_RAW_PART_ASK);
 assert(!rfid_text_raw_part_name("A.Café.AsK.rAW",RFID_RAW_PART_PSK,name));
 assert(!strcmp(name,"A.Café.psk.raw"));
 assert(rfid_text_raw_part("A.PsK.RaW")==RFID_RAW_PART_PSK);
 assert(!rfid_text_raw_part_name("A.PsK.RaW",RFID_RAW_PART_PSK,name)&&!strcmp(name,"A.PsK.RaW"));
 assert(!rfid_text_raw_part_name(name,RFID_RAW_PART_ASK,name)&&!strcmp(name,"A.ask.raw"));
 assert(rfid_text_raw_part_name("A.ask.raw",RFID_RAW_PART_PSK,NULL)==ESP_ERR_INVALID_ARG);
 for(unsigned i=0;i<2;i++)
  assert(rfid_text_raw_part_name("A.ask.raw",i?RFID_RAW_PART_COUNT:RFID_RAW_PART_NONE,name)==ESP_ERR_INVALID_ARG&&!name[0]);
 char limit[RFID_FILE_NAME_SIZE+1];
 memset(limit,'x',sizeof(limit));strcpy(limit+sizeof(limit)-sizeof(".psk.raw"),".psk.raw");
 assert(!rfid_text_raw_part(limit));
 assert(!rfid_text_raw_part_name(limit+1,RFID_RAW_PART_ASK,name)&&strlen(name)==63);
 const char *ask="./rfid/Box/Sample.ask.raw",*psk="./rfid/Box/Sample.psk.raw";
 const char *selected="Sample.psk.raw";
 uint8_t data[]={0x52,0x49,0x46,0x4c,1,0,0,0,0,0x24,0xf4,0x47,0,0,0,0x3f,0,8,0,0,
                 4,0,0,0,1,4,3,4,4,0,0,0,0,2,5,4};
 assert(!mkdir("./rfid/Box",0700));
 assert(rfid_file_analyze_raw("Box",selected,false,&scan,report)==ESP_ERR_NOT_FOUND);
 assert(scan.progress.part==RFID_RAW_PART_ASK&&!scan.progress.size&&!report[0]);
 FILE *file=fopen(ask,"wb");assert(file&&fwrite(data,1,28,file)==28&&!fclose(file));
 assert(rfid_file_analyze_raw("Box",selected,false,&scan,report)==ESP_ERR_NOT_FOUND);
 assert(scan.progress.part==RFID_RAW_PART_PSK&&!scan.progress.size&&!report[0]);
 assert(!symlink("Sample.ask.raw",psk));
 assert(rfid_file_analyze_raw("Box",selected,false,&scan,report)==ESP_ERR_INVALID_ARG);
 assert(scan.progress.part==RFID_RAW_PART_PSK&&!report[0]&&!unlink(psk));
 for(unsigned n=0;n<=sizeof(data);n++){
  if(n==28)continue;
  file=fopen(psk,"wb");assert(file&&fwrite(data,1,n,file)==n&&!fclose(file));
  unsigned last=leases;
  int expected=n==sizeof(data)?ESP_OK:n?ESP_ERR_INVALID_RESPONSE:ESP_ERR_INVALID_SIZE;
  assert(rfid_file_analyze_raw("Box","Sample.ask.raw",false,&scan,report)==expected);
  assert(leases==last+1&&!locks&&!allocations&&scan.progress.part==RFID_RAW_PART_PSK);
  assert(scan.progress.size==n&&scan.progress.offset==n);
  assert(!!report[0]==!expected);
 }
 const char *expected="ASK (.ask.raw)\nCarrier  125000 Hz\nDuty  50.0%\nBlocks  1\nPairs  2\nWarnings  0\n"
                      "Valid high  4 us\nValid total  8 us\nHigh share  50.0%\n"
                      "PSK (.psk.raw)\nCarrier  125000 Hz\nDuty  50.0%\nBlocks  2\nPairs  4\nWarnings  2\n"
                      "Valid high  4 us\nValid total  8 us\nHigh share  50.0%";
 assert(!strcmp(report,expected)&&rfid_text_report_is_valid(report));
 scan.is_cancelled=observe_pair;
 int errors[]={ESP_OK,ESP_ERR_NOT_FINISHED,ESP_ERR_NO_MEM,ESP_FAIL,ESP_FAIL,
               ESP_ERR_NOT_FINISHED,ESP_ERR_NOT_FINISHED,ESP_OK};
 for(unsigned i=0;i<sizeof(errors)/sizeof(*errors);i++){
  pair_injection=i;pair_ask=pair_psk=0;
  unsigned last=leases;
  assert(rfid_file_analyze_raw("Box",selected,false,&scan,report)==errors[i]);
  assert(leases==last+1&&!locks&&!allocations&&pair_ask==2);
  assert(errors[i]?!report[0]:!strcmp(report,expected)&&pair_psk==3);
  assert(scan.progress.part==(errors[i]==ESP_ERR_NOT_FINISHED?RFID_RAW_PART_NONE:RFID_RAW_PART_PSK));
  if(errors[i])assert(!scan.progress.size&&!scan.progress.offset&&!scan.progress.issue);
  fail_alloc=short_read=false;failure=0;
 }
 scan.is_cancelled=NULL;
 assert(!mkdir("./lfrfid",0700)&&!mkdir("./lfrfid/Box",0700));
 assert(!rename(psk,"./lfrfid/Box/Sample.psk.raw"));
 for(unsigned archive=0;archive<=1;archive++){
  assert(rfid_file_analyze_raw("Box",selected,archive,&scan,report)==ESP_ERR_NOT_FOUND&&!report[0]);
  assert(scan.progress.part==(archive?RFID_RAW_PART_ASK:RFID_RAW_PART_PSK));
 }
 assert(!rename(ask,"./lfrfid/Box/Sample.ask.raw"));
 assert(!rfid_file_analyze_raw("Box",selected,true,&scan,report)&&!strcmp(report,expected));
 assert(!truncate("./lfrfid/Box/Sample.ask.raw",12));
 assert(rfid_file_analyze_raw("Box",selected,true,&scan,report)==ESP_ERR_INVALID_RESPONSE&&!report[0]);
 assert(scan.progress.part==RFID_RAW_PART_ASK&&scan.progress.issue==RFID_RAW_ISSUE_SHORT_HEADER);
 assert(!unlink("./lfrfid/Box/Sample.ask.raw")&&!unlink("./lfrfid/Box/Sample.psk.raw"));
 assert(!rmdir("./lfrfid/Box")&&!rmdir("./lfrfid")&&!rmdir("./rfid/Box")&&!locks&&!allocations);
}
static void raw_file_checks(void){
 rfid_file_raw_scan_t scan={0},interrupted={.is_cancelled=cancel_raw_scan};
 assert(!rfid_text_raw_issue(RFID_RAW_ISSUE_NONE)&&!rfid_text_raw_issue(RFID_RAW_ISSUE_COUNT));
 assert(!rfid_text_raw_issue((rfid_file_raw_issue_t)-1));
 for(unsigned i=1;i<RFID_RAW_ISSUE_COUNT;i++)assert(rfid_text_raw_issue(i)[0]);
 const char *path="./rfid/Test.ask.RAW",*name="Test.ask.RAW";
 uint8_t data[540]={0x52,0x49,0x46,0x4c,1,0,0,0,0,0x24,0xf4,0x47,0,0,0,0x3f,0,8,0,0,
                    4,0,0,0,1,4,3,4,4,0,0,0,0,2,5,4};
 char report[RFID_PROTOCOL_REPORT_SIZE];
 rfid_file_page_t page;
 const char *invalid[]={NULL,"",".raw","../x.raw","/x.raw","x.raw/","x.rfid"," x.raw","x:\x7f.raw"};
 for(size_t i=0;i<sizeof(invalid)/sizeof(*invalid);i++){
  assert(rfid_file_analyze_raw("",invalid[i],false,NULL,report)==ESP_ERR_INVALID_ARG&&!report[0]);
 }
 assert(rfid_file_analyze_raw("../x",name,false,NULL,report)==ESP_ERR_INVALID_ARG);
 assert(rfid_file_analyze_raw("",name,false,NULL,report)==ESP_ERR_NOT_FOUND);
 assert(!mkdir(path,0700));
 assert(rfid_file_analyze_raw("",name,false,NULL,report)==ESP_ERR_INVALID_ARG);
 assert(!rmdir(path));
 for(size_t size=0;size<=36;size++){
  FILE *file=fopen(path,"wb");assert(file&&fwrite(data,1,size,file)==size&&!fclose(file));
  unsigned before=read_calls;
  assert(!rfid_file_describe("",name,false,report));
  assert(strstr(report,!size?"Header  Empty":size<20?"Header  Malformed":"Header  RAW v1"));
  assert(read_calls==before+(size>=20)&&!strstr(report,"Pairs"));
  if(size&&size<20){
   char message[64];
   snprintf(message,sizeof(message),"Issue  Short header\nOffset  %zu bytes",size);
   assert(strstr(report,message)&&!strstr(report,"Carrier"));
  }else if(size>=20){
   assert(strstr(report,"Carrier  125000 Hz\nDuty  50.0%\nBlock limit  2048 bytes"));
   assert(strstr(report,size==20?"Body  Missing":size<26?"Body  Too short":"Body  Not checked"));
  }else assert(!strstr(report,"Body")&&!strstr(report,"Offset"));
  int err=rfid_file_analyze_raw("",name,false,&scan,report);
  if(size==28||size==36)assert(!err&&report[0]);
  else assert(err==(size?ESP_ERR_INVALID_RESPONSE:ESP_ERR_INVALID_SIZE)&&!report[0]);
  assert(scan.progress.size==size&&scan.progress.offset==size);
  if(!size||!err)assert(!scan.progress.issue);
  else if(size<20)assert(scan.progress.issue==RFID_RAW_ISSUE_SHORT_HEADER);
  else if(size==20)assert(scan.progress.issue==RFID_RAW_ISSUE_MISSING_BODY);
  else if(size<24||(size>28&&size<32))assert(scan.progress.issue==RFID_RAW_ISSUE_SHORT_LENGTH);
  else assert(scan.progress.issue==RFID_RAW_ISSUE_SHORT_BLOCK);
  assert(!locks&&!allocations);
 }
 assert(!strcmp(report,"Carrier  125000 Hz\nDuty  50.0%\nBlocks  2\nPairs  4\nWarnings  2\n"
                       "Valid high  4 us\nValid total  8 us\nHigh share  50.0%"));
 assert(!rfid_file_browse_raw("","",NULL,&page)&&page.count==1&&!strcmp(page.names[0],name));
 assert(rfid_text_raw_page_is_valid(&page,"","")&&!rfid_text_page_is_valid(&page,"",""));
 assert(!rfid_text_raw_page_is_valid(&page,NULL,"")&&!rfid_text_raw_page_is_valid(&page,"",name));
 assert(!rfid_file_browse_raw("",name,NULL,&page)&&!page.count);
 unsigned before_locate=read_calls;
 assert(!rfid_file_locate_raw("",name,NULL,&page)&&page.count==1&&!page.position);
 assert(rfid_text_raw_location_is_valid(&page,"",name)&&!rfid_text_location_is_valid(&page,"",name));
 assert(!rfid_text_raw_location_is_valid(&page,NULL,name));
 assert(!rfid_text_raw_location_is_valid(&page,"","test.ask.RAW"));
 assert(rfid_file_locate_raw("","a.rfid",NULL,&page)==ESP_ERR_NOT_FOUND&&!page.count);
 assert(rfid_file_locate_raw("","test.ask.RAW",NULL,&page)==ESP_ERR_NOT_FOUND&&!page.count);
 assert(rfid_file_locate_raw("","",NULL,&page)==ESP_ERR_INVALID_ARG&&!page.count);
 assert(rfid_file_locate_raw("",name,cancel_raw,&page)==ESP_ERR_NOT_FINISHED&&!page.count);
 fail_alloc=true;
 assert(rfid_file_locate_raw("",name,NULL,&page)==ESP_ERR_NO_MEM&&!page.count);
 fail_alloc=false;
 assert(before_locate==read_calls&&!locks&&!allocations);
 assert(!rfid_file_browse("","",NULL,&page)&&page.count==1&&!strcmp(page.names[0],"a.rfid"));
 assert(!rfid_text_raw_page_is_valid(&page,"",""));
 assert(rfid_file_analyze_raw("",name,false,&interrupted,report)==ESP_ERR_NOT_FINISHED&&!report[0]);
 assert(!interrupted.progress.size&&!interrupted.progress.offset&&!interrupted.progress.issue);
 fail_alloc=true;assert(rfid_file_analyze_raw("",name,false,&scan,report)==ESP_ERR_NO_MEM);fail_alloc=false;
 assert(!scan.progress.size&&!scan.progress.offset&&!scan.progress.issue);
 denied=true;assert(rfid_file_analyze_raw("",name,false,NULL,report)==ESP_ERR_INVALID_STATE);denied=false;
 short_read=true;assert(rfid_file_analyze_raw("",name,false,NULL,report)==ESP_FAIL);short_read=false;
 failure=6;assert(rfid_file_analyze_raw("",name,false,NULL,report)==ESP_FAIL&&!report[0]);failure=0;
 failure=6;assert(rfid_file_describe("",name,false,report)==ESP_FAIL&&!report[0]);failure=0;
 short_read=true;assert(rfid_file_describe("",name,false,report)==ESP_FAIL&&!report[0]);short_read=false;
 assert(!locks&&!allocations);
 const unsigned bad[][2]={{0,0},{4,2},{11,0x7f},{15,0xff},{15,0x40},{17,0},{17,9},{20,0},
                           {20,5},{20,255},{27,0x80},{26,0x80}};
 for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++){
  uint8_t saved=data[bad[i][0]];data[bad[i][0]]=bad[i][1];
  FILE *f=fopen(path,"wb");assert(f&&fwrite(data,1,36,f)==36&&!fclose(f));
  assert(!rfid_file_describe("",name,false,report));
  assert(strstr(report,i==1?"Unsupported version":bad[i][0]<20?"Malformed":"RAW v1"));
  const char *issue[]={"Bad signature\nOffset  0 bytes","Bad version\nOffset  4 bytes",
                       "Invalid carrier\nOffset  8 bytes","Invalid duty\nOffset  12 bytes",
                       "Invalid duty\nOffset  12 bytes","Bad block limit\nOffset  16 bytes",
                       "Bad block limit\nOffset  16 bytes"};
  if(bad[i][0]<20)assert(strstr(report,issue[i])&&!strstr(report,"Carrier  ")&&!strstr(report,"Body"));
  else assert(strstr(report,"Body  Not checked")&&!strstr(report,"Issue"));
  int err=rfid_file_analyze_raw("",name,false,&scan,report);
  assert(err==(i==1?ESP_ERR_NOT_SUPPORTED:ESP_ERR_INVALID_RESPONSE)&&!report[0]);
  const rfid_file_raw_issue_t issues[]={
    RFID_RAW_ISSUE_SIGNATURE,RFID_RAW_ISSUE_VERSION,RFID_RAW_ISSUE_CARRIER,
    RFID_RAW_ISSUE_DUTY,RFID_RAW_ISSUE_DUTY,RFID_RAW_ISSUE_BLOCK_LIMIT,RFID_RAW_ISSUE_BLOCK_LIMIT,
    RFID_RAW_ISSUE_BLOCK_LENGTH,RFID_RAW_ISSUE_SHORT_PAIR,RFID_RAW_ISSUE_SHORT_BLOCK,
    RFID_RAW_ISSUE_SHORT_COUNTER,RFID_RAW_ISSUE_SHORT_PAIR};
  const unsigned offsets[]={0,4,8,12,12,16,16,20,29,36,28,28};
  assert(scan.progress.size==36&&scan.progress.issue==issues[i]&&scan.progress.offset==offsets[i]);
  failure=6;assert(rfid_file_analyze_raw("",name,false,&scan,report)==ESP_FAIL&&!report[0]);failure=0;
  assert(!scan.progress.issue&&!scan.progress.size&&!scan.progress.offset);
  data[bad[i][0]]=saved;
 }
 // A multi-byte counter straddles two reads inside a single storage block.
 data[20]=3;data[21]=2;
 memset(data+24,1,511);data[535]=0x80;data[536]=1;data[537]=0;data[538]=1;
 FILE *f=fopen(path,"wb");assert(f&&fwrite(data,1,539,f)==539&&!fclose(f));
 assert(!rfid_file_analyze_raw("",name,false,NULL,report)&&strstr(report,"Pairs  257\nWarnings  1"));
 assert(strstr(report,"Valid high  256 us\nValid total  383 us"));
 assert(rfid_file_analyze_raw("",name,false,&interrupted,report)==ESP_ERR_NOT_FINISHED&&!report[0]);
 assert(!interrupted.progress.size&&!interrupted.progress.offset&&!interrupted.progress.issue);
 data[536]=0;
 f=fopen(path,"wb");assert(f&&fwrite(data,1,539,f)==539&&!fclose(f));
 assert(rfid_file_analyze_raw("",name,false,&scan,report)==ESP_ERR_INVALID_RESPONSE&&!report[0]);
 assert(scan.progress.issue==RFID_RAW_ISSUE_ENCODING&&scan.progress.offset==536&&scan.progress.size==539);
 data[20]=6;data[21]=0;
 memset(data+24,0xff,4);data[28]=0x10;data[29]=1;
 f=fopen(path,"wb");assert(f&&fwrite(data,1,30,f)==30&&!fclose(f));
 assert(rfid_file_analyze_raw("",name,false,&scan,report)==ESP_ERR_INVALID_RESPONSE&&!report[0]);
 assert(scan.progress.issue==RFID_RAW_ISSUE_OVERFLOW&&scan.progress.offset==28&&scan.progress.size==30);
 // Two full-width pairs must not wrap the report's totals or percentage.
 data[20]=20;
 for(unsigned i=24;i<44;i+=5){
  memset(data+i,0xff,4);
  data[i+4]=0x0f;
 }
 f=fopen(path,"wb");assert(f&&fwrite(data,1,44,f)==44&&!fclose(f));
 assert(!rfid_file_analyze_raw("",name,false,NULL,report));
 assert(strstr(report,"Valid high  8589934590 us\nValid total  8589934590 us\nHigh share  100.0%"));
 data[20]=4;
 memset(data+24,0,4);
 f=fopen(path,"wb");assert(f&&fwrite(data,1,28,f)==28&&!fclose(f));
 assert(!rfid_file_analyze_raw("",name,false,NULL,report));
 assert(strstr(report,"Pairs  2\nWarnings  2\nValid high  0 us\nValid total  0 us\nHigh share  Unavailable"));
 // 20-byte header, 2043 full blocks and one shorter block end exactly at 4 MiB.
 uint8_t block[2052];
 memset(block,1,sizeof(block));
 memcpy(block,"\0\x08\0\0",4);
 f=fopen(path,"wb");assert(f&&fwrite(data,1,20,f)==20);
 for(unsigned i=0;i<2043;i++)assert(fwrite(block,1,sizeof(block),f)==sizeof(block));
 memcpy(block,"\xfc\x07\0\0",4);
 assert(fwrite(block,1,2048,f)==2048&&ftell(f)==RFID_FILE_RAW_MAX&&!fclose(f));
 scan.is_cancelled=raw_progress;
 assert(!rfid_file_analyze_raw("",name,false,&scan,report));
 assert(raw_callbacks==2044*4+1&&raw_previous==RFID_FILE_RAW_MAX);
 assert(scan.progress.size==RFID_FILE_RAW_MAX&&scan.progress.offset==scan.progress.size&&!scan.progress.issue);
 assert(strstr(report,"Blocks  2044\nPairs  2093054\nWarnings  0"));
 assert(!truncate(path,RFID_FILE_RAW_MAX+1));
 assert(rfid_file_analyze_raw("",name,false,&scan,report)==ESP_ERR_INVALID_SIZE&&!report[0]);
 assert(!scan.progress.size&&!scan.progress.offset&&!scan.progress.issue);
 assert(!unlink(path)&&!locks&&!allocations);
}
int main(void){
 library_setup_checks();
 result_text_checks();
 rfid_protocol_record_t record={.protocol=0,.length=5,.data={0x58,0,0x85,0x64,2}},out;
 const char *text="Filetype: Flipper RFID key\r\nVersion: 1\r\nKey type: EM4100\r\nData: 58 00 85 64 02\r\n";
 assert(rfid_file_parse(text,strlen(text),&out)==ESP_OK&&memcmp(out.data,record.data,5)==0);
 const char *version[]={"2","1","1","1","01","bad","","1","1","1","1"};
 const char *type[]={"EM4100","I40134","Unknown","EM4100","EM4100","EM4100","EM4100","","Unknown","I40134","I40134"};
 for(size_t i=0;i<sizeof(type)/sizeof(*type);i++){
   char payload[180];
   int n=snprintf(payload,sizeof(payload),"Filetype: Flipper RFID key\nVersion: %s\nKey type: %s\nData: %s\n",
                  version[i],type[i],i==8?"XX":i==1?"00 00 00":i==10?"00 00 00 00":"00 00");
   memset(&out,0xff,sizeof(out));
   esp_err_t expected_error = i == 1 ? ESP_OK : (i < 3 ? ESP_ERR_NOT_SUPPORTED : ESP_ERR_INVALID_RESPONSE);
   assert(rfid_file_parse(payload,n,&out)==expected_error);
   if (i == 1) assert(out.protocol == RFID_PROTOCOL_INDALA26 && out.length == 4 &&
                      out.data[0] == 0 && out.data[1] == 0 && out.data[2] == 0 && out.data[3] == 0);
   if (i != 1) assert(!out.length&&!out.data[0]);
   assert(!allocations);
 }
 for(size_t i=0;i<strlen(text)-2;i++){if(i==strlen(text)-3)continue;assert(rfid_file_parse(text,i,&out)!=ESP_OK);}
 char converted[RFID_FILE_NAME_SIZE];
 assert(rfid_file_entry_name("A.rfid",converted,7)==ESP_OK&&!strcmp(converted,"A.rfid"));
 assert(rfid_file_entry_name("A.rfid",converted,6)==ESP_ERR_INVALID_SIZE&&!*converted);
 assert(!rfid_file_entry_name("A.psk.RAW",converted,10)&&!strcmp(converted,"A.psk.RAW"));
 assert(rfid_file_load(converted,&out)==ESP_ERR_INVALID_ARG);
 assert(rfid_file_save(converted,&record)==ESP_ERR_INVALID_ARG);
 assert(rfid_file_delete(converted)==ESP_ERR_INVALID_ARG);
 assert(rfid_file_entry_name("A.psk.RAW",converted,9)==ESP_ERR_INVALID_SIZE&&!*converted);
 assert(rfid_file_entry_name("A/B.raw",converted,sizeof(converted))==ESP_ERR_INVALID_ARG&&!*converted);
 assert(rfid_file_entry_name(".raw",converted,sizeof(converted))==ESP_ERR_INVALID_ARG&&!*converted);
 assert(rfid_file_entry_name("A.rfid",NULL,7)==ESP_ERR_INVALID_ARG);
 assert(rfid_file_entry_name("A.rfid",converted,0)==ESP_ERR_INVALID_ARG);
 assert(rfid_file_entry_name(NULL,converted,sizeof(converted))==ESP_ERR_INVALID_ARG&&!*converted);
 assert(rfid_file_entry_name("A.txt",converted,sizeof(converted))==ESP_ERR_INVALID_ARG&&!*converted);
 assert(rfid_file_entry_name("../A.rfid",converted,sizeof(converted))==ESP_ERR_INVALID_ARG&&!*converted);
 memset(converted,'X',sizeof(converted));
 assert(rfid_file_entry_name(converted,converted,sizeof(converted))==ESP_ERR_INVALID_ARG&&!*converted);
 const char *bad[]={"../x.rfid","/x.rfid","a/b.rfid","a\\b.rfid",".rfid","x","x:0.rfid","?.rfid","x*.rfid","\xC0\x80.rfid","\xED\xA0\x80.rfid",
  "\xF4\x90\x80\x80.rfid","\xE0\x80\x80.rfid","\xF0\x80\x80\x80.rfid","\xF1.rfid","\xC2.rfid"};
 for(size_t i=0;i<sizeof(bad)/sizeof(*bad);i++){assert(rfid_file_save(bad[i],&record)==ESP_ERR_INVALID_ARG);assert(rfid_file_load(bad[i],&out)==ESP_ERR_INVALID_ARG);assert(rfid_file_delete(bad[i])==ESP_ERR_INVALID_ARG);}
 assert(rfid_file_name_is_valid("á日本🌎.rfid",false));
 assert(rfid_file_name_is_valid("ação.txt",true));
 assert(!rfid_file_name_is_valid("ação.txt",false));
#if defined(CONFIG_FATFS_API_ENCODING_ANSI_OEM)
 char raw[RFID_FILE_NAME_SIZE]={0},utf8[RFID_FILE_NAME_SIZE],path[PATH_SIZE];
 assert(!rfid_file_entry_name("Caf\x82.ask.raw",converted,sizeof(converted))&&!strcmp(converted,"Café.ask.raw"));
 for(unsigned byte=128;byte<=255;byte++){
   raw[0]=(char)byte;strcpy(raw+1,".rfid");
   assert(decode_entry(raw,utf8));
   assert(rfid_file_entry_name(raw,converted,sizeof(converted))==ESP_OK&&!strcmp(utf8,converted));
   assert(rfid_file_check_name(utf8,false)==ESP_OK);
   assert(make_path("",utf8,false,path)==ESP_OK);
   assert(!strcmp(path+sizeof(RFID_FILE_DIRECTORY),raw));
 }
 memset(raw,0x82,29);strcpy(raw+29,".rfid");
 assert(decode_entry(raw,utf8)&&strlen(utf8)==63&&rfid_file_check_name(utf8,false)==ESP_OK);
 raw[29]=(char)0x82;strcpy(raw+30,".rfid");
 assert(!decode_entry(raw,utf8));
 assert(rfid_file_check_name("日本.rfid",false)==ESP_ERR_NOT_SUPPORTED);
 expected_path="./rfid/Caf\x82.rfid";
 assert(rfid_file_save("Café.rfid",&record)==ESP_FAIL&&!expected_path);
 expected_path="./rfid/Caf\x82.txt";
 assert(rfid_file_save_report("Café.txt","data")==ESP_FAIL&&!expected_path);
 assert(rfid_file_save("ação.rfid",&record)==ESP_ERR_NOT_SUPPORTED);
 assert(rfid_file_save_report("日本.txt","data")==ESP_ERR_NOT_SUPPORTED);
 assert(rfid_file_check_report_destination("日本.txt")==ESP_ERR_NOT_SUPPORTED&&!locks);
 assert(rfid_file_load("🌎.rfid",&out)==ESP_ERR_NOT_SUPPORTED&&!out.length);
 assert(rfid_file_delete("日本.rfid")==ESP_ERR_NOT_SUPPORTED);
 assert(rfid_file_rename("Café.rfid","日本.rfid")==ESP_ERR_NOT_SUPPORTED);
#else
 assert(rfid_file_check_name("日本.rfid",false)==ESP_OK);
 expected_path="./rfid/Café.rfid";
 assert(rfid_file_save("Café.rfid",&record)==ESP_FAIL&&!expected_path);
#endif
 assert(!locks&&!allocations);
 fail_alloc=true;assert(rfid_file_parse(text,strlen(text),&out)==ESP_ERR_NO_MEM);assert(rfid_file_save("a.rfid",&record)==ESP_ERR_NO_MEM);fail_alloc=false;
 mounted=false;assert(rfid_file_save("a.rfid",&record)==ESP_ERR_INVALID_STATE&&!locks);mounted=true;denied=true;assert(rfid_file_load("a.rfid",&out)==ESP_ERR_INVALID_STATE&&!locks);denied=false;
 for(failure=1;failure<=5;failure++){
  unsigned before=successes;assert(rfid_file_save("a.rfid",&record)!=ESP_OK);assert(!locks&&!allocations&&successes==before);assert(access("./rfid/a.rfid",F_OK)!=0);
 }
 failure=0;assert(rfid_file_save("a.rfid",&record)==ESP_OK);
 assert(rfid_file_save("a.rfid",&record)==ESP_ERR_NOT_ALLOWED);
 assert(!locks&&!allocations);
 assert(rfid_file_load("a.rfid",&out)==ESP_OK&&!memcmp(record.data,out.data,5));
 file_information_checks();
 files_path_checks();
 files_transfer_checks();
 archive_checks();
 search_checks();
 organization_checks();
 favorite_checks();
 raw_change_checks();
 favorite_edge_checks();
 raw_file_checks();
 raw_pair_checks();
 folder_checks(&record);
 assert(mkdir("./rfid/folder.rfid",0700)==0);
 unsigned reads=read_calls,removals=unlink_calls,moves=rename_calls;
 assert(rfid_file_delete("folder.rfid")==ESP_ERR_INVALID_ARG);
 assert(rfid_file_rename("folder.rfid","moved.rfid")==ESP_ERR_INVALID_ARG);
 assert(rfid_file_load("folder.rfid",&out)==ESP_ERR_INVALID_ARG&&!out.length);
 assert(rfid_file_edit("folder.rfid",&record)==ESP_ERR_INVALID_ARG);
 assert(!locks&&!allocations&&access("./rfid/folder.rfid",F_OK)==0);
 assert(removals==unlink_calls&&moves==rename_calls&&reads==read_calls);
 short_read=true;
 assert(rfid_file_load("a.rfid",&out)==ESP_FAIL&&!out.length);
 assert(rfid_file_edit("a.rfid",&record)==ESP_FAIL);
 short_read=false;
 assert(!locks&&!allocations&&removals==unlink_calls&&moves==rename_calls);
 assert(rfid_file_load("a.rfid",&out)==ESP_OK&&!memcmp(record.data,out.data,5));
 assert(rfid_file_rename("missing.rfid","x.rfid")==ESP_ERR_NOT_FOUND);
 assert(rfid_file_rename("a.rfid","../x.rfid")==ESP_ERR_INVALID_ARG);
 assert(rfid_file_rename("a.rfid","a.rfid")==ESP_ERR_NOT_ALLOWED);
 failure=8;assert(rfid_file_rename("a.rfid","b.rfid")==ESP_FAIL);
 failure=10;assert(rfid_file_rename("a.rfid","b.rfid")==ESP_ERR_NOT_ALLOWED);
 failure=0;assert(!locks&&!allocations);
 assert(!rfid_file_load("a.rfid",&out)&&!memcmp(record.data,out.data,5));
 assert(rfid_file_edit("missing.rfid",&record)==ESP_ERR_NOT_FOUND);
 assert(rfid_file_rename("a.rfid","b.rfid")==ESP_OK);
 assert(rfid_file_load("a.rfid",&out)==ESP_ERR_NOT_FOUND);
 assert(rfid_file_rename("b.rfid","a.rfid")==ESP_OK);
 denied=true;
 assert(rfid_file_edit("a.rfid",&record)==ESP_ERR_INVALID_STATE);
 assert(rfid_file_rename("a.rfid","b.rfid")==ESP_ERR_INVALID_STATE);
 denied=false;
 rfid_protocol_record_t changed=record;changed.data[0]++;
 for(int i=1;i<=9;i++){
   if(i==7)continue;
   failure=i;assert(rfid_file_edit("a.rfid",&changed)!=ESP_OK);
   failure=0;assert(rfid_file_load("a.rfid",&out)==ESP_OK&&!memcmp(record.data,out.data,5));
   assert(!locks&&!allocations);
 }
 const char *leftovers[]={"./rfid/a.rfid.bak","./rfid/a.rfid.tmp"};
 for(unsigned i=0;i<2;i++){
   FILE *left=fopen(leftovers[i],"w");assert(left);fclose(left);
   assert(rfid_file_edit("a.rfid",&changed)==ESP_ERR_INVALID_STATE);
   assert(!unlink(leftovers[i]));
 }
 failure=9;fail_restore=true;
 assert(rfid_file_edit("a.rfid",&changed)==ESP_FAIL);
 failure=0;fail_restore=false;
 assert(!locks&&!allocations&&access(leftovers[0],F_OK)==0&&access(leftovers[1],F_OK)!=0);
 assert(rfid_file_load("a.rfid",&out)==ESP_ERR_NOT_FOUND&&!out.length);
 assert(rename(leftovers[0],"./rfid/a.rfid")==0);
 assert(rfid_file_load("a.rfid",&out)==ESP_OK&&!memcmp(record.data,out.data,5));
 assert(rfid_file_edit("a.rfid",&changed)==ESP_OK);
 assert(rfid_file_load("a.rfid",&out)==ESP_OK&&!memcmp(changed.data,out.data,5));
 assert(rfid_file_save_report("bad.rfid","data")==ESP_ERR_INVALID_ARG);
 assert(rfid_file_save_report("../bad.txt","data")==ESP_ERR_INVALID_ARG);
 assert(rfid_file_save_report("a.txt","")==ESP_ERR_INVALID_SIZE);
 assert(rfid_file_save_report("a.txt","bad\x1b[0m")==ESP_ERR_INVALID_RESPONSE);
 assert(rfid_file_save_report("a.txt","bad\xf0\x90")==ESP_ERR_INVALID_RESPONSE);
 assert(!locks&&access("./rfid/a.txt",F_OK));
 assert(rfid_file_check_report_destination("../bad.txt")==ESP_ERR_INVALID_ARG&&!locks);
 denied=true;assert(rfid_file_check_report_destination("a.txt")==ESP_ERR_INVALID_STATE&&!locks);
 denied=false;mounted=false;
 assert(rfid_file_check_report_destination("a.txt")==ESP_ERR_INVALID_STATE&&!locks);
 mounted=true;fail_stat=true;assert(rfid_file_check_report_destination("a.txt")==ESP_FAIL&&!locks);
 fail_stat=false;
 assert(!mkdir("./rfid/a.txt",0700));
 assert(rfid_file_check_report_destination("a.txt")==RFID_FILE_ERR_REPORT_IN_USE&&!locks);
 assert(rfid_file_save_report("a.txt","data")==RFID_FILE_ERR_REPORT_IN_USE&&!locks);
 assert(!rmdir("./rfid/a.txt"));
 assert(rfid_file_check_report_destination("a.txt")==ESP_OK&&!locks&&access("./rfid/a.txt",F_OK));
 failure=13;assert(rfid_file_save_report("a.txt","data")==RFID_FILE_ERR_REPORT_IN_USE&&!locks);
 failure=3;assert(rfid_file_save_report("a.txt","report")==ESP_FAIL);
 failure=0;assert(rfid_file_save_report("a.txt","report")==ESP_OK);
 assert(rfid_file_check_report_destination("a.txt")==RFID_FILE_ERR_REPORT_IN_USE&&!locks);
 assert(rfid_file_save_report("a.txt","other")==RFID_FILE_ERR_REPORT_IN_USE&&!locks);
 FILE *report=fopen("./rfid/a.txt","r");char line[10];
 assert(report&&fgets(line,sizeof(line),report)&&!strcmp(line,"report"));fclose(report);
 failure=6;assert(rfid_file_load("a.rfid",&out)==ESP_FAIL&&out.length==0);failure=7;assert(rfid_file_delete("a.rfid")==ESP_FAIL);failure=0;
 for(unsigned i=0;i<21;i++){char name[20];snprintf(name,sizeof(name),"tag%02u.rfid",20-i);assert(rfid_file_save(name,&record)==ESP_OK);}
 rfid_file_page_t page;char cursor[64]="";unsigned total=0;
 open_dir_error=ENOENT;stat_calls=0;
 assert(rfid_file_list("",&page)==ESP_ERR_INVALID_STATE&&!page.count&&!locks&&stat_calls==2);
 fail_stat=true;
 assert(rfid_file_list("",&page)==ESP_FAIL&&!page.count&&!locks&&stat_calls==3);
 fail_stat=false;open_dir_error=EIO;
 assert(rfid_file_list("",&page)==ESP_FAIL&&!page.count&&!locks&&stat_calls==4);
 open_dir_error=0;fail_stat=false;
 generated_entries=12;served_entries=0;fail_read_dir=true;
 assert(rfid_file_list("",&page)==ESP_FAIL&&!page.count&&!page.names[0][0]&&!locks);
 assert(served_entries==1);
 fail_read_dir=false;served_entries=0;fail_close_dir=true;
 assert(rfid_file_list("",&page)==ESP_FAIL&&!page.count&&!page.has_more&&!page.names[0][0]&&!locks);
 assert(served_entries==generated_entries);
 generated_entries=0;fail_close_dir=false;
 assert(rfid_file_list("",&page)==ESP_OK&&page.count==RFID_FILE_PAGE_SIZE&&page.has_more);
 strcpy(cursor,page.names[page.count-1]);
 assert(rfid_file_list(page.names[page.count-1],&page)==ESP_OK&&strcmp(page.names[0],cursor)>0);
 assert(rfid_file_list("../bad.rfid",&page)==ESP_ERR_INVALID_ARG&&!page.count&&!page.has_more&&!page.names[0][0]);
 cursor[0]=0;
 do{assert(rfid_file_list(cursor,&page)==ESP_OK&&page.count<=8);for(unsigned i=0;i<page.count;i++){assert(strcmp(cursor,page.names[i])<0);strcpy(cursor,page.names[i]);total++;}}while(page.has_more);
 assert(total==22);
 locate_checks();
 generated_entries=RFID_FILE_SCAN_MAX;served_entries=stat_calls=0;
 assert(rfid_file_list("",&page)==ESP_OK&&page.count==8&&page.has_more);
 assert(!strcmp(page.names[0],"file0000.rfid")&&!strcmp(page.names[7],"file0007.rfid"));
 assert(stat_calls==1&&served_entries==RFID_FILE_SCAN_MAX);
 served_entries=0;
 assert(rfid_file_list_controlled("",cancel_page,&page)==ESP_ERR_NOT_FINISHED);
 assert(!page.count&&!page.has_more&&!page.names[0][0]&&!locks&&served_entries==71);
 generated_entries++;served_entries=0;
 assert(rfid_file_list("",&page)==ESP_ERR_INVALID_SIZE&&!page.count&&!page.has_more&&!locks);
 generated_entries=3;served_entries=stat_calls=0;use_stat=true;
 assert(rfid_file_list("",&page)==ESP_OK&&page.count==2&&stat_calls==4);
 assert(!strcmp(page.names[0],"file0001.rfid"));
 served_entries=0;fail_stat=true;
 assert(rfid_file_list("",&page)==ESP_FAIL&&!page.count&&!page.has_more&&!locks);
 use_stat=fail_stat=false;
 served_entries=0;accented=true;
 assert(rfid_file_list("",&page)==ESP_OK&&page.count==3);
 assert(!strcmp(page.names[0],"CafA.rfid")&&!strcmp(page.names[1],"CafÇ.rfid")&&!strcmp(page.names[2],"Café.rfid"));
 served_entries=0;
 assert(!rfid_file_locate("","Café.rfid",NULL,&page)&&page.position==2&&!allocations);
 served_entries=0;
 assert(rfid_file_list(page.names[1],&page)==ESP_OK&&page.count==1&&!strcmp(page.names[0],"Café.rfid"));
 generated_entries=0;accented=false;
 assert(rfid_file_delete("a.rfid")==ESP_OK);assert(rfid_file_delete("a.rfid")==ESP_ERR_NOT_FOUND);
 reads=read_calls;
 FILE *empty=fopen("./rfid/empty.rfid","wb");assert(empty&&!fclose(empty));
 assert(rfid_file_load("empty.rfid",&out)==ESP_ERR_INVALID_SIZE&&!out.length);
 FILE *f=fopen("./rfid/bad.rfid","wb");assert(f);for(unsigned i=0;i<514;i++)fputc('x',f);fclose(f);assert(rfid_file_load("bad.rfid",&out)==ESP_ERR_INVALID_SIZE);
 assert(rfid_file_edit("bad.rfid",&record)==ESP_ERR_INVALID_SIZE);
 assert(read_calls==reads&&!locks&&!allocations);
 assert(rfid_file_delete("bad.rfid")==ESP_OK);
 char duplicate[256];snprintf(duplicate,sizeof(duplicate),"%sVersion: 1\n",text);assert(rfid_file_parse(duplicate,strlen(duplicate),&out)!=ESP_OK);
 assert(!locks&&!allocations&&successes&&failures);
#if defined(CONFIG_FATFS_API_ENCODING_ANSI_OEM)
 puts("PASS: OEM CP437, exact filename round trips, unsupported paths, RFID file integrity and cancellation");
#else
 puts("PASS: UTF-8, RFID file integrity, exclusive saves, directory guards, short reads, rollback and paging");
#endif
}
