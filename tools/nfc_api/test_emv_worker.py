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


"""Execute extracted EMV worker with injected RF/power/storage outcomes."""
from pathlib import Path
import subprocess
import tempfile
from test_protocol_ownership import extract
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/"firmware_p4/components/Service/nfc_emv/nfc_emv_service.c").read_text()
worker=extract(source,"static void scan_task(void *arg) {")
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
typedef int esp_err_t;
#define ESP_OK 0
#define HB_NFC_OK 0
#define HB_NFC_ERR_INTERNAL 1
#define HB_NFC_ERR_NOT_FOUND 2
#define HB_NFC_ERR_FIELD 3
#define HB_NFC_ERR_PROTOCOL 4
#define ESP_ERR_INVALID_STATE 5
#define ESP_ERR_NOT_SUPPORTED 6
#define ESP_ERR_INVALID_RESPONSE 7
#define RF_FRONTEND_NFC_13MHZ 2
#define EMV_CLEANUP_RETRY_MS 100
#define EMV_RADIO_DELAY_MS 180
#define EMV_SCAN_DELAY_MS 100
#define EMV_SCAN_ATTEMPTS 100
#define EMV_APDU_TIMEOUT 600
#define EMV_ISO_DEP_SAK 0x20
#define T4T_EMU_ATS_CAPACITY 32
#define HB_PROTO_ISO14443_4A 1
#define NFC_EMV_SERVICE_MAX_APPS 8
#define NFC_EMV_STAGE_INIT 1
#define NFC_EMV_STAGE_SEARCH 2
#define NFC_EMV_STAGE_ACTIVATE 3
#define NFC_EMV_STAGE_PPSE 4
#define NFC_EMV_STAGE_SELECT 5
#define NFC_EMV_STAGE_DONE 6
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define pdMS_TO_TICKS(n) (n)
#define portENTER_CRITICAL(p) do{assert(!locked);locked=true;}while(0)
#define portEXIT_CRITICAL(p) do{assert(locked);locked=false;}while(0)
typedef struct {uint8_t uid[10],uid_len,sak,atqa[2];} card_t;
typedef struct {uint8_t ats[32],ats_len;} dep_t;
typedef struct {int id;} app_t;
typedef struct {bool is_complete;uint16_t status;app_t app;} profile_t;
typedef struct {struct{uint8_t uid[10],uid_len,atqa[2],sak,ats[32],ats_len;}identity;profile_t profile;} nfc_emv_card_t;
typedef struct {int err,failed_stage;card_t card;dep_t dep;app_t apps[8];uint16_t app_sw[8];int app_error[8];char saved[8][32];uint16_t ppse_sw;size_t app_count;} nfc_emv_service_result_t;
static nfc_emv_card_t s_cards[8];static nfc_emv_service_result_t s_result;
static char s_load_path[160];static bool s_is_running,locked,cancelled;
static int mode,acquired,released,poller_started,poller_stopped,reads,saves,deleted,reserved,unreserved,off_attempts,release_attempts;
static void set_stage(int stage){(void)stage;}
static bool cancel_requested(void){return cancelled;}
static void led_signal_info(void){}static void led_signal_warning(void){}
static void vTaskDelay(int delay){(void)delay;if(mode==6)cancelled=true;}
static void vTaskDelete(void *task){assert(task==NULL&&!s_is_running&&!locked);deleted++;}
#define strlcpy test_strlcpy
static size_t test_strlcpy(char *out,const char *in,size_t capacity){size_t n=strlen(in);if(capacity){size_t copy=n<capacity-1?n:capacity-1;memcpy(out,in,copy);out[copy]=0;}return n;}
static int nfc_emv_load(const char *path,nfc_emv_card_t *card){assert(strstr(path,"/sdcard/nfc/dumps/")==path);if(mode==12)return 1;card->identity.uid_len=4;card->profile.is_complete=mode!=13;card->profile.status=0x9000;return 0;}
static bool highboy_nfc_is_initialized(void){return false;}
typedef int highboy_nfc_config_t;
#define HIGHBOY_NFC_CONFIG_DEFAULT() 0
static int highboy_nfc_init(const int *cfg){(void)cfg;return mode==1?1:0;}
static int power_manager_no_sleep_acquire(void){if(mode==2)return 1;acquired++;return 0;}
static int power_manager_no_sleep_release(void){released++;return 0;}
static int nfc_poller_start(void){if(mode==3)return 1;poller_started++;return 0;}
static int rf_frontend_reserve(int mode_value){assert(mode_value==2);if(mode==16)return 1;reserved++;return 0;}
static int rf_frontend_unreserve(int mode_value){assert(mode_value==2&&s_is_running);release_attempts++;if(mode==18&&release_attempts==1)return 1;unreserved++;return 0;}
static int highboy_nfc_field_off(void){assert(s_is_running);off_attempts++;if(mode==17&&off_attempts==1)return 1;if(poller_started)poller_stopped++;return 0;}
static int iso14443a_poller_select(card_t *card){if(mode==4)return 1;card->uid_len=mode==10?10:4;card->sak=mode==5?0:0x20;return 0;}
static int iso_dep_rats(int fs,int cid,dep_t *dep){assert(fs==8&&cid==0);dep->ats_len=2;return mode==7?1:0;}
static int emv_select_ppse(int proto,dep_t *dep,uint8_t *fci,size_t capacity,size_t *length,uint16_t *sw,int timeout){(void)proto;(void)dep;(void)fci;assert(capacity==512&&timeout==600);*length=2;*sw=mode==8?0x6a82:0x9000;return 0;}
static size_t emv_extract_aids(const uint8_t *fci,size_t length,app_t *apps,size_t maximum){(void)fci;(void)apps;assert(length==2&&maximum==8);return mode==9?0:2;}
static int emv_read_application(int proto,dep_t *dep,profile_t *profile,bool (*cancel)(void),int timeout){(void)proto;(void)dep;(void)cancel;(void)timeout;reads++;profile->is_complete=mode!=15;profile->status=0x9000;if(mode==11)cancelled=true;return profile->is_complete?0:1;}
static int save_profile(const nfc_emv_card_t *card,char *name,size_t capacity){(void)card;saves++;if(mode==14)return 1;strlcpy(name,"emv_0000.nfc",capacity);return 0;}
static void reset(int value){mode=value;acquired=released=poller_started=poller_stopped=reads=saves=deleted=reserved=unreserved=off_attempts=release_attempts=0;cancelled=false;s_is_running=true;memset(&s_result,0,sizeof(s_result));memset(s_load_path,0,sizeof(s_load_path));}
static void check_cleanup(void){assert(acquired==released&&poller_started==poller_stopped&&reserved==unreserved&&deleted==1&&!s_is_running);}
"""
checks=r"""
int main(void){
 for(int mode_case=1;mode_case<=11;mode_case++){reset(mode_case);scan_task(NULL);check_cleanup();assert(s_result.err!=0);}
 reset(0);scan_task(NULL);check_cleanup();assert(s_result.err==0&&s_result.app_count==2&&reads==2&&saves==2);
 reset(14);scan_task(NULL);check_cleanup();assert(s_result.err==0&&strstr(s_result.saved[0],"failed"));
 reset(15);scan_task(NULL);check_cleanup();assert(s_result.err==HB_NFC_ERR_PROTOCOL&&s_result.app_count==2&&s_result.failed_stage==NFC_EMV_STAGE_DONE);
 for(int mode_case=12;mode_case<=13;mode_case++){reset(mode_case);strlcpy(s_load_path,"/sdcard/nfc/dumps/saved.nfc",sizeof(s_load_path));scan_task(NULL);check_cleanup();assert(acquired==0&&poller_started==0&&reads==0);if(mode_case==12)assert(s_result.err!=0);else assert(s_result.err==0&&s_result.app_count==1&&s_result.app_error[0]==ESP_ERR_INVALID_RESPONSE);}
 reset(0);cancelled=true;scan_task(NULL);check_cleanup();assert(acquired==0&&poller_started==0&&s_result.err==ESP_ERR_INVALID_STATE);
 reset(16);scan_task(NULL);check_cleanup();assert(s_result.err!=0&&acquired==0);
 reset(17);scan_task(NULL);check_cleanup();assert(off_attempts==2&&s_result.err==0);
 reset(18);scan_task(NULL);check_cleanup();assert(release_attempts==2&&s_result.err==0);
 return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory);(path/"test.c").write_text(fixture+worker+checks)
 subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-fsanitize=address,undefined",str(path/"test.c"),"-o",str(path/"test")],check=True)
 subprocess.run([str(path/"test")],check=True)
print("EMV worker RF, power, cancellation, partial result and file-load tests passed")
