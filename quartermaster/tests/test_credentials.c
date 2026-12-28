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

#include "quartermaster_preferences.h"
#include "nvs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static char saved[5][QM_KEY_MAX_BYTES+1],draft[5][QM_KEY_MAX_BYTES+1];
static bool missing=true,open_failure,commit_failure;
static unsigned opens,successes,failures;
static const char *names[]={"wigle_name","wigle_token","wdgwars","wardrift","theme"};
static unsigned field(const char *name){for(unsigned i=0;i<5;i++)if(!strcmp(name,names[i]))return i;assert(false);return 0;}
esp_err_t nvs_open(const char *name,int mode,nvs_handle_t *handle){
 assert(!strcmp(name,"qm_keys") || !strcmp(name,"qm_prefs"));opens++;if(open_failure)return ESP_FAIL;
 if(mode==NVS_READONLY&&missing)return ESP_ERR_NVS_NOT_FOUND;
 memcpy(draft,saved,sizeof(draft));*handle=mode+1;return ESP_OK;
}
esp_err_t nvs_get_str(nvs_handle_t handle,const char *name,char *value,size_t *length){
 assert(handle==1);unsigned i=field(name);
 if(!saved[i][0])return ESP_ERR_NVS_NOT_FOUND;
 if(value){assert(*length>=strlen(saved[i])+1);strcpy(value,saved[i]);}
 *length=strlen(saved[i])+1;return ESP_OK;
}
esp_err_t nvs_set_str(nvs_handle_t handle,const char *name,const char *value){assert(handle==2);strcpy(draft[field(name)],value);return ESP_OK;}
esp_err_t nvs_erase_key(nvs_handle_t handle,const char *name){assert(handle==2);draft[field(name)][0]=0;return ESP_OK;}
esp_err_t nvs_commit(nvs_handle_t handle){assert(handle==2);if(commit_failure)return ESP_FAIL;missing=false;memcpy(saved,draft,sizeof(saved));return ESP_OK;}
void nvs_close(nvs_handle_t handle){assert(handle==1||handle==2);qm_credentials_wipe(draft,sizeof(draft));}
void led_signal_info(void){successes++;}void led_signal_error(void){failures++;}
const char *esp_err_to_name(esp_err_t error){(void)error;return "Storage failure";}
int main(void){
 qm_credentials_status_t status;
 assert(quartermaster_preferences_status(&status)==ESP_OK&&status.available&&!status.present);
 for(unsigned i=0;i<4;i++)assert(quartermaster_preferences_set((qm_credential_t)i,"fixture-key",11)==ESP_OK);
 assert(quartermaster_preferences_status(&status)==ESP_OK&&status.present==15&&qm_credentials_sites(status.present)==3);
 char private_value[QM_KEY_MAX_BYTES+1];
 assert(quartermaster_preferences_read(QM_KEY_WIGLE_TOKEN,private_value,sizeof(private_value))==ESP_OK&&!strcmp(private_value,"fixture-key"));
 qm_credentials_wipe(private_value,sizeof(private_value));
 unsigned before=opens;
 assert(quartermaster_preferences_set(QM_KEY_WIGLE_TOKEN,"bad\nkey",7)==ESP_ERR_INVALID_ARG);
 assert(quartermaster_preferences_set(QM_KEY_WIGLE_TOKEN,"bad\0key",7)==ESP_ERR_INVALID_ARG);
 assert(quartermaster_preferences_set(QM_KEY_WIGLE_NAME,"bad:name",8)==ESP_ERR_INVALID_ARG);
 assert(quartermaster_preferences_set(QM_CREDENTIAL_COUNT,"value",5)==ESP_ERR_INVALID_ARG);
 char maximum[QM_KEY_MAX_BYTES+1];memset(maximum,'a',sizeof(maximum));
 assert(quartermaster_preferences_set(QM_KEY_WARDRIFT,maximum,sizeof(maximum))==ESP_ERR_INVALID_ARG&&opens==before);
 assert(quartermaster_preferences_set(QM_KEY_WARDRIFT,maximum,QM_KEY_MAX_BYTES)==ESP_OK);
 commit_failure=true;
 assert(quartermaster_preferences_set(QM_KEY_WARDRIFT,"replacement",11)==ESP_FAIL);
 assert(!strcmp(saved[QM_KEY_WIGLE_NAME],"fixture-key")&&strlen(saved[QM_KEY_WARDRIFT])==QM_KEY_MAX_BYTES);
 commit_failure=false;
 assert(quartermaster_preferences_set(QM_KEY_WIGLE_TOKEN,"",0)==ESP_OK);
 assert(quartermaster_preferences_status(&status)==ESP_OK&&status.present==13&&qm_credentials_sites(status.present)==2);
 memset(private_value,'x',sizeof(private_value));
 assert(quartermaster_preferences_read(QM_KEY_WIGLE_TOKEN,private_value,sizeof(private_value))==ESP_ERR_NVS_NOT_FOUND);
 for(unsigned i=0;i<sizeof(private_value);i++)assert(!private_value[i]);
 open_failure=true;
 assert(quartermaster_preferences_status(&status)==ESP_FAIL&&!status.available&&!status.present);
 assert(quartermaster_preferences_set(QM_KEY_WDGWARS,"replacement",11)==ESP_FAIL);
 assert(successes==6&&failures==2);
 open_failure=false;
 assert(quartermaster_preferences_theme()==QM_THEME_SYSTEM);
 for(unsigned t=0;t<QM_THEME_COUNT;t++) {
   assert(quartermaster_preferences_set_theme(t)==ESP_OK);
   assert(quartermaster_preferences_theme()==t && saved[4][0]=='0'+t);
 }
 commit_failure=true;
 assert(quartermaster_preferences_set_theme(QM_THEME_LIGHT)==ESP_FAIL);
 assert(quartermaster_preferences_theme()==QM_THEME_WDGWARS && saved[4][0]=='4');
 assert(quartermaster_preferences_set_theme(QM_THEME_COUNT)==ESP_ERR_INVALID_ARG);
 qm_credentials_wipe(maximum,sizeof(maximum));for(unsigned i=0;i<sizeof(maximum);i++)assert(maximum[i]==0);
 puts("PASS: persistent credential adapter, masked status, independent fields, limits, control-byte rejection, remove, open/commit failures and buffer clearing");
}
