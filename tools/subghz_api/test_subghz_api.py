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
#

"""Compile native Sub-GHz ownership, bounded backend and spectrum against explicit fakes."""
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
SERVICE=ROOT/'firmware_p4/components/Service'
DRIVER=ROOT/'firmware_p4/components/Drivers/cc1101'
APPS=ROOT/'firmware_p4/components/Applications/SubGhz'
HERE=Path(__file__).resolve().parent


def main(native_tx_only=False):
    with tempfile.TemporaryDirectory(prefix='subghz-api-') as temp:
        temp=Path(temp)
        (temp/'esp_err.h').write_text('''#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_TIMEOUT 0x107
''')
        for name in ['esp_log.h','esp_heap_caps.h','esp_timer.h','driver/rmt_rx.h','driver/rmt_tx.h',
                     'driver/rmt_encoder.h','driver/gpio.h','freertos/FreeRTOS.h','freertos/task.h',
                     'freertos/queue.h','freertos/semphr.h','pin_def.h','sys_prio.h','rom/ets_sys.h','led_control.h']:
            p=temp/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_text('#include "test_platform.h"\n')
        (temp/'esp_timer.h').write_text('#pragma once\n#include <stdint.h>\nint64_t esp_timer_get_time(void);\n')
        (temp/'led_control.h').write_text('#include <stdbool.h>\n#include <stdint.h>\n#define LED_ACTIVITY_SUBGHZ (1U << 1)\nvoid led_signal_error(void);\nvoid led_set_activity(uint32_t source, bool active);\n')
        (temp/'power_manager.h').write_text('#include "esp_err.h"\nesp_err_t power_manager_no_sleep_acquire(void);\nesp_err_t power_manager_no_sleep_release(void);\n')
        command=[*shlex.split(os.environ.get('CC','cc')),'-std=gnu11','-Wall','-Wextra','-Werror',
                 '-Wno-unused-parameter','-fsanitize=address,undefined','-fno-sanitize-recover=all','-pthread', str(DRIVER/'cc1101_config.c')]
        for folder in [temp,HERE/'fixtures',SERVICE/'app_runtime',SERVICE/'app_runtime/include',
                       SERVICE/'host_link/include',ROOT/'firmware_p4/components/Core/resource_mgr/include',
                       DRIVER/'include',APPS,APPS/'include',APPS/'protocols/include',
                       SERVICE/'flipper_subghz/include', SERVICE/'subghz_capture/include', SERVICE/'subghz_capture']:
            command+=['-I',str(folder)]
        # Compiling the production translation unit alone catches headers hidden by
        # the white-box backend harness, which includes stdatomic before its .c.
        source = SERVICE/'app_runtime/tos_api_subghz.c'
        standalone = subprocess.run([*command, '-fsyntax-only', str(source)],
                                    capture_output=True, text=True)
        if standalone.returncode:
            print(standalone.stderr)
            standalone.check_returncode()
        missing_atomic = temp/'missing_atomic.c'
        source_text = source.read_text()
        assert '#include <stdatomic.h>\n' in source_text
        missing_atomic.write_text(source_text.replace('#include <stdatomic.h>\n', '', 1))
        negative = subprocess.run([*command, '-fsyntax-only', str(missing_atomic)],
                                  capture_output=True, text=True)
        assert negative.returncode != 0 and 'atomic_bool' in negative.stderr, negative.stderr
        missing_timer = temp/'missing_timer.c'
        assert '#include "esp_timer.h"\n' in source_text
        missing_timer.write_text(source_text.replace('#include "esp_timer.h"\n', '', 1))
        negative_timer = subprocess.run([*command, '-fsyntax-only', str(missing_timer)],
                                       capture_output=True, text=True)
        assert negative_timer.returncode != 0 and 'esp_timer_get_time' in negative_timer.stderr, negative_timer.stderr
        print('PASS: standalone production translation unit; missing stdatomic and esp_timer includes are rejected')
        if os.environ.get('SUBGHZ_API_INCLUDE_ONLY') == '1':
            return
        binary=temp/'test'
        if native_tx_only:
            subprocess.run([*command,str(HERE/'test_native_tx.c'),'-o',str(binary)],check=True)
            subprocess.run([str(binary)],check=True,timeout=30)
            return
        diag_source=temp/'diag.c'
        diag_source.write_text((SERVICE/'app_runtime/tos_subghz_diag.c').read_text().replace(
            'static const char *TAG', 'void *test_diag_memcpy(void *, const void *, size_t);\n#undef memcpy\n#define memcpy test_diag_memcpy\nstatic const char *TAG', 1))
        subprocess.run([*command,str(HERE/'test_backend.c'),str(diag_source),str(SERVICE/'app_runtime/tos_subghz_stream.c'),str(SERVICE/'subghz_capture/subghz_capture.c'),str(DRIVER/'cc1101_lease.c'),
                        str(APPS/'subghz_protocol_serializer.c'),
                        '-o',str(binary)],check=True)
        subprocess.run([str(binary)],check=True,timeout=30)
        subprocess.run([*command,'-DSUBGHZ_TEST_SESSIONS','-Wno-unused-function',
                        str(HERE/'test_backend.c'),str(diag_source),str(SERVICE/'app_runtime/tos_subghz_stream.c'),str(SERVICE/'subghz_capture/subghz_capture.c'),str(DRIVER/'cc1101_lease.c'),
                        str(APPS/'subghz_protocol_serializer.c'),'-o',str(binary)],check=True)
        subprocess.run([str(binary)],check=True,timeout=30)
        # A controlled old-wait mutant must fail at the externally observable lock gate.
        blocked_source = temp/'tos_api_subghz.c'
        blocked_text = source_text.replace('(void)xQueueReceive(s_queue, &event, 0);',
                                           '(void)xQueueReceive(s_queue, &event, pdMS_TO_TICKS(request->timeout_ms));', 1)
        assert blocked_text != source_text
        blocked_source.write_text(blocked_text)
        blocked_binary = temp/'blocking_wait'
        subprocess.run([*command,'-DSUBGHZ_TEST_SESSIONS','-Wno-unused-function',
                        str(HERE/'test_backend.c'),str(diag_source),str(SERVICE/'app_runtime/tos_subghz_stream.c'),
                        str(SERVICE/'subghz_capture/subghz_capture.c'),str(DRIVER/'cc1101_lease.c'),
                        str(APPS/'subghz_protocol_serializer.c'),'-o',str(blocked_binary)],check=True)
        blocked = subprocess.run([str(blocked_binary)],capture_output=True,text=True,timeout=30)
        assert blocked.returncode != 0 and 'host_local_rf_lock(0)' in blocked.stderr, blocked.stdout+blocked.stderr
        blocked_source.unlink()
        print('PASS: restored blocking-wait negative control fails the app RF-lock delivery barrier')
        subprocess.run([*command,str(HERE/'test_stream.c'),'-o',str(binary)],check=True)
        subprocess.run([str(binary)],check=True,timeout=30)
        if os.environ.get('SUBGHZ_STREAM_REPLAY_DIR'):
            for capture in sorted(Path(os.environ['SUBGHZ_STREAM_REPLAY_DIR']).glob('*.rmt')):
                subprocess.run([str(binary),str(capture),str(capture.with_suffix('.windows'))],check=True,timeout=30)
        if os.environ.get('HIGHBOY_SUBGHZ_BACKEND_ONLY') == '1':
            return
        subprocess.run([*command, str(HERE/'test_replay.c'),
                        str(APPS/'subghz_protocol_serializer.c'), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True, timeout=30)
        source=(DRIVER/'cc1101.c').read_text()
        start=source.index('static esp_err_t write_burst_impl(')
        end=source.index('static esp_err_t read_register(',start)
        wrappers=source[start:end]
        signatures=list(re.finditer(r'^static (void|uint8_t|bool|esp_err_t) (\w+_impl)\(([^)]*)\);',wrappers,re.M))
        fake_impl=[];foreign_calls=[];native_calls=[]
        for match in signatures:
            ret,name,params=match.groups()
            fallback={'void':'','uint8_t':'return 42;','bool':'return true;','esp_err_t':'return ESP_OK;'}[ret]
            fake_impl.append(f'static {ret} {name}({params}) {{ ++s_calls; if(s_check_inflight) assert(cc1101_lease_acquire()==ESP_ERR_INVALID_STATE); {fallback} }}')
            args=[]
            if params!='void':
                for part in params.split(','):
                    arg=re.search(r'(\w+)\s*$',part).group(1)
                    args.append('&radio_config' if arg in ['config', 'out_config'] else 'buffer' if arg in ['buf','data','out_value'] else '3')
            call='cc1101_'+name[:-5]+'('+','.join(args)+')'
            public_ret=re.search(r'^(void|uint8_t|bool|esp_err_t) cc1101_'+name[:-5]+r'\(',wrappers,re.M).group(1)
            foreign_calls.append(call+';' if public_ret=='void' else 'assert('+call+'=='+('false' if public_ret=='bool' else 'ESP_ERR_INVALID_STATE' if public_ret=='esp_err_t' else '0')+');')
            native_calls.append(call+';')
        driver_test=(HERE/'test_lease.c').read_text().replace('/* WRAPPERS */','static cc1101_radio_config_t radio_config;\n'+wrappers+'\n'+'\n'.join(fake_impl))
        driver_test=driver_test.replace('/* FOREIGN_CALLS */','\n'.join(foreign_calls)).replace('/* NATIVE_CALLS */','\n'.join(native_calls))
        def function(signature):
            start=source.index(signature);opening=source.index('{',start);depth=1;end=opening+1
            while depth:
                depth+=(source[end]=='{')-(source[end]=='}');end+=1
            return source[start:end]
        driver_test=driver_test.replace('/* TRANSACTIONS */', function('static esp_err_t cc1101_txn(')+'\n'+function('static esp_err_t cc1101_reset_radio('))
        driver_test=driver_test.replace('/* COUNT */',str(len(signatures)))
        (temp/'lease_test.c').write_text(driver_test)
        subprocess.run([*command,str(temp/'lease_test.c'),str(DRIVER/'cc1101_lease.c'),'-o',str(binary)],check=True)
        subprocess.run([str(binary)],check=True,timeout=30)
        subprocess.run([*command,str(HERE/'test_native_tx.c'),'-o',str(binary)],check=True)
        subprocess.run([str(binary)],check=True,timeout=30)
        subprocess.run([*command,str(HERE/'test_brute.c'),'-o',str(binary)],check=True)
        subprocess.run([str(binary)],check=True,timeout=30)
        subprocess.run([*command,str(HERE/'test_spectrum.c'),'-o',str(binary)],check=True)
        subprocess.run([str(binary)],check=True,timeout=30)
        ui = ROOT/'firmware_p4/components/Applications/ui/screens/subghz'
        source = (ui/'subghz_send_ui.c').read_text()
        callbacks = '\n'.join(function(signature) for signature in [
            'static void stop_tx(void)', 'static void start_frame(void)',
            'static void refresh_tick_cb(lv_timer_t *timer)',
            'static void subghz_send_input(const input_event_t *event, void *context)'])
        harness = (HERE/'test_ui.c').read_text().replace('/* CALLBACK */', callbacks)
        (temp/'ui_test.c').write_text(harness)
        subprocess.run([*command, str(temp/'ui_test.c'), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True, timeout=30)
        source = (ui/'subghz_menu_ui.c').read_text()
        callbacks = '\n'.join(function(signature) for signature in [
            'static void rebuild_async(void *p)', 'static void info_del_confirm(bool confirm)',
            'void ui_subghz_menu_stop(void)'])
        saved_input = source.split('    case VIEW_SAVED:\n      switch', 1)[1]
        saved_input = '    case VIEW_SAVED:\n      switch' + saved_input.split('    case VIEW_SAVED_INFO:\n      switch', 1)[0]
        harness = (HERE/'test_saved_ui.c').read_text().replace('/* CALLBACKS */', callbacks).replace('/* SAVED_INPUT */', saved_input)
        (temp/'saved_test.c').write_text(harness)
        subprocess.run([*command, str(temp/'saved_test.c'), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True, timeout=30)
        (temp/'driver/gpio.h').write_text('#include "radio_platform.h"\n')
        (temp/'spi.h').write_text('#include "radio_platform.h"\n')
        (temp/'esp_check.h').write_text('#include "radio_platform.h"\n')
        for board_flags in ([], ['-DCONFIG_HIGHBOY_BOARD_V203=1']):
            subprocess.run([*command, *board_flags, str(HERE/'test_radio.c'), '-lm',
                            '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=30)



if __name__=='__main__':main()
