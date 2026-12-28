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

#include "qm_console.h"
#include <string.h>

static int choice(const char *word, const char *const *names, unsigned count) {
  for (unsigned i=0;i<count;i++) if (!strcmp(word,names[i])) return (int)i;
  return -1;
}
static bool number(const char *word, uint32_t minimum, uint32_t maximum, uint32_t *out) {
  if (!word || !*word) return false;
  uint32_t value=0;
  for (const unsigned char *p=(const unsigned char *)word;*p;p++) {
    if (*p<'0'||*p>'9'||value>maximum/10||(value==maximum/10&&(unsigned)(*p-'0')>maximum%10)) return false;
    value=value*10+*p-'0';
  }
  if(value<minimum) return false;
  *out=value;return true;
}
static void u32(uint8_t *out,uint32_t value) {
  for(unsigned i=0;i<4;i++) out[i]=(uint8_t)(value>>(8*i));
}
static bool page(qm_console_request_t *out,unsigned value) {
  out->payload[0]=(uint8_t)value;out->length=1;return true;
}
static bool control(qm_console_request_t *out,unsigned value) {
  out->control=true;return page(out,value);
}
bool qm_console_parse(int argc,char *const argv[],qm_console_request_t *out) {
  static const char *const sites[]={"wigle","wdgwars","wardrift"};
  static const char *const fields[]={"wigle-name","wigle-token","wdgwars","wardrift"};
  static const char *const themes[]={"system","dark","light","bwm","wdgwars"};
  if(!out) return false;
  memset(out,0,sizeof(*out));
  if(argc<1||argc>6||!argv) return false;
  for(int i=0;i<argc;i++) if(!argv[i]) return false;
  if(strcmp(argv[0],"quartermaster")) return false;
  if(argc==1) return page(out,0);
  const char *cmd=argv[1];uint32_t value=0;int index=-1;
  if(argc==2) {
    if(!strcmp(cmd,"help")){out->help=true;return true;}
    if(!strcmp(cmd,"open")){out->open=true;return true;}
    if(!strcmp(cmd,"status"))return page(out,0);
    if(!strcmp(cmd,"start"))return control(out,0);
    if(!strcmp(cmd,"stop"))return control(out,1);
    if(!strcmp(cmd,"pause")||!strcmp(cmd,"resume")){
      control(out,13);out->length=2;out->payload[1]=!strcmp(cmd,"pause");return true;
    }
  }
  if(!strcmp(cmd,"quiet")&&argc==3) {
    if(strcmp(argv[2],"on")&&strcmp(argv[2],"off"))return false;
    control(out,14);out->length=2;out->payload[1]=!strcmp(argv[2],"on");return true;
  }
  if(!strcmp(cmd,"gps")&&argc==3&&!strcmp(argv[2],"next"))return control(out,4);
  if((!strcmp(cmd,"alerts")||!strcmp(cmd,"devices"))&&(argc==2||argc==3)) {
    value=1;if(argc==3&&!number(argv[2],1,8,&value))return false;
    return page(out,(!strcmp(cmd,"alerts")?0:8)+value);
  }
  if(!strcmp(cmd,"logs")&&(argc==2||argc==3)) {
    if(argc==3&&!number(argv[2],0,UINT32_MAX,&value))return false;
    control(out,6);out->length=5;u32(out->payload+1,value);return true;
  }
  if(!strcmp(cmd,"upload")) {
    if(argc==3&&!strcmp(argv[2],"status"))return page(out,18);
    if(argc==3&&!strcmp(argv[2],"cancel"))return control(out,8);
    if(argc!=5||strcmp(argv[2],"start")||(index=choice(argv[3],sites,3))<0||!number(argv[4],1,UINT32_MAX,&value))return false;
    control(out,7);out->length=6;out->payload[1]=(uint8_t)index;u32(out->payload+2,value);return true;
  }
  if(!strcmp(cmd,"keys")) {
    if(argc==3&&!strcmp(argv[2],"status"))return page(out,17);
    if(argc!=5||(index=choice(argv[3],fields,4))<0)return false;
    size_t length=0;
    if(!strcmp(argv[2],"set")) {
      length=strnlen(argv[4],QM_KEY_MAX_BYTES+1);
      if(!length||!qm_credentials_valid((qm_credential_t)index,argv[4],length))return false;
    }else if(strcmp(argv[2],"remove")||strcmp(argv[4],"confirm"))return false;
    control(out,5);out->payload[1]=(uint8_t)index;out->length=(uint16_t)(2+length);
    if(length)memcpy(out->payload+2,argv[4],length);
    return true;
  }
  if(!strcmp(cmd,"theme")) {
    if(argc==2)return page(out,41);
    if(argc!=3||(index=choice(argv[2],themes,5))<0)return false;
    control(out,11);out->length=2;out->payload[1]=(uint8_t)index;return true;
  }
  if(!strcmp(cmd,"lora")||!strcmp(cmd,"sdr")) {
    bool sdr=!strcmp(cmd,"sdr");
    static const char *const actions[]={"start","stop","mode","preset","down","up","step","gain"};
    if(argc==3&&!strcmp(argv[2],"status"))return page(out,sdr?20:19);
    if(argc==4&&!strcmp(argv[2],sdr?"aircraft":"packet")) {
      if(!number(argv[3],1,sdr?16:4,&value))return false;
      return page(out,(sdr?24:20)+value);
    }
    if(argc!=3||(index=choice(argv[2],actions,8))<0)return false;
    if(!sdr&&index!=0&&index!=1&&index!=3)return false;
    control(out,9);out->length=2;out->payload[1]=(uint8_t)(sdr?index+3:index==3?2:index);return true;
  }
  if(!strcmp(cmd,"node")) {
    if(argc==3&&!strcmp(argv[2],"status"))return page(out,42);
    control(out,12);out->length=3;
    if(argc==3&&!strcmp(argv[2],"stop")){out->payload[1]=1;return true;}
    if(argc==4&&!strcmp(argv[2],"start")) {
      if(strcmp(argv[3],"jcmk")&&strcmp(argv[3],"biscuit"))return false;
      out->payload[2]=!strcmp(argv[3],"biscuit");return true;
    }
    if(argc==4&&!strcmp(argv[2],"pair")&&number(argv[3],1,4,&value)) {
      out->payload[1]=2;out->payload[2]=(uint8_t)(value-1);return true;
    }
  }
  return false;
}
const char *qm_console_help(void) {
  return "quartermaster status | open | start | stop | pause | resume\n"
         "quartermaster quiet on|off | gps next | alerts [1..8] | devices [1..8]\n"
         "quartermaster logs [after-id] | upload status|cancel\n"
         "quartermaster upload start wigle|wdgwars|wardrift <session-id>\n"
         "quartermaster keys status | keys set <field> <value> | keys remove <field> confirm\n"
         "  fields: wigle-name, wigle-token, wdgwars, wardrift; replies never contain keys\n"
         "  Terminal input/history may expose keys; prefer the masked Settings editor.\n"
         "quartermaster theme [system|dark|light|bwm|wdgwars]\n"
         "quartermaster lora status|start|stop|preset | lora packet <1..4>\n"
         "quartermaster sdr status|start|stop|mode|preset|down|up|step|gain | sdr aircraft <1..16>\n"
         "quartermaster node status|stop | node start jcmk|biscuit | node pair <1..4>\n"
         "Start/stop/upload replies acknowledge requests; poll status for completion.\n"
         "Console work continues after leaving the terminal; explicitly stop owned jobs.\n";
}
