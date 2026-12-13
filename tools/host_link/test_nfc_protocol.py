#!/usr/bin/env python3
# Copyright (c) 2025 HIGH CODE LLC
#
# TentacleOS is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# TentacleOS is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.


"""Exercise the production remote NFC protocol dispatcher without hardware."""
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "firmware_p4/components/Service/host_link/host_link_nfc_protocol.c"


def main():
    production = re.sub(r'^#include .+\n', '', SOURCE.read_text(), flags=re.M)
    fixture = r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
typedef int esp_err_t;
typedef int nfc_protocol_op_t;
typedef struct { char heading[32]; char lines[7][64]; uint8_t line_count; } result_t;
typedef struct { int operation, state, error; result_t result; bool running; } nfc_protocol_status_t;
typedef struct { uint16_t command; const uint8_t *payload; size_t length; uint8_t *out; size_t capacity, out_length; } host_rf_request_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 2
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define SPI_STATUS_BUSY 2
#define SPI_STATUS_INVALID_ARG 3
#define SPI_STATUS_UNSUPPORTED 4
#define SPI_ID_NFC_PROTOCOL_START 0x1220
#define SPI_ID_NFC_PROTOCOL_STATUS 0x1221
#define SPI_ID_NFC_PROTOCOL_STOP 0x1222
#define SPI_ID_NFC_PROTOCOL_PAGE 0x1223
#define SPI_ID_NFC_PROTOCOL_EMULATE 0x1224
#define SPI_ID_NFC_PROTOCOL_WRITE_T4T 0x1225
#define NFC_PROTOCOL_STATE_DONE 2
#define NFC_PROTOCOL_STATE_ERROR 3
#define NFC_PROTOCOL_STATE_CANCELLED 4
#define NFC_PROTOCOL_OP_CLASSIC_READ 47
#define NFC_PROTOCOL_OP_CLASSIC_SAVE 48
#define NFC_PROTOCOL_OP_ULTRALIGHT 2
#define NFC_PROTOCOL_OP_NDEF 3
#define NFC_PROTOCOL_OP_ISO15693 1
#define NFC_PROTOCOL_OP_FELICA 4
#define NFC_PROTOCOL_OP_DESFIRE 0
#define NFC_PROTOCOL_OP_ST25TB 5
#define NFC_PROTOCOL_OP_SLIX 6
#define NFC_PROTOCOL_OP_NTAG4XX 7
#define NFC_PROTOCOL_OP_TEXKOM 8
#define NFC_PROTOCOL_OP_PLUS 9
#define NFC_PROTOCOL_OP_UL_LOAD 28
#define NFC_PROTOCOL_OP_DESFIRE_LOAD 18
#define NFC_PROTOCOL_OP_FELICA_LOAD 20
#define NFC_PROTOCOL_OP_NTAG4XX_LOAD 22
#define NFC_PROTOCOL_OP_T4T_LOAD 24
#define NFC_PROTOCOL_OP_PLUS_LOAD 38
#define NFC_PROTOCOL_OP_PLUS_EMULATE 39
#define NFC_PROTOCOL_OP_CLASSIC_WRITE_DUMP 42
#define NFC_PROTOCOL_OP_CLASSIC_WRITE_TEXT 43
#define NFC_MFC_NDEF_TEXT_MAX 512
#define NFC_PROTOCOL_OP_CLASSIC_LOAD 36
#define NFC_PROTOCOL_OP_CLASSIC_EMULATE 37
#define NFC_PROTOCOL_OP_V_LOAD 34
#define NFC_PROTOCOL_OP_UL_EMULATE 30
#define NFC_PROTOCOL_OP_DESFIRE_EMULATE 19
#define NFC_PROTOCOL_OP_FELICA_EMULATE 21
#define NFC_PROTOCOL_OP_NTAG4XX_EMULATE 23
#define NFC_PROTOCOL_OP_T4T_EMULATE 25
#define NFC_PROTOCOL_OP_T4T_WRITE 26
#define NFC_PROTOCOL_OP_T4T_CREATE 49
#define NFC_PROTOCOL_OP_V_EMULATE 11
#define NFC_PROTOCOL_OP_TEXKOM_EMULATE 10
#define ESP_LOGW(tag,...) ((void)(tag))
static const char *esp_err_to_name(int error) { (void)error; return "error"; }
static void led_signal_warning(void) {}
static bool rf_busy, mutation_busy, owned;
static int start_error, starts, cancels, releases;
#define NFC_PROTOCOL_READ_KEY_BYTES 16
#define NFC_PROTOCOL_SLIX_PASSWORD_COUNT 5U
#define NFC_PROTOCOL_SLIX_PASSWORD_BYTES 4U
#define NFC_PROTOCOL_SLIX_PASSWORD_MASK 0x1FU
typedef struct {bool has_key,secure;uint8_t key[16];uint8_t slix_mask,slix_passwords[5][4];} nfc_protocol_read_credentials_t;
static nfc_protocol_read_credentials_t received_credentials;
static nfc_protocol_status_t snapshot;
static bool host_rf_is_active(void) { return rf_busy; }
static bool host_nfc_mutation_is_active(void) { return mutation_busy; }
static int nfc_protocol_service_start_owned(const void *owner, int op) {
 assert(owner); ++starts;
 if(start_error) return start_error;
 owned=true; memset(&snapshot,0,sizeof(snapshot)); snapshot.operation=op;
 snapshot.running=true; snapshot.state=1; return 0;
}
static int nfc_protocol_service_start_read_owned(const void *owner,int op,const nfc_protocol_read_credentials_t *credentials) {
 received_credentials=*credentials;return nfc_protocol_service_start_owned(owner,op);
}
#define NFC_STORE_MAX_ENTRIES 16
typedef struct {char name[32];uint8_t protocol,uid_len,uid[10],atqa[2],sak;size_t payload_len;} nfc_store_info_t;
static nfc_store_info_t selected_card;
static uint8_t selected_index;
static int nfc_protocol_service_load_v_owned(const void *owner,uint8_t index,const nfc_store_info_t *card){
 selected_card=*card;selected_index=index;return nfc_protocol_service_start_owned(owner,44);
}
static int nfc_protocol_service_load_texkom_owned(const void *owner,uint8_t index,const nfc_store_info_t *card){
 selected_card=*card;selected_index=index;return nfc_protocol_service_start_owned(owner,35);
}
static char selected_filename[112];
static int nfc_protocol_service_start_file_owned(const void *owner,int op,const char *filename){
 assert(strlen(filename)<sizeof(selected_filename));strcpy(selected_filename,filename);return nfc_protocol_service_start_owned(owner,op);
}
static int nfc_protocol_service_start_matching_file_owned(const void *owner,int op,const char *filename,const nfc_store_info_t *card){
 selected_card=*card;return nfc_protocol_service_start_file_owned(owner,op,filename);
}
static char written_text[513];
static int nfc_protocol_service_write_classic_text_owned(const void *owner,const char *text){
 assert(strlen(text)<=512);strcpy(written_text,text);
 return nfc_protocol_service_start_owned(owner,NFC_PROTOCOL_OP_CLASSIC_WRITE_TEXT);
}
static int nfc_protocol_service_emulate_file_owned(const void *owner,int op){
 if(!owned || snapshot.running || snapshot.state!=NFC_PROTOCOL_STATE_DONE)return ESP_ERR_INVALID_STATE;
 return nfc_protocol_service_start_owned(owner,op);
}
static int nfc_protocol_service_emulate_v_saved_owned(const void *owner){
 if(snapshot.operation!=44)return ESP_ERR_INVALID_STATE;
 return nfc_protocol_service_emulate_file_owned(owner,NFC_PROTOCOL_OP_V_EMULATE);
}
static int nfc_protocol_service_emulate_texkom_owned(const void *owner){
 if(snapshot.operation!=35)return ESP_ERR_INVALID_STATE;
 return nfc_protocol_service_emulate_file_owned(owner,NFC_PROTOCOL_OP_TEXKOM_EMULATE);
}
static int nfc_protocol_service_emulate_plus_owned(const void *owner,bool allow_writes){
 assert(allow_writes);if(snapshot.operation!=NFC_PROTOCOL_OP_PLUS_LOAD)return ESP_ERR_INVALID_STATE;
 return nfc_protocol_service_emulate_file_owned(owner,40);
}
static uint8_t written_block,written_data[4];
static int nfc_protocol_service_write_st25tb_owned(const void *owner,uint8_t block,const uint8_t *data){
 if(snapshot.operation!=NFC_PROTOCOL_OP_ST25TB)return ESP_ERR_INVALID_STATE;
 int error=nfc_protocol_service_emulate_file_owned(owner,10);
 if(!error){written_block=block;memcpy(written_data,data,4);}return error;
}
static int nfc_protocol_service_write_slix_owned(const void *owner){
 if(snapshot.operation!=NFC_PROTOCOL_OP_V_LOAD)return ESP_ERR_INVALID_STATE;
 return nfc_protocol_service_emulate_file_owned(owner,15);
}
static bool copied_aes_key;
static int nfc_protocol_service_write_ul_aes_owned(const void *owner,bool copy_key){
 if(snapshot.operation!=NFC_PROTOCOL_OP_UL_LOAD)return ESP_ERR_INVALID_STATE;
 copied_aes_key=copy_key;return nfc_protocol_service_emulate_file_owned(owner,14);
}
static bool write_encrypted;
static int nfc_protocol_service_write_plus_owned(const void *owner,bool encrypted){
 if(snapshot.operation!=NFC_PROTOCOL_OP_PLUS_LOAD)return ESP_ERR_INVALID_STATE;
 write_encrypted=encrypted;return nfc_protocol_service_emulate_file_owned(owner,13);
}
static int nfc_protocol_service_emulate_v_file_owned(const void *owner,bool mutable){
 assert(mutable);if(snapshot.operation!=NFC_PROTOCOL_OP_V_LOAD)return ESP_ERR_INVALID_STATE;
 return nfc_protocol_service_emulate_file_owned(owner,45);
}
static int nfc_protocol_service_save_v_owned(const void *owner){
 if(snapshot.running || (snapshot.operation!=45&&snapshot.operation!=46))return ESP_ERR_INVALID_STATE;
 return nfc_protocol_service_start_owned(owner,46);
}
static int nfc_protocol_service_save_plus_owned(const void *owner){
 if(snapshot.running || (snapshot.operation!=40&&snapshot.operation!=41))return ESP_ERR_INVALID_STATE;
 return nfc_protocol_service_start_owned(owner,41);
}
static int nfc_protocol_service_emulate_read_owned(const void *owner,int op){
  int previous=op==NFC_PROTOCOL_OP_V_EMULATE?NFC_PROTOCOL_OP_SLIX:
 op==NFC_PROTOCOL_OP_TEXKOM_EMULATE?NFC_PROTOCOL_OP_TEXKOM:
 op==NFC_PROTOCOL_OP_UL_EMULATE?NFC_PROTOCOL_OP_ULTRALIGHT:
 op==NFC_PROTOCOL_OP_DESFIRE_EMULATE?NFC_PROTOCOL_OP_DESFIRE:
 op==NFC_PROTOCOL_OP_FELICA_EMULATE?NFC_PROTOCOL_OP_FELICA:NFC_PROTOCOL_OP_NTAG4XX;
 if(snapshot.operation!=previous)return ESP_ERR_INVALID_STATE;
 return nfc_protocol_service_emulate_file_owned(owner,op);
}
static int nfc_protocol_service_write_t4t_owned(const void *owner){
 return nfc_protocol_service_emulate_file_owned(owner,NFC_PROTOCOL_OP_T4T_WRITE);
}
static int nfc_protocol_service_cancel_owned(const void *owner) {assert(owner); ++cancels;return owned?0:2;}
static int nfc_protocol_service_release_owned(const void *owner) {assert(owner);++releases;if(!owned)return 2;if(!snapshot.running)owned=false;return 0;}
static int nfc_protocol_service_status_owned(const void *owner,nfc_protocol_status_t *out) {
 assert(owner); if(!owned)return 2; *out=snapshot;return 0;
}
static int page_error;
static int page_fixture(size_t page,char *out,size_t cap,size_t *count){
 (void)page;assert(cap>=16);*count=3;strcpy(out,"Page details");return page_error;
}
#define nfc_protocol_service_desfire_page page_fixture
#define nfc_protocol_service_felica_page page_fixture
#define nfc_protocol_service_ntag4xx_page page_fixture
static int nfc_protocol_service_classic_page_owned(const void *owner,size_t page,char *out,size_t cap,size_t *pages) {
 assert(owner);return nfc_protocol_service_desfire_page(page,out,cap,pages);
}
/* PRODUCTION */
int main(void) {
 uint8_t file_request[]={10,'t','.','n','f','c'},file_output[8];
 host_rf_request_t file_req={SPI_ID_NFC_PROTOCOL_START,file_request,sizeof(file_request),file_output,8,0};
 int file_ops[]={NFC_PROTOCOL_OP_UL_LOAD,NFC_PROTOCOL_OP_DESFIRE_LOAD,NFC_PROTOCOL_OP_FELICA_LOAD,NFC_PROTOCOL_OP_NTAG4XX_LOAD,NFC_PROTOCOL_OP_T4T_LOAD};
 for(unsigned i=0;i<5;i++){file_request[0]=10+i;assert(host_nfc_protocol_handle(&file_req)==SPI_STATUS_OK);assert(snapshot.operation==file_ops[i]);assert(strcmp(selected_filename,"t.nfc")==0);assert(file_req.out_length==4);}
 uint8_t em_ticket[4];memcpy(em_ticket,file_output,4);
 host_rf_request_t em_req={SPI_ID_NFC_PROTOCOL_EMULATE,em_ticket,4,file_output,8,0};
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_BUSY);
 snapshot.running=false;snapshot.state=2;
 rf_busy=true;assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_BUSY);rf_busy=false;
 start_error=99;assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_ERROR);start_error=0;
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_OK);
 assert(snapshot.operation==NFC_PROTOCOL_OP_T4T_EMULATE);
 assert(memcmp(em_ticket,file_output,4)!=0);
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_INVALID_ARG);
 file_request[0]=15;assert(host_nfc_protocol_handle(&file_req)==SPI_STATUS_INVALID_ARG);
 file_request[0]=10;file_request[2]=0;assert(host_nfc_protocol_handle(&file_req)==SPI_STATUS_INVALID_ARG);file_request[2]='.';
 mutation_busy=true;assert(host_nfc_protocol_handle(&file_req)==SPI_STATUS_BUSY);mutation_busy=false;
 start_error=2;assert(host_nfc_protocol_handle(&file_req)==SPI_STATUS_BUSY);start_error=0;starts=0;owned=false;

 const uint8_t readers[]={0,3,4,6,7,8};
 const int emulators[]={NFC_PROTOCOL_OP_UL_EMULATE,NFC_PROTOCOL_OP_FELICA_EMULATE,NFC_PROTOCOL_OP_DESFIRE_EMULATE,NFC_PROTOCOL_OP_V_EMULATE,NFC_PROTOCOL_OP_NTAG4XX_EMULATE,NFC_PROTOCOL_OP_TEXKOM_EMULATE};
 for(unsigned i=0;i<sizeof(readers);i++){
  unsigned selector=readers[i];
  uint8_t input=selector,out[8];
  host_rf_request_t read={SPI_ID_NFC_PROTOCOL_START,&input,1,out,8,0};
  assert(host_nfc_protocol_handle(&read)==SPI_STATUS_OK);
  uint8_t ticket[4];memcpy(ticket,out,4);
  host_rf_request_t action={SPI_ID_NFC_PROTOCOL_EMULATE,ticket,4,out,8,0};
  assert(host_nfc_protocol_handle(&action)==SPI_STATUS_BUSY);
  snapshot.running=false;snapshot.state=3;
  assert(host_nfc_protocol_handle(&action)==SPI_STATUS_BUSY);
  snapshot.state=NFC_PROTOCOL_STATE_DONE;
  assert(host_nfc_protocol_handle(&action)==SPI_STATUS_OK);
  assert(snapshot.operation==emulators[i]);
  assert(memcmp(ticket,out,4)!=0);
  assert(host_nfc_protocol_handle(&action)==SPI_STATUS_INVALID_ARG);
 }
 file_request[0]=23;assert(host_nfc_protocol_handle(&file_req)==SPI_STATUS_OK);
 assert(snapshot.operation==NFC_PROTOCOL_OP_V_LOAD);
 memcpy(em_ticket,file_output,4);snapshot.running=false;snapshot.state=2;
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_OK);
 assert(snapshot.operation==NFC_PROTOCOL_OP_V_EMULATE && s_operation==21);
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_INVALID_ARG);
 file_request[0]=25;assert(host_nfc_protocol_handle(&file_req)==SPI_STATUS_OK);
 assert(snapshot.operation==NFC_PROTOCOL_OP_CLASSIC_LOAD);
 memcpy(em_ticket,file_output,4);snapshot.running=false;snapshot.state=2;
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_OK);
 assert(snapshot.operation==NFC_PROTOCOL_OP_CLASSIC_EMULATE && s_operation==26);
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_INVALID_ARG);
 file_request[0]=27;assert(host_nfc_protocol_handle(&file_req)==SPI_STATUS_OK);
 assert(snapshot.operation==NFC_PROTOCOL_OP_PLUS_LOAD);
 memcpy(em_ticket,file_output,4);snapshot.running=false;snapshot.state=2;
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_OK);
 assert(snapshot.operation==NFC_PROTOCOL_OP_PLUS_EMULATE && s_operation==28);
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_INVALID_ARG);
 file_request[0]=27;assert(host_nfc_protocol_handle(&file_req)==SPI_STATUS_OK);
 uint8_t plus_action[5]={29};memcpy(plus_action+1,file_output,4);
 host_rf_request_t plus_req={SPI_ID_NFC_PROTOCOL_START,plus_action,5,file_output,8,0};
 assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_BUSY);
 snapshot.running=false;snapshot.state=2;
 assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_OK);assert(snapshot.operation==40);
 assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_INVALID_ARG);
 plus_action[0]=30;memcpy(plus_action+1,file_output,4);
 assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_BUSY);
 snapshot.running=false;snapshot.state=4;
 assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_OK);assert(snapshot.operation==41);
 assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_INVALID_ARG);
 file_request[0]=23;assert(host_nfc_protocol_handle(&file_req)==SPI_STATUS_OK);
 plus_action[0]=40;memcpy(plus_action+1,file_output,4);
 assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_BUSY);
 snapshot.running=false;snapshot.state=2;
 assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_OK);assert(snapshot.operation==45&&s_operation==40);
 assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_INVALID_ARG);
 plus_action[0]=41;memcpy(plus_action+1,file_output,4);
 assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_BUSY);
 snapshot.running=false;snapshot.state=4;
 assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_OK);assert(snapshot.operation==46&&s_operation==41);
 assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_INVALID_ARG);
 for(unsigned selector=31;selector<=32;++selector){
  file_request[0]=27;assert(host_nfc_protocol_handle(&file_req)==SPI_STATUS_OK);
  plus_action[0]=selector;memcpy(plus_action+1,file_output,4);
  assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_BUSY);
  snapshot.running=false;snapshot.state=2;
  plus_req.length=4;assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_INVALID_ARG);plus_req.length=5;
  assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_OK);
  assert(snapshot.operation==13&&s_operation==selector&&write_encrypted==(selector==31));
  assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_INVALID_ARG);
 }
 uint8_t st_read=5;
 host_rf_request_t st_req={SPI_ID_NFC_PROTOCOL_START,&st_read,1,file_output,8,0};
 assert(host_nfc_protocol_handle(&st_req)==SPI_STATUS_OK);
 uint8_t st_write[10]={33};memcpy(st_write+1,file_output,4);st_write[5]=15;st_write[6]=0xAB;
 st_req.payload=st_write;st_req.length=10;
 assert(host_nfc_protocol_handle(&st_req)==SPI_STATUS_BUSY);
 snapshot.running=false;snapshot.state=2;
 st_req.length=9;assert(host_nfc_protocol_handle(&st_req)==SPI_STATUS_INVALID_ARG);st_req.length=10;
 assert(host_nfc_protocol_handle(&st_req)==SPI_STATUS_OK);
 assert(s_operation==33&&written_block==15&&written_data[0]==0xAB);
 assert(host_nfc_protocol_handle(&st_req)==SPI_STATUS_INVALID_ARG);
 file_request[0]=23;assert(host_nfc_protocol_handle(&file_req)==SPI_STATUS_OK);
 plus_action[0]=34;memcpy(plus_action+1,file_output,4);
 assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_BUSY);
 snapshot.running=false;snapshot.state=2;
 assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_OK);assert(s_operation==34&&snapshot.operation==15);
 assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_INVALID_ARG);
 for(unsigned selector=35;selector<=36;selector++){
  file_request[0]=10;assert(host_nfc_protocol_handle(&file_req)==SPI_STATUS_OK);
  plus_action[0]=selector;memcpy(plus_action+1,file_output,4);
  assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_BUSY);
  snapshot.running=false;snapshot.state=2;
  assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_OK);
  assert(s_operation==selector&&snapshot.operation==14&&copied_aes_key==(selector==36));
  assert(host_nfc_protocol_handle(&plus_req)==SPI_STATUS_INVALID_ARG);
 }
 uint8_t classic_write[514]={38};memset(classic_write+1,'A',513);
 host_rf_request_t cw={SPI_ID_NFC_PROTOCOL_START,classic_write,514,file_output,8,0};
 assert(host_nfc_protocol_handle(&cw)==SPI_STATUS_INVALID_ARG);
 cw.length=1;assert(host_nfc_protocol_handle(&cw)==SPI_STATUS_INVALID_ARG);
 cw.length=513;classic_write[200]=0;
 assert(host_nfc_protocol_handle(&cw)==SPI_STATUS_INVALID_ARG);classic_write[200]='A';
 rf_busy=true;assert(host_nfc_protocol_handle(&cw)==SPI_STATUS_BUSY);rf_busy=false;
 start_error=ESP_ERR_INVALID_STATE;assert(host_nfc_protocol_handle(&cw)==SPI_STATUS_BUSY);start_error=0;
 cw.capacity=3;assert(host_nfc_protocol_handle(&cw)==SPI_STATUS_INVALID_ARG);cw.capacity=8;
 assert(host_nfc_protocol_handle(&cw)==SPI_STATUS_OK);
 assert(strlen(written_text)==512&&snapshot.operation==43&&s_operation==38&&cw.out_length==4);
 uint32_t text_ticket=s_ticket;
 classic_write[0]=37;memcpy(classic_write+1,"mf_test.bin",11);cw.length=12;
 assert(host_nfc_protocol_handle(&cw)==SPI_STATUS_OK);
 assert(snapshot.operation==42&&s_operation==37&&s_ticket!=text_ticket);
 assert(strcmp(selected_filename,"mf_test.bin")==0);
 uint8_t card[51]={24,2};memcpy(card+2,"Saved Texkom",13);card[34]=12;card[35]=4;
 card[36]=0x12;card[46]=0x44;card[48]=8;card[49]=8;
 host_rf_request_t card_req={SPI_ID_NFC_PROTOCOL_START,card,sizeof(card),file_output,8,0};
 card_req.length--;assert(host_nfc_protocol_handle(&card_req)==SPI_STATUS_INVALID_ARG);card_req.length++;
 card[35]=11;assert(host_nfc_protocol_handle(&card_req)==SPI_STATUS_INVALID_ARG);card[35]=4;
 card[1]=16;assert(host_nfc_protocol_handle(&card_req)==SPI_STATUS_INVALID_ARG);card[1]=2;
 mutation_busy=true;assert(host_nfc_protocol_handle(&card_req)==SPI_STATUS_BUSY);mutation_busy=false;
 assert(host_nfc_protocol_handle(&card_req)==SPI_STATUS_OK);
 assert(selected_index==2 && selected_card.protocol==12 && selected_card.uid[0]==0x12);
 assert(selected_card.atqa[0]==0x44 && selected_card.sak==8 && selected_card.payload_len==8);
 assert(strcmp(selected_card.name,"Saved Texkom")==0);
 memcpy(em_ticket,file_output,4);
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_BUSY);
 snapshot.running=false;snapshot.state=2;
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_OK);
 assert(snapshot.operation==NFC_PROTOCOL_OP_TEXKOM_EMULATE && s_operation==22);
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_INVALID_ARG);
 card[0]=39;card[34]=11;card[35]=8;card[49]=23;
 assert(host_nfc_protocol_handle(&card_req)==SPI_STATUS_OK);
 assert(snapshot.operation==44&&s_operation==39&&selected_card.protocol==11);
 memcpy(em_ticket,file_output,4);
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_BUSY);
 snapshot.running=false;snapshot.state=2;
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_OK);
 assert(snapshot.operation==NFC_PROTOCOL_OP_V_EMULATE&&s_operation==21);
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_INVALID_ARG);
 uint8_t auth[18]={0,3};memset(auth+2,0xab,16);
 uint8_t auth_out[8];host_rf_request_t auth_req={SPI_ID_NFC_PROTOCOL_START,auth,18,auth_out,8,0};
 assert(host_nfc_protocol_handle(&auth_req)==SPI_STATUS_OK);assert(received_credentials.has_key&&received_credentials.secure&&received_credentials.key[0]==0xab);
 auth[0]=3;assert(host_nfc_protocol_handle(&auth_req)==SPI_STATUS_INVALID_ARG);
 auth[1]=1;assert(host_nfc_protocol_handle(&auth_req)==SPI_STATUS_OK);
 auth[0]=4;assert(host_nfc_protocol_handle(&auth_req)==SPI_STATUS_INVALID_ARG);
 uint8_t slix_auth[22]={6,0x15};memset(slix_auth+2,0x5a,20);
 host_rf_request_t slix_req={SPI_ID_NFC_PROTOCOL_START,slix_auth,22,auth_out,8,0};
 assert(host_nfc_protocol_handle(&slix_req)==SPI_STATUS_OK);
 assert(received_credentials.slix_mask==0x15&&received_credentials.slix_passwords[4][3]==0x5a);
 slix_auth[1]=0x20;assert(host_nfc_protocol_handle(&slix_req)==SPI_STATUS_INVALID_ARG);
 slix_auth[1]=1;slix_auth[0]=0;assert(host_nfc_protocol_handle(&slix_req)==SPI_STATUS_INVALID_ARG);
 slix_auth[0]=6;slix_req.length=21;assert(host_nfc_protocol_handle(&slix_req)==SPI_STATUS_INVALID_ARG);
 slix_req.length=1;assert(host_nfc_protocol_handle(&slix_req)==SPI_STATUS_OK);
 assert(received_credentials.slix_mask==0&&!received_credentials.has_key);
 starts=0;owned=false;memset(&snapshot,0,sizeof(snapshot));
 uint8_t out[900], op=0, ticket[4]; memset(out,0xaa,sizeof(out));
 host_rf_request_t req={SPI_ID_NFC_PROTOCOL_START,&op,1,out,sizeof(out),0};
 assert(host_nfc_protocol_handle(NULL)==SPI_STATUS_INVALID_ARG);
 req.length=0;assert(host_nfc_protocol_handle(&req)==SPI_STATUS_INVALID_ARG);req.length=1;
 op=10;assert(host_nfc_protocol_handle(&req)==SPI_STATUS_INVALID_ARG);op=0;
 rf_busy=true;assert(host_nfc_protocol_handle(&req)==SPI_STATUS_BUSY);rf_busy=false;
 mutation_busy=true;assert(host_nfc_protocol_handle(&req)==SPI_STATUS_BUSY);mutation_busy=false;
 assert(starts==0);
 start_error=2;assert(host_nfc_protocol_handle(&req)==SPI_STATUS_BUSY);
 start_error=99;assert(host_nfc_protocol_handle(&req)==SPI_STATUS_ERROR);
 start_error=0;assert(host_nfc_protocol_handle(&req)==SPI_STATUS_OK);
 assert(req.out_length==4 && snapshot.operation==NFC_PROTOCOL_OP_ULTRALIGHT);
 memcpy(ticket,out,4);assert(host_nfc_protocol_is_active());assert(!host_link_operations_are_idle());
 req.command=SPI_ID_NFC_PROTOCOL_STATUS;req.payload=ticket;req.length=4;
 req.capacity=1;assert(host_nfc_protocol_handle(&req)==SPI_STATUS_INVALID_ARG);req.capacity=sizeof(out);
 ticket[0]++;assert(host_nfc_protocol_handle(&req)==SPI_STATUS_INVALID_ARG);ticket[0]--;
 snapshot.result.line_count=255;memset(snapshot.result.heading,'H',32);
 memset(snapshot.result.lines,'L',sizeof(snapshot.result.lines));
 snapshot.error=-1;
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_OK);
 assert(req.out_length==492 && out[4]==1 && out[5]==1 && out[6]==0 && out[7]==7);
 assert(out[43]==0 && out[491]==0 && out[492]==0xaa);
 int32_t error=0;memcpy(&error,out+8,4);assert(error==-1);
 req.command=SPI_ID_NFC_PROTOCOL_STOP;assert(host_nfc_protocol_handle(&req)==SPI_STATUS_OK);
 assert(cancels==1 && releases==0 && host_nfc_protocol_is_active());
 snapshot.running=false;snapshot.state=2;assert(host_link_operations_are_idle());
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_OK);assert(out[4]==0 && out[5]==2);
 req.payload=NULL;req.length=0;assert(host_nfc_protocol_handle(&req)==SPI_STATUS_OK);
 owned=false;assert(!host_nfc_protocol_is_active());
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_OK);
 assert(req.out_length==492 && out[4]==0);
 for(size_t i=0;i<req.out_length;++i)assert(out[i]==0);
 const int expected[]={NFC_PROTOCOL_OP_ULTRALIGHT,NFC_PROTOCOL_OP_NDEF,NFC_PROTOCOL_OP_ISO15693,
 NFC_PROTOCOL_OP_FELICA,NFC_PROTOCOL_OP_DESFIRE,NFC_PROTOCOL_OP_ST25TB,NFC_PROTOCOL_OP_SLIX,
 NFC_PROTOCOL_OP_NTAG4XX,NFC_PROTOCOL_OP_TEXKOM,NFC_PROTOCOL_OP_PLUS};
 for(op=0;op<sizeof(expected)/sizeof(expected[0]);++op){
  req.command=SPI_ID_NFC_PROTOCOL_START;req.payload=&op;req.length=1;
  assert(host_nfc_protocol_handle(&req)==SPI_STATUS_OK);
  assert(snapshot.operation==expected[op]);memcpy(ticket,out,4);
  req.command=SPI_ID_NFC_PROTOCOL_STATUS;req.payload=ticket;req.length=4;
  assert(host_nfc_protocol_handle(&req)==SPI_STATUS_OK && out[6]==op);
  snapshot.running=false;snapshot.state=2;
 }
 uint8_t page_request[6]={0};memcpy(page_request,ticket,4);
 req.command=SPI_ID_NFC_PROTOCOL_PAGE;req.payload=page_request;req.length=6;
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_UNSUPPORTED);
 snapshot.operation=NFC_PROTOCOL_OP_DESFIRE;
 snapshot.running=true;assert(host_nfc_protocol_handle(&req)==SPI_STATUS_BUSY);snapshot.running=false;
 snapshot.state=3;assert(host_nfc_protocol_handle(&req)==SPI_STATUS_INVALID_ARG);snapshot.state=2;
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_OK);
 assert(out[6]==3 && strcmp((char *)out+8,"Page details")==0);
 assert(req.out_length==8+strlen("Page details")+1);
 page_request[4]=3;assert(host_nfc_protocol_handle(&req)==SPI_STATUS_INVALID_ARG);page_request[4]=0;
 page_error=99;assert(host_nfc_protocol_handle(&req)==SPI_STATUS_ERROR);page_error=0;
 page_request[0]++;assert(host_nfc_protocol_handle(&req)==SPI_STATUS_INVALID_ARG);
 file_request[0]=10;
 assert(host_nfc_protocol_handle(&file_req)==SPI_STATUS_OK);
 memcpy(em_ticket,file_output,4);snapshot.running=false;snapshot.state=2;
 host_nfc_protocol_disconnect();
 assert(releases==1 && !owned);
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_INVALID_ARG);
 memcpy(em_ticket,&s_ticket,4);
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_INVALID_ARG);
 assert(host_nfc_protocol_handle(&file_req)==SPI_STATUS_OK);
 memcpy(em_ticket,file_output,4);snapshot.running=false;snapshot.state=2;
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_OK);
 host_nfc_protocol_disconnect();assert(releases==2 && host_nfc_protocol_is_active());
 snapshot.running=false;snapshot.state=2;file_request[0]=10;
 assert(host_nfc_protocol_handle(&file_req)==SPI_STATUS_OK);
 memcpy(em_ticket,file_output,4);snapshot.running=false;snapshot.state=2;
 em_req.command=SPI_ID_NFC_PROTOCOL_WRITE_T4T;
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_INVALID_ARG);
 file_request[0]=14;assert(host_nfc_protocol_handle(&file_req)==SPI_STATUS_OK);
 memcpy(em_ticket,file_output,4);snapshot.running=false;snapshot.state=2;
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_OK);
 assert(snapshot.operation==NFC_PROTOCOL_OP_T4T_WRITE && s_operation==20);
 assert(host_nfc_protocol_handle(&em_req)==SPI_STATUS_INVALID_ARG);
 uint8_t create_request[2]={46,1};
 host_rf_request_t create_req={.command=SPI_ID_NFC_PROTOCOL_START,.payload=create_request,.length=1,.out=out,.capacity=sizeof(out)};
 assert(host_nfc_protocol_handle(&create_req)==SPI_STATUS_INVALID_ARG);
 create_req.length=2;create_request[1]=0;
 assert(host_nfc_protocol_handle(&create_req)==SPI_STATUS_INVALID_ARG);
 create_request[1]=2;
 assert(host_nfc_protocol_handle(&create_req)==SPI_STATUS_INVALID_ARG);
 create_request[1]=1;rf_busy=true;
 assert(host_nfc_protocol_handle(&create_req)==SPI_STATUS_BUSY);rf_busy=false;
 snapshot.running=false;
 assert(host_nfc_protocol_handle(&create_req)==SPI_STATUS_OK);
 assert(snapshot.operation==NFC_PROTOCOL_OP_T4T_CREATE && s_operation==46);
 uint8_t classic_request[5]={42};
 req=(host_rf_request_t){.command=SPI_ID_NFC_PROTOCOL_START,.payload=classic_request,.length=1,.out=out,.capacity=sizeof(out)};
 snapshot.running=false;
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_OK && s_operation==42);
 assert(snapshot.operation==NFC_PROTOCOL_OP_CLASSIC_READ);
 uint32_t capture_ticket=s_ticket;
 memcpy(page_request,&capture_ticket,4);page_request[4]=page_request[5]=0;
 req.command=SPI_ID_NFC_PROTOCOL_PAGE;req.payload=page_request;req.length=6;
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_BUSY);
 snapshot.running=false;snapshot.state=NFC_PROTOCOL_STATE_CANCELLED;
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_OK);
 snapshot.state=NFC_PROTOCOL_STATE_ERROR;
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_OK);
 snapshot.operation=NFC_PROTOCOL_OP_DESFIRE;
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_INVALID_ARG);
 snapshot.operation=NFC_PROTOCOL_OP_CLASSIC_READ;
 classic_request[0]=43;memcpy(classic_request+1,&capture_ticket,4);
 req.command=SPI_ID_NFC_PROTOCOL_START;req.payload=classic_request;req.length=5;
 classic_request[1]++;
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_INVALID_ARG);classic_request[1]--;
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_OK && s_operation==43);
 assert(snapshot.operation==NFC_PROTOCOL_OP_CLASSIC_SAVE);
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_INVALID_ARG);
 snapshot.running=false;snapshot.state=NFC_PROTOCOL_STATE_ERROR;
 memcpy(classic_request+1,&s_ticket,4);
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_OK);
 classic_request[0]=44;memcpy(classic_request+1,&s_ticket,4);
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_BUSY);
 snapshot.running=false;
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_OK && !owned && !s_has_session);
 int released_count=releases;
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_OK && releases==released_count);
 classic_request[0]=42;req.length=1;
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_OK);
 classic_request[0]=44;req.length=5;
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_INVALID_ARG);
 host_nfc_protocol_disconnect();snapshot.running=false;owned=false;
 uint8_t matching[21]={45,25,6,4,0x42};memcpy(matching+14,"tag.nfc",7);
 req.command=SPI_ID_NFC_PROTOCOL_START;req.payload=matching;req.length=sizeof(matching);req.capacity=sizeof(out);
 assert(host_nfc_protocol_handle(&req)==SPI_STATUS_OK);
 assert(selected_card.protocol==6&&selected_card.uid_len==4&&selected_card.uid[0]==0x42);
 assert(strcmp(selected_filename,"tag.nfc")==0&&snapshot.operation==NFC_PROTOCOL_OP_CLASSIC_LOAD);
 return 0;
}
"""
    core = (SOURCE.parent / "host_link.c").read_text()
    idle = ""
    for signature in ["bool host_link_peripherals_are_idle(void) {", "bool host_link_operations_are_idle(void) {"]:
        start = core.index(signature)
        idle += core[start:core.index("\n}", start) + 2] + "\n"
    present = {"host_rf_is_active", "host_nfc_mutation_is_active", "host_nfc_protocol_is_active", "host_link_peripherals_are_idle"}
    mocks = "\n".join(f"static bool {name}(void) {{ return false; }}"
                      for name in sorted(set(re.findall(r"([a-z_][a-z_0-9]*)\(\)", idle)) - present))
    idle_setup = "#define atomic_load(p) (*(p))\nstatic bool s_has_tracker_session, s_has_gatt_session;\n"
    fixture = fixture.replace("/* PRODUCTION */", production + idle_setup + mocks + idle)
    fixture = SOURCE.read_text().split('#include')[0] + fixture
    with tempfile.TemporaryDirectory(prefix="host-nfc-protocol-") as temp:
        path = Path(temp)
        (path / "test.c").write_text(fixture)
        subprocess.run(["cc", "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra",
                        "-Werror", "-Wno-unused-function", "-fsanitize=address,undefined",
                        "-fno-sanitize-recover=all", str(path / "test.c"), "-o", str(path / "test")], check=True)
        subprocess.run([str(path / "test")], check=True, timeout=10)
    print("Host NFC protocol dispatcher tests passed")


if __name__ == "__main__":
    main()
