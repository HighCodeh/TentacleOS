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

#include "qm_logbook.h"
#include <dirent.h>
#include <sys/stat.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include "cJSON.h"
#ifdef _WIN32
#include <io.h>
#define QM_LOG_SYNC(file) _commit(_fileno(file))
#define QM_LOG_STAT stat
#else
#include <unistd.h>
#define QM_LOG_SYNC(file) fsync(fileno(file))
#ifdef ESP_PLATFORM
#define QM_LOG_STAT stat
#else
#define QM_LOG_STAT lstat
#endif
#endif
#define QM_LOG_PATH 240U
#define QM_LOG_LINE 1024U
static bool path(char *out,const char *root,uint32_t id,const char *name){int n=snprintf(out,QM_LOG_PATH,"%s/%08lx/%s",root,(unsigned long)id,name);return n>0&&(unsigned)n<QM_LOG_PATH;}
FILE *qm_logbook_open(const char *root,uint32_t id,qm_log_entry_t *out){
 char name[QM_LOG_PATH],line[QM_LOG_LINE];struct stat st;FILE *file=NULL;
 if(!root||!out||!path(name,root,id,""))return NULL;
 name[strlen(name)-1]=0;
 if(QM_LOG_STAT(name,&st)||!S_ISDIR(st.st_mode))return NULL;
 const char *partials[]={"wigle.csv.part","summary.json.part","observations.jsonl.part","alerts.jsonl.part"};
 for(size_t i=0;i<sizeof(partials)/sizeof(partials[0]);i++){
  if(!path(name,root,id,partials[i]))return NULL;
  errno=0;
  if(QM_LOG_STAT(name,&st)==0||errno!=ENOENT)return NULL;
 }
 if(!path(name,root,id,"summary.json")||QM_LOG_STAT(name,&st)||!S_ISREG(st.st_mode)||st.st_size<=0||(uint64_t)st.st_size>=QM_LOG_LINE)return NULL;
 file=fopen(name,"rb");if(!file)return NULL;size_t n=fread(line,1,sizeof(line)-1,file);bool read_ok=!ferror(file);int close_ok=fclose(file);file=NULL;if(!read_ok||close_ok||n!=(size_t)st.st_size)return NULL;
 if(!qm_upload_json_bounded(line,n))return NULL;
 line[n]=0;cJSON *summary=cJSON_ParseWithLengthOpts(line,n+1,NULL,true);if(!summary)return NULL;
 cJSON *errors=cJSON_GetObjectItemCaseSensitive(summary,"storage_errors"),*rows=cJSON_GetObjectItemCaseSensitive(summary,"located_rows");
 bool valid=cJSON_IsObject(summary)&&cJSON_IsNumber(errors)&&errors->valuedouble==0&&cJSON_IsNumber(rows)&&rows->valuedouble>0;cJSON_Delete(summary);if(!valid)return NULL;
 if(!path(name,root,id,"wigle.csv")||QM_LOG_STAT(name,&st)||!S_ISREG(st.st_mode)||st.st_size<=0||(uint64_t)st.st_size>QM_UPLOAD_LIMIT)return NULL;
 file=fopen(name,"rb");if(!file)return NULL;
 if(!fgets(line,sizeof(line),file)||strncmp(line,"WigleWifi-1.6,",13)||!strchr(line,'\n')||
    !fgets(line,sizeof(line),file)||strncmp(line,"MAC,SSID,AuthMode,FirstSeen,",26)||!strchr(line,'\n')||
    !fgets(line,sizeof(line),file)||!strchr(line,'\n')||strlen(line)<20||fseek(file,0,SEEK_SET)){fclose(file);return NULL;}
 *out=(qm_log_entry_t){.id=id,.bytes=(uint32_t)st.st_size,.modified=(uint32_t)st.st_mtime};return file;
}
bool qm_logbook_list(const char *root,uint32_t after,qm_upload_view_t *out){
 out->count=0;out->more=false;out->cursor=after;DIR *dir=opendir(root);if(!dir)return errno==ENOENT;
 bool ok=true;for(;;){errno=0;struct dirent *entry=readdir(dir);if(!entry){if(errno)ok=false;break;}
  if(strlen(entry->d_name)!=8)continue;
  bool valid=true;for(unsigned i=0;i<8;i++)if(!((entry->d_name[i]>='0'&&entry->d_name[i]<='9')||(entry->d_name[i]>='a'&&entry->d_name[i]<='f')))valid=false;
  if(!valid)continue;
  uint32_t id=(uint32_t)strtoul(entry->d_name,NULL,16);if(after&&id<=after)continue;
  qm_log_entry_t row;FILE *file=qm_logbook_open(root,id,&row);if(!file)continue;if(fclose(file)){ok=false;break;}
  unsigned position=0;while(position<out->count&&out->logs[position].id<id)position++;
  if(out->count==QM_LOG_PAGE_SIZE)out->more=true;
  if(position>=QM_LOG_PAGE_SIZE)continue;
  if(out->count<QM_LOG_PAGE_SIZE)out->count++;
  for(unsigned i=out->count-1;i>position;i--)out->logs[i]=out->logs[i-1];
  out->logs[position]=row;
 }
 if(closedir(dir))ok=false;
 return ok;
}
bool qm_logbook_receipt(const char *root,const qm_log_entry_t *file,unsigned site,const qm_upload_wire_t *result){
 if(!root||!file||!result||!qm_upload_receipt_valid(result->receipt)||site>=QM_SITE_COUNT||(result->state!=QM_UPLOAD_ACCEPTED&&result->state!=QM_UPLOAD_DUPLICATE))return false;
 char name[QM_LOG_PATH],leaf[32];snprintf(leaf,sizeof(leaf),"upload-%u.jsonl",site);if(!path(name,root,file->id,leaf))return false;
 struct stat st;if(QM_LOG_STAT(name,&st)==0&&!S_ISREG(st.st_mode))return false;
 FILE *output=fopen(name,"ab");if(!output)return false;
 bool ok=fprintf(output,"{\"version\":1,\"site\":%u,\"bytes\":%lu,\"modified\":%lu,\"status\":%u,\"http\":%u,\"receipt\":\"%s\"}\n",site,(unsigned long)file->bytes,(unsigned long)file->modified,result->state,result->http_status,result->receipt)>0;
 if(fflush(output)||QM_LOG_SYNC(output))ok=false;
 if(fclose(output))ok=false;
 return ok;
}
