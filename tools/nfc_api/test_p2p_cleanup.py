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


"""Check ordered P2P cleanup retries without releasing ownership early."""
from pathlib import Path
import subprocess
import tempfile
root = Path(__file__).resolve().parents[2]
source = (root / 'firmware_p4/components/Service/nfc_p2p/nfc_p2p_service.c').read_text()
production = source[source.index('static void release_resources('):source.index('static void p2p_task(')]
fixture = r"""
#include <assert.h>
#include <stdbool.h>
typedef int esp_err_t;
#define ESP_OK 0
#define RF_FRONTEND_NFC_13MHZ 1
#define P2P_CLEANUP_RETRY_MS 100
#define pdMS_TO_TICKS(x) (x)
#define portENTER_CRITICAL(x) ((void)0)
#define portEXIT_CRITICAL(x) ((void)0)
#define ESP_LOGW(...) ((void)0)
static struct { int error; bool running; } s_status;
static int phase, calls[3], failures[3], delays, warnings;
static int operation(int expected) {
 assert(phase==expected);assert(s_status.running);calls[phase]++;
 if(failures[phase]-->0)return 7+phase;
 phase++;return 0;
}
static int highboy_nfc_field_off(void){return operation(0);}
static int rf_frontend_unreserve(int mode){assert(mode==1);return operation(1);}
static int power_manager_no_sleep_release(void){return operation(2);}
static void led_signal_warning(void){warnings++;}
static void vTaskDelay(int ticks){assert(ticks==100);assert(s_status.running);delays++;}
"""
main = r"""
int main(void) {
 s_status.running=true;
 failures[0]=2;failures[1]=1;failures[2]=3;
 release_resources(true,true,true);
 assert(phase==3&&calls[0]==3&&calls[1]==2&&calls[2]==4);
 assert(delays==6&&warnings==3&&s_status.running);
 phase=2;release_resources(false,false,true);assert(phase==3);
 phase=1;release_resources(false,true,false);assert(phase==2);
 phase=0;release_resources(false,false,false);assert(phase==0);
 return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
    path=Path(directory)
    (path/'test.c').write_text(fixture+production+main)
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined',str(path/'test.c'),
                    '-o',str(path/'test')],check=True)
    subprocess.run([str(path/'test')],check=True)
print('P2P cleanup retains ownership, orders releases and deduplicates retry warnings')

core = (root / 'firmware_p4/components/Drivers/st25r3916/st25r3916_core.c').read_text()
field_off = core[core.index('esp_err_t st25r3916_core_field_off(void)'):core.index('bool st25r3916_core_field_is_on')]
fixture = r"""
#include <assert.h>
#include <stdbool.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 1
#define RF_FRONTEND_NFC_13MHZ 1
#define ST25R3916_REG_OP_CTRL 2
#define ST25R3916_OP_CTRL_FIELD_OFF 3
#define ESP_LOGE(...) ((void)0)
static struct { bool is_init,is_field_on,has_field_fault; } s_drv;
static bool access=true;
static int writes,releases,error;
static bool rf_frontend_can_access(int mode){assert(mode==1);return access;}
static int hb_nfc_spi_reg_write(int reg,int value){assert(reg==2&&value==3);writes++;return error;}
static void rf_frontend_release(int mode){assert(mode==1);assert(!error);releases++;}
"""
main = r"""
int main(void){
 assert(st25r3916_core_field_off()==0&&!writes&&!releases);
 s_drv.is_init=true;access=false;
 assert(st25r3916_core_field_off()==1&&!writes&&!releases);
 access=true;error=7;
 assert(st25r3916_core_field_off()==7&&!releases);
 assert(s_drv.is_field_on&&s_drv.has_field_fault);
 error=0;assert(st25r3916_core_field_off()==0&&releases==1);
 assert(!s_drv.is_field_on&&!s_drv.has_field_fault);
 return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
    path=Path(directory)
    (path/'test.c').write_text(fixture+field_off+main)
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined',str(path/'test.c'),
                    '-o',str(path/'test')],check=True)
    subprocess.run([str(path/'test')],check=True)
print('Field OFF releases antenna only after confirmed hardware write')
