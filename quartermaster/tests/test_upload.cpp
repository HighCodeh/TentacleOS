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

#include "qm_upload.h"
#include "qm_logbook.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <ctime>
#ifdef _WIN32
#include <direct.h>
#include <process.h>
#define MKDIR(path) _mkdir(path)
#define RMDIR(path) _rmdir(path)
#define PID _getpid()
#else
#include <unistd.h>
#define MKDIR(path) mkdir(path,0700)
#define RMDIR(path) rmdir(path)
#define PID getpid()
#endif
static qm_upload_wire_t reply(unsigned site,unsigned status,const char *body) {
  qm_upload_wire_t result={};qm_upload_reply(site,status,body,strlen(body),&result);return result;
}
static void write(const std::string &path,const char *text) {
  FILE *file=fopen(path.c_str(),"wb");assert(file);assert(fwrite(text,1,strlen(text),file)==strlen(text));assert(!fclose(file));
}
int main() {
  auto result=reply(QM_SITE_WIGLE,200,R"({"success":true,"results":{"transids":[{"transId":"fixture-123"}]}})");
  assert(result.state==QM_UPLOAD_ACCEPTED&&!strcmp(result.receipt,"fixture-123"));
  assert(reply(QM_SITE_WDGWARS,202,R"({"job_id":"fixture-456"})").state==QM_UPLOAD_ACCEPTED);
  assert(reply(QM_SITE_WARDRIFT,200,R"({"item_count":14})").state==QM_UPLOAD_ACCEPTED);
  assert(reply(QM_SITE_WARDRIFT,409,R"({"duplicate":true})").state==QM_UPLOAD_DUPLICATE);
  for(const char *bad:{"", "<html>200</html>", "{}", "{", "[]", R"({"success":true,"success":false})", R"({"success":true} garbage)", R"({"success":"true"})", R"({"success":true,"error":"no"})", R"({"success":true,"accepted":false})"})
    assert(reply(QM_SITE_WIGLE,200,bad).state==QM_UPLOAD_FAILED);
  assert(reply(QM_SITE_WARDRIFT,200,R"({"item_count":0})").state==QM_UPLOAD_FAILED);
  assert(reply(QM_SITE_WARDRIFT,200,R"({"item_count":5,"accepted":false})").state==QM_UPLOAD_FAILED);
  assert(reply(QM_SITE_WDGWARS,200,R"({"job_id":"abc","ok":false})").state==QM_UPLOAD_FAILED);
  for(unsigned site=0;site<QM_SITE_COUNT;site++) {
    assert(reply(site,401,"{}").error==QM_UPLOAD_AUTH);
    assert(reply(site,403,"{}").error==QM_UPLOAD_AUTH);
    assert(reply(site,429,"{}").error==QM_UPLOAD_RATE);
    assert(reply(site,413,"{}").error==QM_UPLOAD_SIZE);
    assert(reply(site,503,"{}").error==QM_UPLOAD_UNCERTAIN);
    assert(reply(site,302,"{}").state==QM_UPLOAD_FAILED);
  }
  std::string deep(40,'[');deep+=std::string(40,']');assert(!qm_upload_json_bounded(deep.data(),deep.size()));
  std::string broad="[0";for(unsigned i=0;i<140;i++)broad+=",0";broad+="]";assert(!qm_upload_json_bounded(broad.data(),broad.size()));
  const char embedded[]="{\"success\":true}\0{}";qm_upload_reply(0,200,embedded,sizeof(embedded)-1,&result);assert(result.state==QM_UPLOAD_FAILED);
  char receipt[QM_UPLOAD_RECEIPT_BYTES];memset(receipt,'x',sizeof(receipt));assert(!qm_upload_receipt_valid(receipt));
  strcpy(receipt,"quote\"");assert(!qm_upload_receipt_valid(receipt));
  char temporary[80];snprintf(temporary,sizeof(temporary),"upload-test-%lu-%lu",(unsigned long)PID,(unsigned long)time(NULL));
  std::string root=temporary;assert(!MKDIR(root.c_str()));
  const char *csv="WigleWifi-1.6,appRelease=fixture\nMAC,SSID,AuthMode,FirstSeen,Channel,RSSI,CurrentLatitude,CurrentLongitude\n02:00:00:00:00:01,Fixture,[WPA2],2026-12-19 12:00:00,6,-42,40,-74\n";
  for(unsigned i=1;i<=7;i++) {
    char id[16];snprintf(id,sizeof(id),"%08x",i);std::string dir=root+"/"+id;assert(!MKDIR(dir.c_str()));
    write(dir+"/wigle.csv",csv);write(dir+"/summary.json",R"({"storage_errors":0,"located_rows":1})");
  }
  write(root+"/00000006/wigle.csv.part","unfinished");
  write(root+"/00000007/summary.json",R"({"storage_errors":1,"located_rows":1})");
  qm_upload_view_t view={};assert(qm_logbook_list(root.c_str(),0,&view));assert(view.count==4&&view.more&&view.logs[0].id==1&&view.logs[3].id==4);
  assert(qm_logbook_list(root.c_str(),4,&view));assert(view.count==1&&!view.more&&view.logs[0].id==5);
  qm_log_entry_t row;assert(!qm_logbook_open(root.c_str(),6,&row));assert(!qm_logbook_open(root.c_str(),7,&row));
  FILE *file=qm_logbook_open(root.c_str(),1,&row);assert(file&&row.bytes==strlen(csv));assert(!fclose(file));
  result=reply(QM_SITE_WIGLE,200,R"({"success":true})");assert(qm_logbook_receipt(root.c_str(),&row,0,&result));
  strcpy(result.receipt,"bad\"");assert(!qm_logbook_receipt(root.c_str(),&row,0,&result));
  write(root+"/00000005/summary.json",R"({"storage_errors":0,"located_rows":0})");assert(!qm_logbook_open(root.c_str(),5,&row));
  write(root+"/00000004/wigle.csv","wrong format\n");assert(!qm_logbook_open(root.c_str(),4,&row));
#ifndef _WIN32
  assert(!symlink("00000001",(root+"/00000008").c_str()));assert(!qm_logbook_open(root.c_str(),8,&row));assert(!unlink((root+"/00000008").c_str()));
#endif
  for(unsigned i=1;i<=7;i++) {
    char id[16];snprintf(id,sizeof(id),"%08x",i);std::string dir=root+"/"+id;
    remove((dir+"/wigle.csv").c_str());remove((dir+"/summary.json").c_str());remove((dir+"/wigle.csv.part").c_str());remove((dir+"/upload-0.jsonl").c_str());assert(!RMDIR(dir.c_str()));
  }
  assert(!RMDIR(root.c_str()));
  puts("PASS: provider reply validation, bounded JSON, real finalized-log paging, unfinished/empty/error exclusions and checked receipts");
}
