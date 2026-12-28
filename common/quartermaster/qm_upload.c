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
#include <string.h>
#include <stdio.h>
#include "cJSON.h"
static const char *const SITES[]={"WiGLE","WDGWars","Wardrift"};
static const char *const URLS[]={"https://api.wigle.net/api/v2/file/upload",
 "https://wdgwars.pl/api/upload-csv","https://wardrift.net/v1/ingest/signals"};
static const char *const STATES[]={"Ready","Preparing","Connecting","Uploading","Awaiting receipt",
 "Accepted","Already received","Failed","Cancelled"};
static const char *const ERRORS[]={"", "Connect Wi-Fi first", "Set the device clock", "Secure connection failed",
 "API key not accepted", "Rate limited; retry later", "File exceeds service limit", "Service rejected file",
 "Unrecognized service reply", "Connection timed out", "SD read or save failed", "Set API keys in Settings",
 "Upload service busy", "Receipt unknown; check service"};
const char *qm_upload_site(unsigned i){return i<QM_SITE_COUNT?SITES[i]:"Unknown";}
const char *qm_upload_url(unsigned i){return i<QM_SITE_COUNT?URLS[i]:NULL;}
const char *qm_upload_state(unsigned i){return i<QM_UPLOAD_STATE_COUNT?STATES[i]:"Unknown";}
const char *qm_upload_error(unsigned i){return i<QM_UPLOAD_ERROR_COUNT?ERRORS[i]:"Upload failed";}
bool qm_upload_finished(unsigned state){return state>=QM_UPLOAD_ACCEPTED && state<QM_UPLOAD_STATE_COUNT;}
void qm_upload_wipe(void *bytes,size_t length){volatile unsigned char *p=bytes;while(length--)*p++=0;}
bool qm_upload_json_bounded(const char *body, size_t length) {
  unsigned depth = 0, members = 0;
  bool quoted = false, escaped = false;
  if (body == NULL || !length || length > QM_UPLOAD_REPLY_BYTES) return false;
  for (size_t i = 0; i < length; i++) {
    char c = body[i];
    if (!c) return false;
    if (quoted) {
      if (escaped) escaped = false;
      else if (c == '\\') escaped = true;
      else if (c == '"') quoted = false;
    } else if (c == '"') quoted = true;
    else if (c == '[' || c == '{') { if (++depth > QM_UPLOAD_JSON_DEPTH) return false; }
    else if (c == ']' || c == '}') { if (!depth) return false; depth--; }
    else if ((c == ',' || c == ':') && ++members > QM_UPLOAD_JSON_MEMBERS) return false;
  }
  return !depth && !quoted;
}
bool qm_upload_receipt_valid(const char *value) {
  if (value == NULL || memchr(value, 0, QM_UPLOAD_RECEIPT_BYTES) == NULL) return false;
  for (size_t i = 0; value[i]; i++) {
    char c = value[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
          (c >= 'A' && c <= 'Z') || c == '-' || c == '_')) return false;
  }
  return true;
}
static bool yes(cJSON *object,const char *name){return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(object,name));}
static void receipt(char *out,const cJSON *value){
 if(!cJSON_IsString(value)||!value->valuestring)return;
 size_t n=strlen(value->valuestring);if(n>=64)return;
 for(size_t i=0;i<n;i++){char c=value->valuestring[i];if(!((c>='0'&&c<='9')||(c>='a'&&c<='z')||(c>='A'&&c<='Z')||c=='-'||c=='_'))return;}
 memcpy(out,value->valuestring,n+1);
}
void qm_upload_reply(unsigned site,unsigned status,const char *body,size_t length,qm_upload_wire_t *out){
 out->http_status=status;out->state=QM_UPLOAD_FAILED;out->error=QM_UPLOAD_REJECTED;out->receipt[0]=0;
 if(status==401||status==403){out->error=QM_UPLOAD_AUTH;return;}
 if(status==429){out->error=QM_UPLOAD_RATE;return;}
 if(status==413){out->error=QM_UPLOAD_SIZE;return;}
 if(status>=500||status==408||status==425){out->error=QM_UPLOAD_UNCERTAIN;return;}
 if(site>=QM_SITE_COUNT||!qm_upload_json_bounded(body,length)){out->error=QM_UPLOAD_REPLY;return;}
 const char *end=NULL;cJSON *json=cJSON_ParseWithLengthOpts(body,length,&end,false);
 if(!json||!cJSON_IsObject(json)){cJSON_Delete(json);out->error=QM_UPLOAD_REPLY;return;}
 while(end<body+length&&(*end==' '||*end=='\r'||*end=='\n'||*end=='\t'))end++;
 bool unique=true;for(cJSON *a=json->child;a;a=a->next)for(cJSON *b=a->next;b;b=b->next)
  if(a->string&&b->string&&!strcmp(a->string,b->string))unique=false;
 cJSON *error=cJSON_GetObjectItemCaseSensitive(json,"error");
 bool bad=cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(json,"accepted"))||(error&&!cJSON_IsNull(error)&&!cJSON_IsFalse(error))||cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(json,"success"))||cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(json,"ok"));
 bool duplicate=yes(json,"duplicate"),accepted=false;
 if(unique&&end==body+length){
  if(site==QM_SITE_WIGLE){accepted=status==200&&yes(json,"success");
   cJSON *results=cJSON_GetObjectItemCaseSensitive(json,"results");
   cJSON *ids=cJSON_GetObjectItemCaseSensitive(results,"transids");
   receipt(out->receipt,cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(ids,0),"transId"));
  }else if(site==QM_SITE_WDGWARS){cJSON *job=cJSON_GetObjectItemCaseSensitive(json,"job_id");
   accepted=(status==200||status==201||status==202)&&(yes(json,"ok")||yes(json,"success")||(cJSON_IsString(job)&&job->valuestring[0]));receipt(out->receipt,job);
  }else{cJSON *count=cJSON_GetObjectItemCaseSensitive(json,"item_count");
   accepted=status==200&&(yes(json,"accepted")||yes(json,"success")||yes(json,"ok")||(cJSON_IsNumber(count)&&count->valuedouble>0));
  }
  if(!bad&&duplicate&&(status==200||status==409)){out->state=QM_UPLOAD_DUPLICATE;out->error=QM_UPLOAD_OK;}
  else if(!bad&&accepted){out->state=QM_UPLOAD_ACCEPTED;out->error=QM_UPLOAD_OK;}
  else if(status>=200&&status<300)out->error=bad?QM_UPLOAD_REJECTED:QM_UPLOAD_REPLY;
 }else out->error=QM_UPLOAD_REPLY;
 cJSON_Delete(json);
}
