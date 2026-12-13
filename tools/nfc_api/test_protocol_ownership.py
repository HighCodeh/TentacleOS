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


"""Exercise NFC protocol owner isolation using production entry points."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "firmware_p4/components/Applications/nfc/nfc_protocol_service.c"


def extract(text, signature):
    start = text.index(signature)
    opening = text.index("{", start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (text[end] == "{") - (text[end] == "}")
        end += 1
    return text[start:end]


def main():
    source = SOURCE.read_text()
    signatures = [
        "static nfc_protocol_classic_capture_t *detach_classic_capture(",
        "static void clear_read_credentials(",
        "static const uint8_t *selected_read_key(",
        "static hb_nfc_err_t start_operation(",
        "hb_nfc_err_t nfc_protocol_service_start_read_owned(",
        "hb_nfc_err_t nfc_protocol_service_start_file_owned(",
        "hb_nfc_err_t nfc_protocol_service_start_matching_file_owned(",
        "static bool matches_file_identity(",
        "hb_nfc_err_t nfc_protocol_service_load_v_owned(",
        "hb_nfc_err_t nfc_protocol_service_emulate_v_saved_owned(",
        "hb_nfc_err_t nfc_protocol_service_emulate_v_file_owned(",
        "hb_nfc_err_t nfc_protocol_service_load_texkom_owned(",
        "hb_nfc_err_t nfc_protocol_service_emulate_texkom_owned(",
        "hb_nfc_err_t nfc_protocol_service_emulate_plus_owned(",
        "hb_nfc_err_t nfc_protocol_service_save_v_owned(",
        "hb_nfc_err_t nfc_protocol_service_save_plus_owned(",
        "hb_nfc_err_t nfc_protocol_service_write_plus_owned(",
        "hb_nfc_err_t nfc_protocol_service_write_st25tb_owned(",
        "hb_nfc_err_t nfc_protocol_service_write_slix_owned(",
        "hb_nfc_err_t nfc_protocol_service_write_ul_aes_owned(",
        "hb_nfc_err_t nfc_protocol_service_write_classic_text_owned(",
        "hb_nfc_err_t nfc_protocol_service_emulate_file_owned(",
        "hb_nfc_err_t nfc_protocol_service_emulate_read_owned(",
        "hb_nfc_err_t nfc_protocol_service_write_t4t_owned(",
        "hb_nfc_err_t nfc_protocol_service_start_owned(",
        "hb_nfc_err_t nfc_protocol_service_start(",
        "esp_err_t nfc_protocol_service_cancel_owned(",
        "esp_err_t nfc_protocol_service_release_owned(",
        "void nfc_protocol_service_cancel(",
        "esp_err_t nfc_protocol_service_status_owned(",
        "void nfc_protocol_service_stop(",
    ]
    options_end = source.index("} nfc_protocol_start_options_t;") + len("} nfc_protocol_start_options_t;")
    options_start = source.rfind("typedef struct {", 0, options_end)
    production = source[options_start:options_end] + "\n" + "\n".join(extract(source, item) for item in signatures)
    worker = extract(source, "static void protocol_task(")
    completion = worker[worker.rindex("  portENTER_CRITICAL(&s_mux);"):]
    production += "\nstatic void complete_worker(bool cancelled, int err, int result) {\n  nfc_protocol_classic_capture_t *retired = NULL;\n" + completion
    fixture = r"""
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
typedef int esp_err_t;
typedef int hb_nfc_err_t;
typedef int nfc_protocol_op_t;
typedef struct { int operation, state, error, result; bool running; } nfc_protocol_status_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_STATE 2
#define HB_NFC_ERR_PARAM 3
#define HB_NFC_ERR_INTERNAL 4
#define HB_NFC_OK 0
#define NFC_PROTOCOL_OP_TEXKOM 8
#define NFC_PROTOCOL_OP_TEXKOM_EMULATE 9
#define NFC_PROTOCOL_OP_SLIX 6
#define NFC_PROTOCOL_OP_V_EMULATE 11
#define NFC_PROTOCOL_OP_V_LOAD 34
#define NFC_PROTOCOL_OP_TEXKOM_LOAD 35
#define NFC_PROTOCOL_OP_CLASSIC_LOAD 36
#define NFC_PROTOCOL_OP_CLASSIC_EMULATE 37
#define NFC_PROTOCOL_OP_UL_AES_WRITE 14
static bool s_aes_write_pending,s_aes_write_loaded,s_aes_copy_key;
#define NFC_PROTOCOL_OP_SLIX_WRITE 15
static bool s_slix_write_loaded,s_slix_write_pending;
#define NFC_PROTOCOL_OP_ST25TB 5
#define NFC_PROTOCOL_OP_ST25TB_WRITE 10
#define ST25TB_WRITE_DATA_SIZE 4
static bool s_has_st25tb,s_st25tb_write_pending;
static uint16_t s_st25tb_blocks;
static uint8_t s_st25tb_write_block,s_st25tb_write_data[4];
#define NFC_PROTOCOL_OP_PLUS_WRITE 13
#define NFC_PROTOCOL_OP_PLUS_LOAD 38
#define NFC_PROTOCOL_OP_PLUS_EMULATE 39
#define NFC_PROTOCOL_OP_PLUS_EMULATE_MUTABLE 40
#define NFC_PROTOCOL_OP_PLUS_SAVE 41
#define NFC_PROTOCOL_OP_CLASSIC_WRITE_DUMP 42
#define NFC_PROTOCOL_OP_CLASSIC_WRITE_TEXT 43
#define NFC_PROTOCOL_OP_V_STORE_LOAD 44
#define NFC_PROTOCOL_OP_V_EMULATE_MUTABLE 45
#define NFC_PROTOCOL_OP_V_SAVE 46
#define NFC_PROTOCOL_OP_CLASSIC_READ 47
#define NFC_PROTOCOL_OP_CLASSIC_SAVE 48
#define NFC_PROTOCOL_OP_COUNT 49
typedef struct {struct {int blocks_read,keys_a_found,keys_b_found;} dump;} nfc_protocol_classic_capture_t;
static nfc_protocol_classic_capture_t *s_classic_capture;
#define NFC_STORE_PAYLOAD_MAX 2048
#define NFC_V_DUMP_HEADER_SIZE 7
#define HB_PROTO_ISO15693 5
#define HB_PROTO_MF_CLASSIC 6
#define HB_PROTO_MF_PLUS 8
#define HB_PROTO_MF_ULTRALIGHT 7
#define HB_PROTO_SLIX 11
struct {uint8_t uid[8];} s_v_card;
static uint8_t s_v_index;
#define NFC_MFC_NDEF_TEXT_MAX 512
static char s_mfc_write_text[513],s_mfc_write_path[192];
#define NFC_STORE_MAX_ENTRIES 16
#define HB_PROTO_TEXKOM 12
#define TEXKOM_FRAME_SIZE 8
typedef struct {char name[32];int protocol;uint8_t uid[10],uid_len,atqa[2],sak;size_t payload_len;} nfc_store_info_t;
static nfc_store_info_t s_texkom_expected,s_v_expected,s_file_identity;
static bool s_has_file_identity;
static uint8_t s_texkom_index;
static bool s_has_texkom;
#define NFC_PROTOCOL_OP_UL_EMULATE 30
#define NFC_PROTOCOL_OP_DESFIRE_EMULATE 19
#define NFC_PROTOCOL_OP_FELICA_EMULATE 21
#define NFC_PROTOCOL_OP_NTAG4XX_EMULATE 23
#define NFC_PROTOCOL_OP_T4T_EMULATE 25
#define NFC_PROTOCOL_OP_T4T_WRITE 26
#define NFC_PROTOCOL_OP_UL_LOAD 28
#define NFC_PROTOCOL_OP_DESFIRE_LOAD 18
#define NFC_PROTOCOL_OP_FELICA_LOAD 20
#define NFC_PROTOCOL_OP_NTAG4XX_LOAD 22
#define NFC_PROTOCOL_OP_T4T_LOAD 24
#define NFC_ARCHIVE_PATH_SIZE 128
#define NFC_ARCHIVE_DIRECTORY "/sdcard/nfc/dumps"
static char s_ul_load_path[128],s_desfire_path[128],s_felica_path[128],s_ntag4xx_path[128],s_t4t_path[128];
static bool s_has_plus_profile,s_plus_result_valid;
static bool s_plus_write_loaded,s_plus_write_pending,s_plus_write_encrypted;
static char s_plus_load_path[128];
static bool s_has_classic;
static char s_classic_path[128];
static char s_v_load_path[128];
static bool s_has_v;
static bool s_has_ul_card,s_has_desfire,s_has_felica,s_has_ntag4xx,s_has_t4t;
#define NFC_PROTOCOL_STATE_RUNNING 1
#define NFC_PROTOCOL_STATE_ERROR 3
#define NFC_PROTOCOL_STATE_DONE 2
#define NFC_PROTOCOL_STATE_CANCELLED 4
#define PROTOCOL_TASK_STACK 6144
#define SYS_PRIO_SERVICE_HI 5
#define SYS_CORE_RADIO 0
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
static int s_mux, locked, create_ok = 1, delays;
static const uint8_t NATIVE_OWNER;
static const void *s_owner;
static bool s_release_pending;
static bool s_cancel, s_v_result_valid;
#define NFC_PROTOCOL_OP_DESFIRE 0
#define NFC_PROTOCOL_OP_NTAG4XX 7
#define NFC_PROTOCOL_OP_PLUS 12
#define NFC_PROTOCOL_OP_FELICA 4
#define NFC_PROTOCOL_OP_ULTRALIGHT 2
#define NFC_PROTOCOL_SLIX_PASSWORD_COUNT 5U
#define NFC_PROTOCOL_SLIX_PASSWORD_BYTES 4U
#define NFC_PROTOCOL_SLIX_PASSWORD_MASK 0x1FU
typedef struct {bool has_key,secure;uint8_t key[16];uint8_t slix_mask,slix_passwords[5][4];} nfc_protocol_read_credentials_t;
static nfc_protocol_read_credentials_t s_read_credentials;
static bool s_is_scoped_read;
static nfc_protocol_status_t s_status;
#define portENTER_CRITICAL(m) do { (void)(m); assert(!locked); locked=1; } while (0)
#define portEXIT_CRITICAL(m) do { (void)(m); assert(locked); locked=0; } while (0)
static void protocol_task(void *arg) {(void)arg;}
static void vTaskDelete(void *arg) {(void)arg;assert(!locked);}
static int xTaskCreatePinnedToCore(void (*task)(void *), const char *name,
    int stack, void *arg, int priority, void *handle, int core) {
    (void)task; (void)name; (void)stack; (void)arg; (void)priority;
    (void)handle; (void)core; assert(!locked); return create_ok;
}
static void vTaskDelay(int ticks) {(void)ticks; ++delays; s_status.running=false;}
/* PRODUCTION */
int main(void) {
    static const uint8_t remote, other;
    nfc_store_info_t card={.name="Saved",.protocol=HB_PROTO_TEXKOM,.uid={1,2,3,4},.uid_len=4,.payload_len=TEXKOM_FRAME_SIZE};
    assert(nfc_protocol_service_start_owned(&remote,NFC_PROTOCOL_OP_TEXKOM_LOAD)==HB_NFC_ERR_PARAM);
    assert(nfc_protocol_service_load_texkom_owned(&remote,16,&card)==HB_NFC_ERR_PARAM);
    assert(nfc_protocol_service_load_texkom_owned(&remote,0,NULL)==HB_NFC_ERR_PARAM);
    s_has_texkom=true;
    assert(nfc_protocol_service_load_texkom_owned(&remote,2,&card)==HB_NFC_OK);
    assert(!s_has_texkom&&s_texkom_index==2&&s_texkom_expected.uid[0]==1);
    card.uid[0]=9;assert(s_texkom_expected.uid[0]==1);
    assert(nfc_protocol_service_load_texkom_owned(&other,3,&card)==ESP_ERR_INVALID_STATE);
    assert(s_texkom_index==2&&s_texkom_expected.uid[0]==1);
    assert(nfc_protocol_service_emulate_texkom_owned(&remote)==ESP_ERR_INVALID_STATE);
    complete_worker(false,0,0);
    assert(nfc_protocol_service_emulate_texkom_owned(&other)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_emulate_texkom_owned(&remote)==HB_NFC_OK);
    complete_worker(false,0,0);
    assert(nfc_protocol_service_emulate_texkom_owned(&remote)==ESP_ERR_INVALID_STATE);
    nfc_store_info_t vcard={.name="V saved",.protocol=HB_PROTO_SLIX,.uid={1,2,3,4,5,6,7,8},.uid_len=8,.payload_len=23};
    assert(nfc_protocol_service_load_v_owned(&remote,0,NULL)==HB_NFC_ERR_PARAM);
    assert(nfc_protocol_service_load_v_owned(&remote,16,&vcard)==HB_NFC_ERR_PARAM);
    vcard.uid_len=4;assert(nfc_protocol_service_load_v_owned(&remote,0,&vcard)==HB_NFC_ERR_PARAM);vcard.uid_len=8;
    vcard.payload_len=2049;assert(nfc_protocol_service_load_v_owned(&remote,0,&vcard)==HB_NFC_ERR_PARAM);vcard.payload_len=23;
    assert(nfc_protocol_service_load_v_owned(&remote,3,&vcard)==HB_NFC_OK);
    vcard.uid[0]=9;assert(s_v_expected.uid[0]==1&&s_v_index==3&&!s_has_v);
    assert(nfc_protocol_service_load_v_owned(&other,4,&vcard)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_emulate_v_saved_owned(&remote)==ESP_ERR_INVALID_STATE);
    complete_worker(false,0,0);
    assert(nfc_protocol_service_emulate_v_saved_owned(&other)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_emulate_v_saved_owned(&remote)==HB_NFC_OK);
    complete_worker(false,0,0);
    assert(nfc_protocol_service_emulate_v_saved_owned(&remote)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_emulate_v_file_owned(&remote,true)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_start_file_owned(&remote,NFC_PROTOCOL_OP_V_LOAD,"v.nfc")==HB_NFC_OK);
    assert(nfc_protocol_service_emulate_v_file_owned(&remote,true)==ESP_ERR_INVALID_STATE);
    complete_worker(false,0,0);
    assert(nfc_protocol_service_emulate_v_file_owned(&other,true)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_emulate_v_file_owned(&remote,true)==HB_NFC_OK);
    assert(s_status.operation==NFC_PROTOCOL_OP_V_EMULATE_MUTABLE);
    assert(nfc_protocol_service_save_v_owned(&remote)==ESP_ERR_INVALID_STATE);
    complete_worker(true,0,0);s_v_result_valid=true;
    assert(nfc_protocol_service_save_v_owned(&other)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_save_v_owned(&remote)==HB_NFC_OK&&s_v_result_valid);
    assert(nfc_protocol_service_save_v_owned(&remote)==ESP_ERR_INVALID_STATE);
    complete_worker(false,1,0);
    assert(nfc_protocol_service_save_v_owned(&remote)==HB_NFC_OK&&s_v_result_valid);
    complete_worker(false,0,0);s_v_result_valid=false;
    assert(nfc_protocol_service_save_v_owned(&remote)==ESP_ERR_INVALID_STATE);
    int readers[]={NFC_PROTOCOL_OP_TEXKOM,NFC_PROTOCOL_OP_SLIX,NFC_PROTOCOL_OP_ULTRALIGHT,NFC_PROTOCOL_OP_DESFIRE,NFC_PROTOCOL_OP_FELICA,NFC_PROTOCOL_OP_NTAG4XX};
    int read_emulators[]={NFC_PROTOCOL_OP_TEXKOM_EMULATE,NFC_PROTOCOL_OP_V_EMULATE,NFC_PROTOCOL_OP_UL_EMULATE,NFC_PROTOCOL_OP_DESFIRE_EMULATE,NFC_PROTOCOL_OP_FELICA_EMULATE,NFC_PROTOCOL_OP_NTAG4XX_EMULATE};
    for(unsigned i=0;i<6;i++) {
      assert(nfc_protocol_service_start_owned(&remote,readers[i])==HB_NFC_OK);
      assert(nfc_protocol_service_emulate_read_owned(&remote,read_emulators[i])==ESP_ERR_INVALID_STATE);
      complete_worker(false,HB_NFC_OK,0);
      assert(nfc_protocol_service_emulate_read_owned(&other,read_emulators[i])==ESP_ERR_INVALID_STATE);
      assert(nfc_protocol_service_emulate_read_owned(&remote,read_emulators[(i+1)%6])==ESP_ERR_INVALID_STATE);
      assert(nfc_protocol_service_emulate_read_owned(&remote,read_emulators[i])==HB_NFC_OK);
      assert(s_status.operation==read_emulators[i]);complete_worker(false,HB_NFC_OK,0);
      assert(nfc_protocol_service_emulate_read_owned(&remote,read_emulators[i])==ESP_ERR_INVALID_STATE);
      assert(nfc_protocol_service_start_file_owned(&remote,NFC_PROTOCOL_OP_PLUS_LOAD,"plus.nfc")==HB_NFC_OK);
    assert(nfc_protocol_service_emulate_plus_owned(&remote,true)==ESP_ERR_INVALID_STATE);
    complete_worker(false,0,0);
    assert(nfc_protocol_service_emulate_plus_owned(&other,true)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_emulate_plus_owned(&remote,true)==HB_NFC_OK);
    assert(s_status.operation==NFC_PROTOCOL_OP_PLUS_EMULATE_MUTABLE);
    complete_worker(true,0,0);
    assert(nfc_protocol_service_save_plus_owned(&remote)==ESP_ERR_INVALID_STATE);
    s_plus_result_valid=true;
    assert(nfc_protocol_service_save_plus_owned(&other)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_save_plus_owned(&remote)==HB_NFC_OK);
    assert(nfc_protocol_service_save_plus_owned(&remote)==ESP_ERR_INVALID_STATE);
    complete_worker(false,1,0);
    assert(nfc_protocol_service_save_plus_owned(&remote)==HB_NFC_OK);
    complete_worker(false,0,0);s_plus_result_valid=false;
    assert(nfc_protocol_service_save_plus_owned(&remote)==ESP_ERR_INVALID_STATE);
    for(unsigned outcome=0;outcome<2;outcome++) {
        assert(nfc_protocol_service_start_owned(&remote,readers[i])==HB_NFC_OK);
        complete_worker(outcome==0,outcome?HB_NFC_ERR_INTERNAL:HB_NFC_OK,0);
        assert(nfc_protocol_service_emulate_read_owned(&remote,read_emulators[i])==ESP_ERR_INVALID_STATE);
      }
    }
    assert(nfc_protocol_service_emulate_read_owned(&remote,NFC_PROTOCOL_OP_T4T_EMULATE)==HB_NFC_ERR_PARAM);
    int emulators[]={NFC_PROTOCOL_OP_UL_EMULATE,NFC_PROTOCOL_OP_DESFIRE_EMULATE,NFC_PROTOCOL_OP_FELICA_EMULATE,NFC_PROTOCOL_OP_NTAG4XX_EMULATE,NFC_PROTOCOL_OP_T4T_EMULATE,NFC_PROTOCOL_OP_V_EMULATE,NFC_PROTOCOL_OP_CLASSIC_EMULATE,NFC_PROTOCOL_OP_PLUS_EMULATE};
    assert(nfc_protocol_service_write_plus_owned(&remote,true)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_start_file_owned(&remote,NFC_PROTOCOL_OP_PLUS_LOAD,"plus.nfc")==HB_NFC_OK);
    assert(nfc_protocol_service_write_plus_owned(&remote,true)==ESP_ERR_INVALID_STATE);
    complete_worker(false,0,0);s_has_plus_profile=true;
    assert(nfc_protocol_service_write_plus_owned(&NATIVE_OWNER,true)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_write_plus_owned(&remote,false)==HB_NFC_OK);
    assert(s_plus_write_loaded&&s_plus_write_pending&&!s_plus_write_encrypted);
    complete_worker(false,0,0);
    uint8_t block_data[4]={1,2,3,4};
    assert(nfc_protocol_service_write_st25tb_owned(&remote,0,NULL)==HB_NFC_ERR_PARAM);
    assert(nfc_protocol_service_write_st25tb_owned(&remote,0,block_data)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_start_owned(&remote,NFC_PROTOCOL_OP_ST25TB)==HB_NFC_OK);
    assert(nfc_protocol_service_write_st25tb_owned(&remote,0,block_data)==ESP_ERR_INVALID_STATE);
    complete_worker(false,0,0);s_has_st25tb=true;s_st25tb_blocks=16;
    assert(nfc_protocol_service_write_st25tb_owned(&other,0,block_data)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_write_st25tb_owned(&remote,16,block_data)==HB_NFC_ERR_PARAM);
    assert(nfc_protocol_service_write_st25tb_owned(&remote,15,block_data)==HB_NFC_OK);
    assert(s_st25tb_write_pending&&s_st25tb_write_block==15&&!memcmp(s_st25tb_write_data,block_data,4));
    block_data[0]=9;assert(s_st25tb_write_data[0]==1);
    complete_worker(false,0,0);
    assert(nfc_protocol_service_write_slix_owned(&remote)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_start_file_owned(&remote,NFC_PROTOCOL_OP_V_LOAD,"slix.nfc")==HB_NFC_OK);
    assert(nfc_protocol_service_write_slix_owned(&remote)==ESP_ERR_INVALID_STATE);
    complete_worker(false,0,0);
    assert(nfc_protocol_service_write_slix_owned(&remote)==ESP_ERR_INVALID_STATE);s_has_v=true;
    assert(nfc_protocol_service_write_slix_owned(&other)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_write_slix_owned(&remote)==HB_NFC_OK);
    assert(s_slix_write_pending&&s_slix_write_loaded);complete_worker(false,0,0);
    assert(nfc_protocol_service_write_ul_aes_owned(&remote,false)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_start_file_owned(&remote,NFC_PROTOCOL_OP_UL_LOAD,"aes.nfc")==HB_NFC_OK);
    assert(nfc_protocol_service_write_ul_aes_owned(&remote,false)==ESP_ERR_INVALID_STATE);
    complete_worker(false,0,0);
    assert(nfc_protocol_service_write_ul_aes_owned(&remote,false)==ESP_ERR_INVALID_STATE);
    s_has_ul_card=true;
    assert(nfc_protocol_service_write_ul_aes_owned(&other,true)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_write_ul_aes_owned(&remote,true)==HB_NFC_OK);
    assert(s_aes_write_loaded&&s_aes_write_pending&&s_aes_copy_key&&s_is_scoped_read);
    assert(!s_read_credentials.has_key);complete_worker(false,0,0);
    assert(nfc_protocol_service_write_classic_text_owned(&remote,NULL)==HB_NFC_ERR_PARAM);
    assert(nfc_protocol_service_write_classic_text_owned(&remote,"")==HB_NFC_ERR_PARAM);
    char text[514];memset(text,'a',513);text[513]=0;
    assert(nfc_protocol_service_write_classic_text_owned(&remote,text)==HB_NFC_ERR_PARAM);
    text[512]=0;
    assert(nfc_protocol_service_write_classic_text_owned(&remote,text)==HB_NFC_OK);
    text[0]='b';assert(s_mfc_write_text[0]=='a');
    assert(nfc_protocol_service_write_classic_text_owned(&other,"other")==ESP_ERR_INVALID_STATE);
    complete_worker(false,0,0);
    assert(nfc_protocol_service_start_file_owned(&remote,NFC_PROTOCOL_OP_CLASSIC_WRITE_DUMP,"../bad.bin")==HB_NFC_ERR_PARAM);
    assert(nfc_protocol_service_start_file_owned(&remote,NFC_PROTOCOL_OP_CLASSIC_WRITE_DUMP,"mf_dump.bin")==HB_NFC_OK);
    assert(!strcmp(s_mfc_write_path,"/sdcard/nfc/dumps/mf_dump.bin"));complete_worker(false,0,0);
    int loads[]={NFC_PROTOCOL_OP_UL_LOAD,NFC_PROTOCOL_OP_DESFIRE_LOAD,NFC_PROTOCOL_OP_FELICA_LOAD,NFC_PROTOCOL_OP_NTAG4XX_LOAD,NFC_PROTOCOL_OP_T4T_LOAD,NFC_PROTOCOL_OP_V_LOAD,NFC_PROTOCOL_OP_CLASSIC_LOAD,NFC_PROTOCOL_OP_PLUS_LOAD};
    char *paths[]={s_ul_load_path,s_desfire_path,s_felica_path,s_ntag4xx_path,s_t4t_path,s_v_load_path,s_classic_path,s_plus_load_path};
    bool *profiles[]={&s_has_ul_card,&s_has_desfire,&s_has_felica,&s_has_ntag4xx,&s_has_t4t,&s_has_v,&s_has_classic,&s_has_plus_profile};
    for(unsigned i=0;i<sizeof(loads)/sizeof(loads[0]);i++) {
      char filename[]="selected.nfc";*profiles[i]=true;
      assert(nfc_protocol_service_start_file_owned(&remote,loads[i],filename)==HB_NFC_OK);
      assert(s_owner==&remote && !*profiles[i]);
      filename[0]='X';assert(strcmp(paths[i],"/sdcard/nfc/dumps/selected.nfc")==0);
      assert(nfc_protocol_service_start_file_owned(&other,loads[i],"other.nfc")==ESP_ERR_INVALID_STATE);
      assert(strcmp(paths[i],"/sdcard/nfc/dumps/selected.nfc")==0);
      assert(nfc_protocol_service_emulate_file_owned(&remote,emulators[i])==ESP_ERR_INVALID_STATE);
      complete_worker(false,0,0);
      assert(nfc_protocol_service_emulate_file_owned(&other,emulators[i])==ESP_ERR_INVALID_STATE);
      assert(nfc_protocol_service_emulate_file_owned(&remote,emulators[(i+1)%8])==ESP_ERR_INVALID_STATE);
      assert(nfc_protocol_service_emulate_file_owned(&remote,emulators[i])==HB_NFC_OK);
      assert(s_status.operation==emulators[i]);complete_worker(false,0,0);
      assert(nfc_protocol_service_emulate_file_owned(&remote,emulators[i])==ESP_ERR_INVALID_STATE);
    }
    assert(nfc_protocol_service_start_file_owned(&remote,NFC_PROTOCOL_OP_PLUS_LOAD,"plus.nfc")==HB_NFC_OK);
    assert(nfc_protocol_service_emulate_plus_owned(&remote,true)==ESP_ERR_INVALID_STATE);
    complete_worker(false,0,0);
    assert(nfc_protocol_service_emulate_plus_owned(&other,true)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_emulate_plus_owned(&remote,true)==HB_NFC_OK);
    assert(s_status.operation==NFC_PROTOCOL_OP_PLUS_EMULATE_MUTABLE);
    complete_worker(true,0,0);
    for(unsigned outcome=0;outcome<2;outcome++) {
      assert(nfc_protocol_service_start_file_owned(&remote,NFC_PROTOCOL_OP_UL_LOAD,"bad.nfc")==HB_NFC_OK);
      complete_worker(outcome==0,outcome==1?HB_NFC_ERR_INTERNAL:HB_NFC_OK,0);
      assert(nfc_protocol_service_emulate_file_owned(&remote,NFC_PROTOCOL_OP_UL_EMULATE)==ESP_ERR_INVALID_STATE);
    }
    assert(nfc_protocol_service_write_t4t_owned(&remote)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_start_file_owned(&remote,NFC_PROTOCOL_OP_T4T_LOAD,"tag.nfc")==HB_NFC_OK);
    assert(nfc_protocol_service_write_t4t_owned(&remote)==ESP_ERR_INVALID_STATE);
    complete_worker(false,HB_NFC_OK,0);
    assert(nfc_protocol_service_write_t4t_owned(&other)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_write_t4t_owned(&remote)==HB_NFC_OK);
    assert(s_status.operation==NFC_PROTOCOL_OP_T4T_WRITE);
    complete_worker(false,HB_NFC_OK,0);
    assert(nfc_protocol_service_write_t4t_owned(&remote)==ESP_ERR_INVALID_STATE);
    const char *bad[]={NULL,"","../bad.nfc","x/y.nfc","x\\y.nfc","x\ny.nfc"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++)
      assert(nfc_protocol_service_start_file_owned(&remote,NFC_PROTOCOL_OP_UL_LOAD,bad[i])==HB_NFC_ERR_PARAM);
    char huge[140];memset(huge,'A',sizeof(huge));huge[139]=0;
    assert(nfc_protocol_service_start_file_owned(&remote,NFC_PROTOCOL_OP_UL_LOAD,huge)==HB_NFC_ERR_PARAM);
    assert(nfc_protocol_service_start_file_owned(&remote,0,"selected.nfc")==HB_NFC_ERR_PARAM);
    assert(nfc_protocol_service_start_file_owned(NULL,NFC_PROTOCOL_OP_UL_LOAD,"selected.nfc")==HB_NFC_ERR_PARAM);
    create_ok=0;s_has_ul_card=true;
    assert(nfc_protocol_service_start_file_owned(&remote,NFC_PROTOCOL_OP_UL_LOAD,"selected.nfc")==HB_NFC_ERR_INTERNAL);
    assert(!s_has_ul_card && !s_status.running && s_owner==NULL);create_ok=1;
    nfc_protocol_read_credentials_t slix_credentials={.slix_mask=0x15};
    memset(slix_credentials.slix_passwords,0x5a,sizeof(slix_credentials.slix_passwords));
    assert(nfc_protocol_service_start_read_owned(&remote,NFC_PROTOCOL_OP_SLIX,&slix_credentials)==HB_NFC_OK);
    slix_credentials.slix_passwords[0][0]=0;
    assert(s_read_credentials.slix_passwords[0][0]==0x5a);
    clear_read_credentials();s_status.running=false;
    for(unsigned i=0;i<sizeof(s_read_credentials);i++)assert(((uint8_t*)&s_read_credentials)[i]==0);
    slix_credentials.slix_mask=0x20;
    assert(nfc_protocol_service_start_read_owned(&remote,NFC_PROTOCOL_OP_SLIX,&slix_credentials)==HB_NFC_ERR_PARAM);
    slix_credentials.slix_mask=1;
    assert(nfc_protocol_service_start_read_owned(&remote,NFC_PROTOCOL_OP_PLUS,&slix_credentials)==HB_NFC_ERR_PARAM);
    slix_credentials.has_key=true;
    assert(nfc_protocol_service_start_read_owned(&remote,NFC_PROTOCOL_OP_SLIX,&slix_credentials)==HB_NFC_ERR_PARAM);
    uint8_t native_key[16];memset(native_key,0x55,sizeof(native_key));
    nfc_protocol_read_credentials_t credentials={.has_key=true};memset(credentials.key,0xAA,sizeof(credentials.key));
    assert(nfc_protocol_service_start_read_owned(&remote,NFC_PROTOCOL_OP_PLUS,&credentials)==HB_NFC_OK);
    assert(selected_read_key(native_key,true)[0]==0xAA);credentials.key[0]=0;
    assert(selected_read_key(native_key,true)[0]==0xAA);
    assert(nfc_protocol_service_start_owned(&other,0)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_cancel_owned(&other)==ESP_ERR_INVALID_STATE);
    assert(s_is_scoped_read);clear_read_credentials();s_status.running=false;
    assert(selected_read_key(native_key,true)==native_key);assert(native_key[0]==0x55);
    for(unsigned i=0;i<sizeof(s_read_credentials);i++)assert(((uint8_t*)&s_read_credentials)[i]==0);
    credentials.has_key=false;
    assert(nfc_protocol_service_start_read_owned(&remote,NFC_PROTOCOL_OP_FELICA,&credentials)==HB_NFC_OK);
    assert(selected_read_key(native_key,true)==NULL);clear_read_credentials();s_status.running=false;
    create_ok=0;credentials.has_key=true;
    assert(nfc_protocol_service_start_read_owned(&remote,NFC_PROTOCOL_OP_ULTRALIGHT,&credentials)==HB_NFC_ERR_INTERNAL);
    assert(!s_is_scoped_read);for(unsigned i=0;i<sizeof(s_read_credentials);i++)assert(((uint8_t*)&s_read_credentials)[i]==0);
    create_ok=1;credentials.secure=true;
    assert(nfc_protocol_service_start_read_owned(&remote,NFC_PROTOCOL_OP_PLUS,&credentials)==HB_NFC_ERR_PARAM);

    credentials.secure=false;
    for(int outcome=0;outcome<3;outcome++) {
      assert(nfc_protocol_service_start_read_owned(&remote,NFC_PROTOCOL_OP_PLUS,&credentials)==HB_NFC_OK);
      assert(s_read_credentials.has_key);
      complete_worker(outcome==2,outcome==1?HB_NFC_ERR_INTERNAL:HB_NFC_OK,77);
      assert(!s_status.running && !s_is_scoped_read && s_status.result==77);
      assert(s_status.state==(outcome==2?NFC_PROTOCOL_STATE_CANCELLED:outcome==1?NFC_PROTOCOL_STATE_ERROR:NFC_PROTOCOL_STATE_DONE));
      for(unsigned i=0;i<sizeof(s_read_credentials);i++)assert(((uint8_t*)&s_read_credentials)[i]==0);
      assert(selected_read_key(native_key,true)==native_key && native_key[0]==0x55);
    }

    nfc_protocol_status_t snapshot = {.error=123};
    assert(nfc_protocol_service_start_owned(NULL, 0)==HB_NFC_ERR_PARAM);
    assert(nfc_protocol_service_start_owned(&remote, -1)==HB_NFC_ERR_PARAM);
    assert(nfc_protocol_service_start_owned(&remote, NFC_PROTOCOL_OP_COUNT)==HB_NFC_ERR_PARAM);
    assert(nfc_protocol_service_start_owned(&remote, 2)==HB_NFC_OK);
    assert(nfc_protocol_service_start(0)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_start_owned(&other, 0)==ESP_ERR_INVALID_STATE);
    nfc_protocol_service_cancel(); assert(!s_cancel);
    nfc_protocol_service_stop(); assert(!s_cancel && !delays && s_status.running);
    assert(nfc_protocol_service_cancel_owned(NULL)==ESP_ERR_INVALID_ARG);
    assert(nfc_protocol_service_cancel_owned(&other)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_status_owned(&other, &snapshot)==ESP_ERR_INVALID_STATE);
    assert(snapshot.error==123);
    assert(nfc_protocol_service_status_owned(&remote, NULL)==ESP_ERR_INVALID_ARG);
    assert(nfc_protocol_service_status_owned(&remote, &snapshot)==ESP_OK);
    assert(snapshot.operation==2 && snapshot.running);
    assert(nfc_protocol_service_cancel_owned(&remote)==ESP_OK);
    assert(s_cancel && s_status.running && !delays);
    s_status.running=false;
    assert(nfc_protocol_service_status_owned(&remote, &snapshot)==ESP_OK);
    assert(!snapshot.running);
    assert(nfc_protocol_service_start(1)==HB_NFC_OK);
    assert(!s_cancel);
    assert(nfc_protocol_service_cancel_owned(&remote)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_status_owned(&remote, &snapshot)==ESP_ERR_INVALID_STATE);
    nfc_protocol_service_stop(); assert(delays==1 && s_cancel && !s_status.running);
    create_ok=0;
    assert(nfc_protocol_service_start_owned(&remote, 2)==HB_NFC_ERR_INTERNAL);
    assert(!s_status.running && s_owner==NULL);
    assert(nfc_protocol_service_cancel_owned(&remote)==ESP_ERR_INVALID_STATE);
    create_ok=1;
    assert(nfc_protocol_service_start_owned(&other, 1)==HB_NFC_OK);
    assert(!s_cancel && !locked);
    assert(nfc_protocol_service_release_owned(NULL)==ESP_ERR_INVALID_ARG);
    assert(nfc_protocol_service_release_owned(&remote)==ESP_ERR_INVALID_STATE);
    assert(!s_cancel && !s_release_pending && s_owner==&other);
    assert(nfc_protocol_service_release_owned(&other)==ESP_OK);
    assert(s_cancel && s_release_pending && s_status.running && s_owner==&other);
    assert(nfc_protocol_service_start_owned(&remote,0)==ESP_ERR_INVALID_STATE);
    complete_worker(true,0,0);
    assert(!s_status.running && !s_release_pending && s_owner==NULL);
    assert(nfc_protocol_service_status_owned(&other,&snapshot)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_start_owned(&remote,0)==HB_NFC_OK);
    assert(!s_cancel && !s_release_pending);
    complete_worker(false,0,0);
    assert(nfc_protocol_service_release_owned(&remote)==ESP_OK);
    assert(s_owner==NULL && !s_release_pending);
    assert(nfc_protocol_service_status_owned(&remote,&snapshot)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_start_owned(&remote,NFC_PROTOCOL_OP_CLASSIC_SAVE)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_start_owned(&remote,NFC_PROTOCOL_OP_CLASSIC_READ)==HB_NFC_OK);
    s_classic_capture=calloc(1,sizeof(*s_classic_capture));assert(s_classic_capture);
    s_classic_capture->dump.blocks_read=1;
    assert(nfc_protocol_service_start_owned(&remote,NFC_PROTOCOL_OP_CLASSIC_SAVE)==ESP_ERR_INVALID_STATE);
    complete_worker(true,HB_NFC_ERR_INTERNAL,0);
    assert(s_classic_capture);
    assert(nfc_protocol_service_start_owned(&other,NFC_PROTOCOL_OP_CLASSIC_SAVE)==ESP_ERR_INVALID_STATE);
    assert(nfc_protocol_service_start_owned(&remote,NFC_PROTOCOL_OP_CLASSIC_SAVE)==HB_NFC_OK);
    complete_worker(false,HB_NFC_ERR_INTERNAL,0);
    assert(s_classic_capture);
    assert(nfc_protocol_service_start_owned(&remote,NFC_PROTOCOL_OP_CLASSIC_SAVE)==HB_NFC_OK);
    assert(nfc_protocol_service_release_owned(&remote)==ESP_OK && s_classic_capture);
    complete_worker(false,HB_NFC_OK,0);
    assert(!s_classic_capture && s_owner==NULL);
    nfc_protocol_service_release_owned(&remote);
    nfc_store_info_t identity={.protocol=HB_PROTO_MF_CLASSIC,.uid_len=4,.uid={1,2,3,4}};
    assert(nfc_protocol_service_start_matching_file_owned(&remote,NFC_PROTOCOL_OP_PLUS_LOAD,"tag.nfc",&identity)==HB_NFC_ERR_PARAM);
    assert(nfc_protocol_service_start_matching_file_owned(&remote,NFC_PROTOCOL_OP_CLASSIC_LOAD,"tag.nfc",&identity)==HB_NFC_OK);
    assert(s_has_file_identity&&matches_file_identity(identity.uid,4));
    identity.uid[0]=9;
    assert(!matches_file_identity(identity.uid,4));
    assert(!matches_file_identity(identity.uid,3));
    assert(!matches_file_identity(identity.uid,11));
    return 0;
}
"""
    fixture = source[:source.index('#include')] + fixture.replace("/* PRODUCTION */", production)
    with tempfile.TemporaryDirectory(prefix="nfc-protocol-ownership-") as temp:
        path = Path(temp)
        (path / "test.c").write_text(fixture)
        subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall",
                        "-Wextra", "-Werror", "-fsanitize=address,undefined",
                        "-fno-sanitize-recover=all", str(path / "test.c"),
                        "-o", str(path / "test")], check=True)
        subprocess.run([str(path / "test")], check=True, timeout=10)
    print("NFC protocol ownership tests passed")


if __name__ == "__main__":
    main()
