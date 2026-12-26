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

"""Production authentication worker, CTAPHID and Host Link with explicit RTOS/USB/storage fixtures."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT=Path(__file__).resolve().parents[3]
SERVICE=ROOT/"firmware_p4/components/Service"
AUTH=SERVICE/"authenticator"
NOTICE=(AUTH/"auth_service.c").read_text().split("#include",1)[0]

def main():
 with tempfile.TemporaryDirectory(prefix="hb-auth-runtime-") as temp:
  work=Path(temp)
  def write(name,text):
   path=work/name;path.parent.mkdir(parents=True,exist_ok=True)
   path.write_text(NOTICE+("#pragma once\n" if name.endswith(".h") else "")+text)
  write("esp_err.h", """#include <stdint.h>
typedef int32_t esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_INVALID_RESPONSE 0x108
const char *esp_err_to_name(esp_err_t);
""")
  write("esp_console.h", """#include "esp_err.h"
typedef struct {const char *command,*help,*hint;int (*func)(int,char **);} esp_console_cmd_t;
esp_err_t esp_console_cmd_register(const esp_console_cmd_t *);
#define ESP_ERROR_CHECK_WITHOUT_ABORT(x) assert((x)==ESP_OK)
""")
  write("esp_log.h", "\n".join("#define ESP_LOG"+level+"(tag,...) ((void)(tag))" for level in "EIWD"))
  write("esp_timer.h", "#include <stdint.h>\nint64_t esp_timer_get_time(void);\n")
  write("esp_heap_caps.h", """#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
void *heap_caps_calloc(size_t,size_t,unsigned);
""")
  write("psa/crypto.h", """#include <stdint.h>
typedef uint32_t psa_algorithm_t;
#define PSA_SUCCESS 0
int psa_crypto_init(void);
""")
  write("freertos/FreeRTOS.h", """#include <pthread.h>
#include <stdint.h>
typedef pthread_mutex_t portMUX_TYPE;
extern _Thread_local unsigned fixture_critical_depth;
#define portMUX_INITIALIZER_UNLOCKED PTHREAD_MUTEX_INITIALIZER
#define portENTER_CRITICAL(p) do { assert(pthread_mutex_lock(p)==0); ++fixture_critical_depth; } while(0)
#define portEXIT_CRITICAL(p) do { assert(fixture_critical_depth); --fixture_critical_depth; assert(pthread_mutex_unlock(p)==0); } while(0)
#define pdPASS 1
#define pdMS_TO_TICKS(ms) (ms)
typedef void *TaskHandle_t;
""")
  write("freertos/task.h", """#include "freertos/FreeRTOS.h"
int xTaskCreatePinnedToCore(void (*)(void *),const char *,unsigned,void *,unsigned,TaskHandle_t *,unsigned);
void vTaskDelay(unsigned);
void vTaskDelete(TaskHandle_t);
unsigned uxTaskGetStackHighWaterMark(TaskHandle_t);
""")
  write("power_manager.h", """#include "esp_err.h"
esp_err_t power_manager_no_sleep_acquire(void);
esp_err_t power_manager_no_sleep_release(void);
""")
  write("led_control.h", "void led_signal_info(void);\nvoid led_signal_warning(void);\nvoid led_signal_error(void);\n")
  write("resource_mgr.h", """#include "esp_err.h"
typedef unsigned res_handle_t;
#define RES_HANDLE_NONE 0
#define RES_HID_USB 1
#define RES_LANE_MAIN 1
#define RES_OWNER_SYSTEM 1
typedef struct {unsigned id,lane,owner_kind;void (*on_revoke)(void *);void *user;} res_request_t;
esp_err_t resource_acquire(const res_request_t *,res_handle_t *);
esp_err_t resource_release(res_handle_t);
""")
  write("tusb_desc.h", """#include <stdbool.h>
#include "esp_err.h"
#define BUSB_AUTH_PACKET_SIZE 64
esp_err_t busb_auth_open(void);
esp_err_t busb_auth_close(void);
esp_err_t busb_auth_receive(uint8_t *);
esp_err_t busb_auth_send(const uint8_t *);
esp_err_t busb_auth_connection(bool *out_connected);
bool usb_mux_is_native(void);
esp_err_t usb_mux_set_native(bool);
""")
  write("host_link.h", "#include <stdbool.h>\nbool host_link_is_usb_transport(void);\n")
  write("esp_rom_crc.h", """#include <stdint.h>
