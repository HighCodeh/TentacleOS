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

"""Production streaming-mic lifecycle with explicit I2S failure/reentrancy fakes."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/"firmware_p4/components/Drivers/audio_i2s/audio_i2s.c").read_text()
def extract(signature):
    start=source.index(signature); end=source.index("{",start)+1; depth=1
    while depth:
        depth+=(source[end]=="{")-(source[end]=="}"); end+=1
    return source[start:end]
functions="\n".join(extract(signature) for signature in (
    "static esp_err_t mic_release(", "esp_err_t audio_i2s_mic_session_start(",
    "int audio_i2s_mic_session_read(", "esp_err_t audio_i2s_mic_session_stop(",
    "esp_err_t audio_i2s_mic_stream_start(",
    "int audio_i2s_mic_stream_read(", "esp_err_t audio_i2s_mic_stream_stop_checked(",
    "void audio_i2s_mic_stream_stop("))
fixture=r"""
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <assert.h>
typedef int esp_err_t;
typedef void *i2s_chan_handle_t;
typedef int i2s_chan_config_t;
typedef int i2s_pdm_rx_config_t;
#define ESP_ERR_INVALID_ARG 2
#define ESP_ERR_NOT_FOUND 9
#define ESP_OK 0
#define ESP_ERR_TIMEOUT 7
#define ESP_ERR_INVALID_STATE 8
#define MIC_READ_WAIT_MS 300
#define MIC_SETTLE_MS 120
#define MIC_SAMPLE_BYTES sizeof(int16_t)
#define I2S_NUM_0 0
#define I2S_ROLE_MASTER 0
#define I2S_CHANNEL_DEFAULT_CONFIG(a,b) 0
#define pdMS_TO_TICKS(ms) ((ms)/10)
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
static void *s_rx_stream;
static bool s_rx_enabled;
static uint32_t s_rx_rate;
static atomic_bool s_rx_busy;
static const void *s_rx_owner;
static const uint8_t s_rx_legacy_owner;
static int new_error,init_error,enable_error,disable_error,delete_error,read_error;
static int creates,deletes,disables,reads,reenter;
static size_t read_bytes=4;
int audio_i2s_mic_stream_start(uint32_t);
int audio_i2s_mic_stream_stop_checked(void);
static void vTaskDelay(int ticks){assert(ticks==12);}
static void mic_pdm_config(int *config,uint32_t rate){*config=(int)rate;}
static int i2s_new_channel(int *config,void *tx,void **rx){creates++;if(!new_error)*rx=(void*)1;return new_error;}
static int i2s_channel_init_pdm_rx_mode(void *rx,int *config){assert(rx);return init_error;}
static int i2s_channel_enable(void *rx){assert(rx);return enable_error;}
static int i2s_channel_disable(void *rx){assert(rx);disables++;return disable_error;}
static int i2s_del_channel(void *rx){assert(rx);deletes++;return delete_error;}
static int i2s_channel_read(void *rx,void *buffer,size_t bytes,size_t *got,int timeout){
 assert(rx&&buffer&&bytes==8&&timeout==300);reads++;
 if(reenter){assert(audio_i2s_mic_stream_stop_checked()==ESP_ERR_TIMEOUT);assert(audio_i2s_mic_stream_start(16000)==ESP_ERR_TIMEOUT);assert(s_rx_stream);}
 *got=read_bytes;return read_error;
}
/* FUNCTIONS */
int main(void){
 assert(audio_i2s_mic_stream_stop_checked()==0);
 new_error=41;assert(audio_i2s_mic_stream_start(16000)==41&&!s_rx_stream&&!s_rx_busy);new_error=0;
 init_error=42;delete_error=43;assert(audio_i2s_mic_stream_start(16000)==42&&s_rx_stream&&!s_rx_enabled);
 int count=creates;assert(audio_i2s_mic_stream_start(16000)==43&&creates==count);
 assert(audio_i2s_mic_stream_stop_checked()==43&&s_rx_stream);
 delete_error=0;assert(audio_i2s_mic_stream_stop_checked()==0&&!s_rx_stream);init_error=0;
 enable_error=44;assert(audio_i2s_mic_stream_start(16000)==44&&!s_rx_stream);enable_error=0;
 for(int i=0;i<100;i++){
 assert(audio_i2s_mic_stream_start(16000)==0&&s_rx_enabled);
 count=creates;assert(audio_i2s_mic_stream_start(16000)==0&&creates==count);
 assert(audio_i2s_mic_stream_start(8000)==ESP_ERR_INVALID_STATE);
 int16_t buffer[4];reenter=1;assert(audio_i2s_mic_stream_read(buffer,4)==2);reenter=0;
 read_bytes=3;assert(audio_i2s_mic_stream_read(buffer,4)==0);read_bytes=10;assert(audio_i2s_mic_stream_read(buffer,4)==0);read_bytes=4;
 read_error=45;assert(audio_i2s_mic_stream_read(buffer,4)==0);read_error=0;
 disable_error=46;count=deletes;assert(audio_i2s_mic_stream_stop_checked()==46&&s_rx_stream&&s_rx_enabled&&deletes==count);
 disable_error=0;delete_error=47;assert(audio_i2s_mic_stream_stop_checked()==47&&s_rx_stream&&!s_rx_enabled);
 count=disables;delete_error=0;assert(audio_i2s_mic_stream_stop_checked()==0&&!s_rx_stream&&disables==count);
 assert(audio_i2s_mic_stream_read(buffer,4)==0&&!s_rx_busy);
 }
 int owner,other;int16_t samples[4];
 assert(audio_i2s_mic_session_start(NULL,16000)==ESP_ERR_INVALID_ARG);
 assert(audio_i2s_mic_session_stop(NULL)==ESP_ERR_INVALID_ARG);
 assert(audio_i2s_mic_session_start(&owner,16000)==0);
 count=creates;assert(audio_i2s_mic_stream_start(16000)==ESP_ERR_INVALID_STATE&&creates==count);
 assert(audio_i2s_mic_session_start(&other,16000)==ESP_ERR_INVALID_STATE);
 assert(audio_i2s_mic_stream_read(samples,4)==0);
 assert(audio_i2s_mic_session_read(&other,samples,4)==0);
 assert(audio_i2s_mic_session_read(&owner,samples,4)==2);
 assert(audio_i2s_mic_stream_stop_checked()==ESP_ERR_NOT_FOUND&&s_rx_enabled);
 assert(audio_i2s_mic_session_stop(&other)==ESP_ERR_NOT_FOUND&&s_rx_enabled);
 disable_error=ESP_ERR_INVALID_STATE;assert(audio_i2s_mic_session_stop(&owner)==ESP_ERR_INVALID_STATE&&s_rx_owner==&owner&&s_rx_enabled);disable_error=0;
 delete_error=47;assert(audio_i2s_mic_session_stop(&owner)==47&&s_rx_owner==&owner);
 assert(audio_i2s_mic_stream_start(16000)==ESP_ERR_INVALID_STATE);
 delete_error=0;assert(audio_i2s_mic_session_stop(&owner)==0&&!s_rx_owner);
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-mic-") as directory:
    p=Path(directory);(p/"test.c").write_text(fixture.replace("/* FUNCTIONS */",functions))
    subprocess.run(["clang","-std=c11","-fsanitize=address,undefined","-g",str(p/"test.c"),"-o",str(p/"test")],check=True)
    subprocess.run([str(p/"test")],check=True)
print("Microphone start/read/stop, retained cleanup and read/stop contention passed (I2S fakes)")
