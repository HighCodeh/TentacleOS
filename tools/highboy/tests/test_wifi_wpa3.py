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

"""Exercise STA security configuration using the production connection function."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[3]
text = (ROOT / "firmware_c5/components/Service/wifi/wifi_service.c").read_text()
start = text.index("esp_err_t wifi_service_connect_to_ap(")
function = text[start:text.index("\n}", start)+2]
code = r"""
#include <assert.h>
#include <stdbool.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>
#define SSID_MAX_LEN 32
#define PASSWORD_MAX_LEN 64
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_NOT_FOUND 0x105
#define WIFI_AUTH_OPEN 0
#define WIFI_AUTH_WPA2_PSK 3
#define WPA3_SAE_PWE_BOTH 3
#define WIFI_IF_STA 0
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
typedef int esp_err_t;
typedef struct {struct {uint8_t ssid[32],password[64];struct {int authmode;} threshold;
  struct {bool capable,required;} pmf_cfg;int sae_pwe_h2e;} sta;} wifi_config_t;
static wifi_config_t configured;
static bool s_is_connected,known;
static unsigned connects;
static esp_err_t init_known_network_writer(void) {return 0;}
static bool get_known_network_password(const char *ssid,char *out,size_t cap) {
  (void)ssid;if(!known)return false;snprintf(out,cap,"stored-password");return true;
}
static int esp_wifi_disconnect(void) {return 0;}
static int esp_wifi_connect(void) {connects++;return 0;}
static int esp_wifi_set_config(int interface,const wifi_config_t *config) {assert(interface==0);configured=*config;return 0;}
""" + function + r"""
int main(void) {
  assert(wifi_service_connect_to_ap("S25","example-password")==ESP_OK);
  assert(configured.sta.sae_pwe_h2e==WPA3_SAE_PWE_BOTH);
  assert(configured.sta.pmf_cfg.capable&&!configured.sta.pmf_cfg.required);
  assert(configured.sta.threshold.authmode==WIFI_AUTH_WPA2_PSK);
  assert(!strcmp((char *)configured.sta.password,"example-password"));
  known=true;assert(wifi_service_connect_to_ap("saved",NULL)==ESP_OK);
  assert(configured.sta.sae_pwe_h2e==WPA3_SAE_PWE_BOTH);
  assert(!strcmp((char *)configured.sta.password,"stored-password"));
  assert(wifi_service_connect_to_ap("open","")==ESP_OK);
  assert(configured.sta.threshold.authmode==WIFI_AUTH_OPEN);
  known=false;unsigned previous=connects;
  assert(wifi_service_connect_to_ap("missing",NULL)==ESP_ERR_NOT_FOUND&&connects==previous);
  assert(wifi_service_connect_to_ap("","")==ESP_ERR_INVALID_ARG);
  puts("PASS: WPA3 SAE methods + PMF, WPA2 compatibility, saved credentials and open networks");
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-wpa3-") as temporary:
    path=Path(temporary)
    (path/"test.c").write_text(code)
    subprocess.run(["cc","-std=gnu11","-fsanitize=address,undefined",str(path/"test.c"),"-o",str(path/"test")],check=True)
    subprocess.run([str(path/"test")],check=True)