static inline uint16_t esp_rom_crc16_le(uint16_t a,const uint8_t *b,uint32_t n){(void)b;(void)n;return a;}
""")
  includes=[work,AUTH/"include",AUTH/"upstream/core",AUTH/"upstream/lib/tinycbor/src",AUTH/"cbor_config",
   SERVICE/"console/include",SERVICE/"sys_time/include",SERVICE/"host_link/include",SERVICE/"spi_bridge/include",
   ROOT/"firmware_p4/components/Drivers/sys_prio/include"]
  command=[os.environ.get("CC","cc"),"-std=gnu11","-Wall","-Wextra","-Werror","-Wno-misleading-indentation","-Wno-unused-parameter",
   "-Wno-unused-variable","-Wno-unused-but-set-variable","-Wno-unused-function",
   "-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-pthread",
   "-DLIONKEY_DEBUG_LEVEL=0","-DLIONKEY_DEVELOPMENT_OVERRIDE=0","-DCBOR_NO_FLOATING_POINT","-DCBOR_STATIC_DEFINE",
   *["-I"+str(path) for path in includes],'-DPRODUCTION_SOURCE="'+str(AUTH/"auth_service.c")+'"',
   '-DCONSOLE_AUTH_SOURCE="'+str(SERVICE/"console/commands/cmd_auth.c")+'"',
   '-DHOST_AUTH_SOURCE="'+str(SERVICE/"host_link/host_link_auth.c")+'"',str(Path(__file__).with_name("authenticator_runtime_test.c")),
   str(AUTH/"upstream/core/ctaphid.c"),str(AUTH/"upstream/core/utils.c"),
   str(AUTH/"upstream/lib/tinycbor/src/cborparser.c"),"-o",str(work/"test")]
  subprocess.run(command,check=True,timeout=60)
  subprocess.run([str(work/"test")],check=True,timeout=30)
  driver=ROOT/"firmware_p4/components/Drivers/input_manager"
  text=(driver/"input_manager.c").read_text()
  functions=text[text.index("static const char *TAG"):text.index("static void sample_timer_cb")]
  functions+=text[text.index("void input_sim_press"):]
  write("input_presence.c", """#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "input_manager.h"
#define GPIO_BTN_UP_PIN 0
#define GPIO_BTN_DOWN_PIN 1
#define GPIO_BTN_LEFT_PIN 2
#define GPIO_BTN_RIGHT_PIN 3
#define GPIO_BTN_OK_PIN 4
#define GPIO_BTN_BACK_PIN 5
#define ESP_LOGW(tag,...) ((void)(tag))
#define pdTRUE 1
typedef void *QueueHandle_t;
typedef void *esp_timer_handle_t;
static int levels[INPUT_BTN_COUNT]={1,1,1,1,1,1};
static int64_t clock_us;
static int gpio_get_level(unsigned pin){assert(pin<6);return levels[pin];}
static int64_t esp_timer_get_time(void){return clock_us;}
static int xQueueSend(void *q,const input_event_t *event,unsigned wait){(void)q;(void)event;assert(!wait);return pdTRUE;}
"""+functions+r"""
static void samples(unsigned count){for(unsigned i=0;i<count;i++){clock_us+=5000;sample_button(INPUT_BTN_OK,clock_us/1000);}}
int main(void){
 assert(input_physical_press_generation(INPUT_BTN_OK)==0);
 input_sim_press(INPUT_BTN_OK,100);samples(10);assert(s_held[INPUT_BTN_OK]&&input_physical_press_generation(INPUT_BTN_OK)==0);
 samples(20);assert(!s_held[INPUT_BTN_OK]);
 levels[INPUT_BTN_OK]=0;samples(3);assert(input_physical_press_generation(INPUT_BTN_OK)==0);
 levels[INPUT_BTN_OK]=1;samples(5);levels[INPUT_BTN_OK]=0;samples(5);assert(input_physical_press_generation(INPUT_BTN_OK)==1);
 samples(200);assert(input_physical_press_generation(INPUT_BTN_OK)==1);
 levels[INPUT_BTN_OK]=1;samples(5);levels[INPUT_BTN_OK]=0;samples(5);assert(input_physical_press_generation(INPUT_BTN_OK)==2);
 assert(input_physical_press_generation(INPUT_BTN_COUNT)==0);
 puts("PASS: production button sampler separates physical presence from simulated input, bounce and repeats");
}
""")
  subprocess.run([os.environ.get("CC","cc"),"-std=gnu11","-fsanitize=address,undefined",
   "-I"+str(work),"-I"+str(driver/"include"),str(work/"input_presence.c"),"-o",str(work/"input_presence")],check=True,timeout=60)
  subprocess.run([str(work/"input_presence")],check=True,timeout=30)


if __name__=="__main__":
 main()
