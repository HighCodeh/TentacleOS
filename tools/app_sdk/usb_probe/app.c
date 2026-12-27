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


#include "tos_api.h"
#define PROBE_ABI 27U
#define PROBE_DELAY_MS 50U
#define PROBE_USB_CURRENT_MA 1400U
#define PROBE_PAD 8
#define PROBE_TITLE_Y 12
#define PROBE_STATE_Y 50
#define PROBE_INFO_Y 120
#define PROBE_HINT_Y 155
#define PROBE_DIAGNOSTIC_SIZE 64U
#define PROBE_LINE_HEIGHT 32
#define PROBE_VID_OFFSET 8U
#define PROBE_PID_OFFSET 10U
#define PROBE_DESCRIPTOR_SIZE 18U
#define PROBE_HEX_DIGITS 4U
static const tos_api_t *s_api;
/* Freestanding structure copies are resolved inside the app ELF. */
void *memcpy(void *dst,const void *src,size_t n){uint8_t*d=dst;const uint8_t*s=src;for(size_t i=0;i<n;++i)d[i]=s[i];return dst;}
void *memset(void *dst,int value,size_t n){uint8_t*d=dst;for(size_t i=0;i<n;++i)d[i]=(uint8_t)value;return dst;}
static uint16_t le16(const uint8_t*p){return p[0]|((uint16_t)p[1]<<8);}
static void hex4(char *out,uint16_t value){const char hex[]="0123456789ABCDEF";for(unsigned i=0;i<PROBE_HEX_DIGITS;++i){out[PROBE_HEX_DIGITS-1-i]=hex[value&15U];value>>=4;}}
static void show_error(tos_ui_obj_t object,esp_err_t error){char text[]="USB error 0x0000";hex4(text+12,(uint16_t)error);s_api->ui->set_text(object,text);}
static tos_ui_obj_t label(int32_t y,int32_t width,const char*text){tos_ui_obj_t obj=s_api->ui->label(TOS_UI_NONE,PROBE_PAD,y,text);if(obj)s_api->ui->set_size(obj,width-PROBE_PAD*2,PROBE_LINE_HEIGHT);return obj;}
typedef struct {
 int32_t width,height;
 tos_ui_obj_t background,title,state,info,hint;
 bool is_ready;
} usb_probe_ui_t;
static void apply_palette(void *user){
 usb_probe_ui_t *ui=user;
 tos_ui_palette_t colors;
 if(s_api->ui->palette(&colors)!=ESP_OK)return;
 s_api->ui->set_bg_color(ui->background,colors.background);
 s_api->ui->set_text_color(ui->title,colors.accent);
 s_api->ui->set_text_color(ui->state,colors.text);
 s_api->ui->set_text_color(ui->info,colors.text);
 s_api->ui->set_text_color(ui->hint,colors.text);
}
static void create_ui(void *user){
 usb_probe_ui_t *ui=user;
 ui->background=s_api->ui->rect(TOS_UI_NONE,0,0,ui->width,ui->height);
 ui->title=label(PROBE_TITLE_Y,ui->width,"Generic USB Host");
 ui->state=label(PROBE_STATE_Y,ui->width,"Starting...");
 ui->info=label(PROBE_INFO_Y,ui->width,"Waiting for device");
 ui->hint=label(PROBE_HINT_Y,ui->width,"BACK stops USB");
 ui->is_ready=ui->background && ui->title && ui->state && ui->info && ui->hint;
 if(ui->is_ready){
  s_api->ui->set_size(ui->state,ui->width-PROBE_PAD*2,PROBE_LINE_HEIGHT*2);
  apply_palette(ui);
 }
}
int app_main(const tos_api_t *api,int argc,char**argv){
 (void)argc;(void)argv;
 if(!api || api->abi_major!=TOS_ABI_VERSION_MAJOR || api->abi_minor<PROBE_ABI || !api->usb_host || !api->ui)return 1;
 s_api=api;uint32_t session=0,ticket=0,device=0;bool finished=false;
 if(api->ui->screen_open()!=ESP_OK)return 1;
 usb_probe_ui_t ui={0};
 tos_ui_obj_t state=TOS_UI_NONE,info=TOS_UI_NONE;
 api->ui->metrics(&ui.width,&ui.height);
 if(api->ui->batch(create_ui,&ui)!=ESP_OK || !ui.is_ready)goto cleanup;
 state=ui.state;info=ui.info;
 tos_usb_config_t config={.current_ma=PROBE_USB_CURRENT_MA};
 esp_err_t error=api->usb_host->start(&config,&session);
 if(error!=ESP_OK){show_error(state,error);api->log(TOS_LOG_ERROR,"USB_PROBE","start: 0x%x",error);}
 while(!api->should_stop()){
  tos_ui_event_t event;
  while(api->ui->poll_event(&event))if(event.action==TOS_KEY_PRESS && event.key==TOS_KEY_BACK)goto cleanup;
  api->ui->batch(apply_palette,&ui);
  tos_usb_snapshot_t snapshot={0};
  if(session && api->usb_host->snapshot(session,&snapshot)==ESP_OK){
   static const char*const states[TOS_USB_STATE_COUNT]={"Starting USB","Unplug Mac; attach USB","Waiting for USB device","USB device connected","Stopping USB","USB session failed"};
   if(snapshot.state<TOS_USB_STATE_COUNT)api->ui->set_text(state,states[snapshot.state]);
   if(snapshot.state==TOS_USB_ERROR){
    char stage[PROBE_DIAGNOSTIC_SIZE]={0};
    show_error(info,snapshot.error);
    if(api->usb_host->diagnostics(session,stage,sizeof(stage))==ESP_OK)
     api->ui->set_text(state,stage);
   }
   if(snapshot.state==TOS_USB_READY && !ticket && !finished){
    tos_usb_request_t request={.operation=TOS_USB_OPEN,.address=snapshot.addresses[0]};
    error=api->usb_host->submit(session,&request,NULL,0,&ticket);
    if(error!=ESP_OK){finished=true;show_error(info,error);}
   }
  }
  if(ticket){
   tos_usb_result_t result={0};uint8_t bytes[PROBE_DESCRIPTOR_SIZE]={0};
   error=api->usb_host->collect(session,ticket,&result,bytes,sizeof(bytes));
   if(error==ESP_OK){
    ticket=0;
    if(result.error!=ESP_OK){finished=true;show_error(info,result.error);}
    else if(!device){
     device=result.device;
     tos_usb_request_t request={.operation=TOS_USB_DEVICE_DESCRIPTOR,.device=device};
     error=api->usb_host->submit(session,&request,NULL,0,&ticket);
     if(error!=ESP_OK){finished=true;show_error(info,error);}
    }else{
     finished=true;
     if(result.actual_length==PROBE_DESCRIPTOR_SIZE){char text[]="VID 0000 / PID 0000";hex4(text+4,le16(bytes+PROBE_VID_OFFSET));hex4(text+15,le16(bytes+PROBE_PID_OFFSET));api->ui->set_text(info,text);api->log(TOS_LOG_INFO,"USB_PROBE","USB %04x:%04x",le16(bytes+PROBE_VID_OFFSET),le16(bytes+PROBE_PID_OFFSET));}
     else api->ui->set_text(info,"Invalid descriptor");
    }
   }else if(error!=ESP_ERR_TIMEOUT){ticket=0;finished=true;api->ui->set_text(info,"Device disconnected");}
  }
  api->delay_ms(PROBE_DELAY_MS);
 }
cleanup:
 if(session){api->ui->set_text(state,"Stopping USB...");while(api->usb_host->stop(session)==ESP_ERR_TIMEOUT && !api->should_stop())api->delay_ms(PROBE_DELAY_MS);}
 api->ui->screen_close();return 0;
}
