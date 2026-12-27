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

"""Compile production security with real sodium/OpenSSL crypto and explicit OS/NVS fakes."""
import contextlib
import ctypes
import importlib.util
import io
import signal
import struct
import types
from unittest.mock import patch
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

ROOT=Path(__file__).resolve().parents[2]
SERVICE=ROOT/'firmware_p4/components/Service'
sys.path.insert(0,str(ROOT/'tools/host_link'))
from hb_pairing import Handshake, mac16, verify_frame

def fixtures(path):
    files={
      'esp_err.h': '#pragma once\n#include <stdint.h>\n#include <stddef.h>\ntypedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_FAIL -1\n#define ESP_ERR_NO_MEM 0x101\n#define ESP_ERR_INVALID_ARG 0x102\n#define ESP_ERR_INVALID_STATE 0x103\n#define ESP_ERR_INVALID_SIZE 0x104\n#define ESP_ERR_INVALID_CRC 0x109\n#define ESP_ERR_TIMEOUT 0x107\n#define ESP_ERR_NVS_NOT_FOUND 0x1102\nconst char *esp_err_to_name(esp_err_t);\n',
      'led_control.h': '#pragma once\nvoid led_signal_info(void);\nvoid led_signal_error(void);\n',
      'spi_protocol.h': '#pragma once\n#define SPI_ID_HOST_WEB_ACCOUNT_GET 0x89\n#define SPI_ID_HOST_WEB_ACCOUNT_SET 0x8a\n#define SPI_STATUS_OK 0\n#define SPI_STATUS_ERROR 1\n#define SPI_STATUS_INVALID_ARG 2\n',
      'esp_log.h': '#pragma once\n#define ESP_LOGE(tag,...) ((void)(tag))\n#define ESP_LOGW(tag,...) ((void)(tag))\n#define ESP_LOGI(tag,...) ((void)(tag))\n',
      'esp_timer.h': '#pragma once\n#include <stdint.h>\nint64_t esp_timer_get_time(void);\n',
      'esp_mac.h': '#pragma once\n#include "esp_err.h"\n#define ESP_MAC_BASE 0\nesp_err_t esp_read_mac(uint8_t *,int);\n',
      'esp_random.h': '#pragma once\n#include <stddef.h>\nvoid esp_fill_random(void *,size_t);\n',
      'nvs.h': '#pragma once\n#include "esp_err.h"\ntypedef int nvs_handle_t;\n#define NVS_READWRITE 0\nesp_err_t nvs_open(const char *,int,nvs_handle_t *);\nesp_err_t nvs_get_blob(nvs_handle_t,const char *,void *,size_t *);\nesp_err_t nvs_set_blob(nvs_handle_t,const char *,const void *,size_t);\nesp_err_t nvs_commit(nvs_handle_t);\nvoid nvs_close(nvs_handle_t);\n',
      'freertos/FreeRTOS.h': '#pragma once\n#include <stdint.h>\n#define portMAX_DELAY UINT32_MAX\n',
      'freertos/semphr.h': '#pragma once\n#include <stdint.h>\ntypedef void *SemaphoreHandle_t;\nvoid *xSemaphoreCreateRecursiveMutex(void);\nint xSemaphoreTakeRecursive(void *,uint32_t);\nint xSemaphoreGiveRecursive(void *);\n',
      'mbedtls/md.h': '#pragma once\n#include <stdint.h>\n#include <stddef.h>\ntypedef struct {int unused;} mbedtls_md_info_t;\n#define MBEDTLS_MD_SHA256 1\nconst mbedtls_md_info_t *mbedtls_md_info_from_type(int);\nint mbedtls_md_hmac(const mbedtls_md_info_t *,const uint8_t *,size_t,const uint8_t *,size_t,uint8_t *);\n',
      'mbedtls/hkdf.h': '#pragma once\n#include "mbedtls/md.h"\nint mbedtls_hkdf(const mbedtls_md_info_t *,const uint8_t *,size_t,const uint8_t *,size_t,const uint8_t *,size_t,uint8_t *,size_t);\n',
      'mbedtls/platform_util.h': '#pragma once\n#include <stddef.h>\nvoid mbedtls_platform_zeroize(void *,size_t);\n'}
    files['firmware_crypto.h'] = (ROOT / 'tools/crypto/fixtures/firmware_crypto.h').read_text()
    for name,text in files.items():
        dest=path/name;dest.parent.mkdir(parents=True,exist_ok=True);dest.write_text((ROOT / "common/crypto/firmware_crypto.h").read_text().split("#ifndef", 1)[0] + text)

def interop(path):
    lib=ctypes.CDLL(str(path))
    lib.pairing_test_boot()
    lib.host_link_sec_is_authenticated.restype=ctypes.c_bool
    lib.host_link_sec_finish.argtypes=[ctypes.c_void_p,ctypes.c_size_t,ctypes.c_void_p,ctypes.c_uint32]
    lib.host_link_sec_finish.restype=ctypes.c_bool
    lib.host_link_sec_handle_hello.argtypes=[ctypes.c_void_p,ctypes.c_uint16,ctypes.c_void_p,ctypes.c_size_t,ctypes.POINTER(ctypes.c_size_t)]
    client=Handshake(bytes(range(1,33)))
    ack=ctypes.create_string_buffer(71);length=ctypes.c_size_t()
    assert lib.host_link_sec_handle_hello(client.hello,len(client.hello),ack,71,ctypes.byref(length))==0
    for index in (0,1,17,49,55,70):
        altered=bytearray(ack.raw);altered[index]^=1
        try:client.accept(bytes(altered))
        except PermissionError:pass
        else:raise AssertionError('client accepted altered handshake transcript')
    assert client.accept(ack.raw)==b'ABCDEF'
    assert not lib.host_link_sec_is_authenticated()
    span=bytes.fromhex('0101010000000300120000');mac=mac16(client.k_a2d,span)
    assert lib.host_link_sec_finish(span,len(span),mac,1)
    out=ctypes.create_string_buffer(16)
    assert lib.host_link_sec_sign_outbound(span,len(span),out)==1
    assert out.raw==mac16(client.k_d2a,span)
    print('PASS: production C security interoperates with Python cryptography X25519 and authenticates automatically with matching directional keys')

def web_accounts(path):
    import hashlib
    from cryptography.hazmat.primitives.kdf.hkdf import HKDF
    from cryptography.hazmat.primitives import hashes
    lib = ctypes.CDLL(str(path))
    lib.pairing_test_boot()
    lib.pairing_test_clock.argtypes = [ctypes.c_int64]
    lib.host_link_sec_handle_web_hello.argtypes = [ctypes.c_void_p, ctypes.c_uint16,
        ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
    lib.host_link_sec_finish.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_uint32]
    lib.host_link_sec_finish.restype = ctypes.c_bool
    lib.host_link_sec_web_account_handle.argtypes = [ctypes.c_uint16, ctypes.c_void_p,
        ctypes.c_uint16, ctypes.c_void_p, ctypes.c_uint16, ctypes.POINTER(ctypes.c_uint16)]
    clock = 100000000
    def login(key, success=True):
        nonlocal clock
        clock += 2000000; lib.pairing_test_clock(clock)
        client = Handshake(key); ack = ctypes.create_string_buffer(71); size = ctypes.c_size_t()
        error = lib.host_link_sec_handle_web_hello(client.hello, len(client.hello), ack, 71, ctypes.byref(size))
        if not success:
            assert error != 0
            return None
        assert error == 0
        client.accept(ack.raw)
        span = bytes.fromhex('0101010000000300120000')
        assert lib.host_link_sec_finish(span, len(span), mac16(client.k_a2d, span), 1)
        return client
    def command(op, body=b''):
        output = ctypes.create_string_buffer(33); size = ctypes.c_uint16()
        error = lib.host_link_sec_web_account_handle(op, body, len(body), output, 33, ctypes.byref(size))
        return error, output.raw[:size.value]
    def credential(user, password):
        return hashlib.pbkdf2_hmac('sha256', password.encode(), ('highboy-web-login-v1:' + user).encode(), 100000)
    default = credential('octobit', 'octobit')
    lib.host_link_sec_reset()
    assert command(0x89)[0] != 0
    login(bytes(range(1, 33)), False)  # BLE/USB PSK cannot enter the Web transport.
    client = login(default)
    assert command(0x89) == (0, b'octobit' + bytes(26))
    nonce = os.urandom(32); new_key = credential('lab-user', 'new secret')
    mask = HKDF(algorithm=hashes.SHA256(),length=32,salt=nonce,info=b'highboy-web-account-v1').derive(client.k_a2d)
    body = b'lab-user' + bytes(25) + nonce + bytes(a ^ b for a,b in zip(mask,new_key))
    assert command(0x8a, body[:-1])[0] != 0
    assert command(0x8a, b' ' + body[1:])[0] != 0
    lib.pairing_test_fail_persist(-1)
    assert command(0x8a,body)[0] != 0
    assert command(0x89)[1].startswith(b'octobit\0')
    lib.pairing_test_fail_persist(0)
    assert command(0x8a,body)[0] == 0
    assert command(0x89)[1].startswith(b'lab-user\0')
    login(default,False)
    login(credential('lab-user','wrong'),False)
    client = login(new_key)
    assert lib.host_link_sec_init() == 0  # Reload from fake NVS, not a cached record.
    client = login(new_key)
    assert command(0x89)[1].startswith(b'lab-user\0')
    ack = ctypes.create_string_buffer(71); size = ctypes.c_size_t()
    assert lib.host_link_sec_handle_web_hello(client.hello,len(client.hello),ack,71,ctypes.byref(size)) == 0x107
    # Web account changes do not rotate the normal Companion credential.
    legacy = Handshake(bytes(range(1,33)))
    assert lib.host_link_sec_handle_hello(legacy.hello,len(legacy.hello),ack,71,ctypes.byref(size)) == 0
    lib.pairing_test_corrupt_web_account()
    assert lib.host_link_sec_init() == 0
    login(default, False)
    login(new_key, False)
    print('PASS: Web defaults, transport isolation, failed saves, wrapped account rotation, wrong passwords, NVS reload and rate limiting')

def load_client(name):
    serial=types.ModuleType('serial');tools=types.ModuleType('serial.tools')
    tools.list_ports=types.SimpleNamespace(comports=lambda:[])
    spec=importlib.util.spec_from_file_location('pairing_test_'+name,ROOT/'tools/host_link'/f'{name}.py')
    module=importlib.util.module_from_spec(spec)
    with patch.dict(sys.modules,{'serial':serial,'serial.tools':tools}):spec.loader.exec_module(module)
    return module


def clients(lib):
    class Serial:
        def __init__(self,drop_ready):
            self.queue=bytearray();self.finishes=0;self.drop_ready=drop_ready
            self.operations = []
            self.closed = False

        def close(self):
            self.closed = True

        def write(self,frame):
            assert not self.closed
            body=frame[10:-16] if frame[3] else frame[10:]
            if body[0]==0x10:
                ack=ctypes.create_string_buffer(71);length=ctypes.c_size_t()
                assert lib.host_link_sec_handle_hello(body[3:],len(body)-3,ack,71,ctypes.byref(length))==0
                payload=bytes([0x11,0,0])+ack.raw
                self.queue+=b'HB'+bytes([1,0])+struct.pack('<IH',0,len(payload))+payload
            elif body[0]==0x12:
                self.finishes+=1
                assert lib.host_link_sec_finish(frame[2:-16],len(frame)-18,frame[-16:],1)
                if self.drop_ready and self.finishes == 1:
                    return len(frame)
                ready=b'HB'+bytes([1,1])+struct.pack('<IH',self.finishes,3)+bytes([0x13,0,0])
                out=ctypes.create_string_buffer(16)
                assert lib.host_link_sec_sign_outbound(ready[2:],len(ready)-2,out)
                self.queue+=ready+out.raw
            elif body[:2] == b'\x01\x13':
                counter = struct.unpack_from('<I', frame, 4)[0]
                assert counter == len(self.operations) + 2 and frame[3] == 1
                assert lib.host_link_sec_verify_inbound(frame[2:-16], len(frame)-18, frame[-16:], counter)
                ticket = struct.pack('<I', 7)
                if not self.operations:
                    assert body[2:] == bytes.fromhex('20 02 17 ff 00 00 00 00 00 02 00 00 00 00 00')
                    value = ticket
                else:
                    assert self.operations == [0x20] and body[2:] == b'\x21' + ticket
                    value = bytes([1, 7, 23, 0]) + ticket + bytes(19)
                self.operations.append(body[2])
                reply = bytes([2, 0x13, body[2], 0]) + value
                packet = b'HB' + bytes([1, 1]) + struct.pack('<IH', counter, len(reply)) + reply
                mac = ctypes.create_string_buffer(16)
                assert lib.host_link_sec_sign_outbound(packet[2:], len(packet)-2, mac)
                self.queue += packet + mac.raw
            else:
                raise AssertionError('unexpected client frame')
            return len(frame)
        def read(self,count):
            count = min(count, 13)
            result=bytes(self.queue[:count]);del self.queue[:count];return result
    for name in ('cli','hb_push'):
        lib.host_link_sec_reset()
        module=load_client(name)
        if name == 'cli':
            maintenance_clients(lib, module, Serial)
            lib.host_link_sec_reset()
        link=object.__new__(module.Link);link.ser=Serial(name=='hb_push');link.buf=bytearray();link.k_a2d=link.k_d2a=None;link.tx_counter=0
        assert link.handshake(bytes(range(1,33)))=='41:42:43:44:45:46'
        assert lib.host_link_sec_is_authenticated() and link.tx_counter==2 and link.rx_counter==link.ser.finishes
        valid=b'HB'+bytes([1,1])+struct.pack('<IH',link.rx_counter+1,3)+bytes([2,0,0])
        valid+=mac16(link.k_d2a,valid[2:]);link.ser.queue+=valid
        assert link._read_frame(1e30)==valid
        link.ser.queue+=valid
        try:link._read_frame(1e30)
        except PermissionError:pass
        else:raise AssertionError('client accepted a replay')
        invalid=bytearray(valid);invalid[-1]^=1;link.ser.queue+=invalid
        try:link._read_frame(1e30)
        except PermissionError:pass
        else:raise AssertionError('client accepted a forged response')
    print('PASS: both actual USB clients authenticate with PSK alone, recover a lost READY and reject replayed/forged responses; serial is a fake')


def maintenance_run(cli, port, words, *, is_ble, auto_usb=False, expected_error=None):
    import pc_monitor_ble as ble
    device = types.SimpleNamespace(name="Highboy-test", address="test-address")
    adv = types.SimpleNamespace(local_name=device.name, service_uuids=[ble.SERVICE_UUID])
    bleak, errors = types.ModuleType("bleak"), types.ModuleType("bleak.exc")
    errors.BleakError = type("BleakError", (Exception,), {})

    class Scanner:
        @staticmethod
        async def discover(**kwargs):
            assert kwargs["return_adv"] and kwargs["service_uuids"] == [ble.SERVICE_UUID]
            return {device.address: (device, adv)}

    class Client:
        mtu_size = 23

        def __init__(self, selected, disconnected_callback, timeout):
            assert selected is device and timeout > 0
            self.disconnected = disconnected_callback
            self.inbound = bytearray()

        async def __aenter__(self):
            self.is_connected = True
            return self

        async def __aexit__(self, *args):
            self.is_connected = False
            self.disconnected(self)
            port.close()

        async def start_notify(self, characteristic, notify):
            assert characteristic == ble.TX_UUID
            self.notify = notify

        async def write_gatt_char(self, characteristic, data, response):
            assert response and characteristic == ble.RX_UUID and 0 < len(data) <= 20
            self.inbound.extend(data)
            if len(self.inbound) >= 10:
                size = 10 + struct.unpack_from('<H', self.inbound, 8)[0] + self.inbound[3] * 16
                assert len(self.inbound) <= size
                if len(self.inbound) == size:
                    port.write(bytes(self.inbound))
                    self.inbound.clear()
                    while port.queue:
                        self.notify(ble.TX_UUID, port.read(20))

    bleak.BleakClient, bleak.BleakScanner = Client, Scanner
    original = signal.getsignal(signal.SIGINT)
    assert not (auto_usb and is_ble)
    options = ["--ble", "--device", device.name] if is_ble else []
    if not (is_ble or auto_usb):
        options = ["--port", "usb-test"]
    ports = [types.SimpleNamespace(vid=0xCAFE, pid=0x4005, device="logs"),
             types.SimpleNamespace(vid=0xFFFF, pid=0x4004, device="unrelated"),
             types.SimpleNamespace(vid=0xCAFE, pid=0x4004, device="usb-test")]
    args = ["cli.py", *options, "rfid", *words]
    out, err = io.StringIO(), io.StringIO()
    with patch.dict(sys.modules, {"bleak": bleak, "bleak.exc": errors}), \
            patch.object(cli.list_ports, "comports", return_value=ports) as enumerate_ports, \
            patch.object(cli.serial, "Serial", create=True, return_value=port) as usb, \
            patch.object(sys, "argv", args), patch.dict(os.environ, {"HB_PSK": bytes(range(1, 33)).hex()}), \
            contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        try:
            cli.main()
        except SystemExit as error:
            assert expected_error and expected_error in str(error), (words, str(error))
        else:
            assert not expected_error, words
    assert port.closed and not port.queue and signal.getsignal(signal.SIGINT) == original
    assert "41:42:43:44:45:46" in err.getvalue()
    if auto_usb:
        enumerate_ports.assert_called_once_with()
    else:
        enumerate_ports.assert_not_called()
    if is_ble:
        usb.assert_not_called()
        assert "Companion > Bluetooth" in out.getvalue() and "PC Monitor" not in out.getvalue()
    else:
        usb.assert_called_once_with("usb-test", timeout=0.1)
    return out.getvalue(), err.getvalue()


def maintenance_clients(lib, cli, serial_class):
    for is_ble in (False, True):
        lib.host_link_sec_reset()
        port = serial_class(False)
        out, err = maintenance_run(cli, port, ["favorites"], is_ble=is_ble)
        assert port.operations == [0x20, 0x21] and port.finishes == 1
        assert "No favorites." in out and "admitted, ticket 7" in err
    print("PASS: RFID CLI with production PSK v2 authentication, fragmented fake USB and BLE GATT")


def ui_test(command,tmp):
    source=(ROOT/'firmware_p4/components/Applications/ui/screens/bluetooth/ble_companion_ui.c').read_text()
    start=source.index('void ui_companion_pairing_stop(void) {')
    stop=source[start:source.index('static void deleted(',start)]
    start=source.index('static void input(const input_event_t *event, void *context) {')
    function=source[start:]
    prefix=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#define INPUT_ACTION_PRESS 1
#define INPUT_BTN_OK 1
#define INPUT_BTN_BACK 2
#define INPUT_BTN_UP 3
#define INPUT_BTN_DOWN 4
#define SCREEN_BLE_MENU 3
typedef enum {COMPANION_TRANSPORT_BLE,COMPANION_TRANSPORT_WEB,
              COMPANION_TRANSPORT_COUNT} companion_transport_t;
#define COMPANION_SESSION_ERROR 4
#define ESP_OK 0
#define LV_ANIM_ON 1
#define ESP_LOGW(...) ((void)0)
typedef int esp_err_t;
typedef struct {int action,button;} input_event_t;
typedef struct {int state,transport,error;} companion_session_snapshot_t;
static void *s_timer,*s_pair_view,*s_rows[2],*s_footer;
static bool s_has_started,s_wants_exit,s_can_start=true,s_start_failed,exclusive;
static companion_transport_t s_selected;
static int s_drawn_state,start_error;
static unsigned stops,exits,timer_deletes,key_toggles,starts,polls;
static void companion_session_stop(void){++stops;}
static bool companion_session_is_exclusive(void){return exclusive;}
static int companion_session_start(companion_transport_t selected){assert(selected==s_selected);++starts;return start_error;}
static void ui_chrome_footer_set_text(void *footer,const char *text){(void)footer;assert(strstr(text,"Stopping"));}
static void ui_list_value_row_focus(void *row,bool focused){(void)row;(void)focused;}
static void lv_obj_scroll_to_view(void *row,int animation){(void)row;assert(animation==1);}
static void psk_qr_ui_toggle_key(void *view){assert(view);++key_toggles;}
static void lv_timer_delete(void *timer){assert(timer);++timer_deletes;}
static void show_session(const companion_session_snapshot_t *snapshot){assert(snapshot->error==start_error);}
static void led_signal_warning(void){}
static void poll(void *timer){assert(timer);++polls;}
static void ui_switch_screen(int id){assert(id==3);++exits;}
"""
    suffix=r"""
int main(void){
 input_event_t event={.action=INPUT_ACTION_PRESS,.button=INPUT_BTN_OK};
 input(&event,NULL);assert(!starts);
 s_timer=&starts;event.button=INPUT_BTN_DOWN;input(&event,NULL);assert(s_selected==COMPANION_TRANSPORT_WEB);
 event.button=INPUT_BTN_OK;input(&event,NULL);assert(starts==1&&s_has_started&&polls==1);
 s_pair_view=&starts;input(&event,NULL);assert(key_toggles==1&&starts==1);
 event.button=INPUT_BTN_BACK;exclusive=true;input(&event,NULL);assert(stops==1&&s_wants_exit&&!exits);
 exclusive=false;input(&event,NULL);assert(exits==1);
 ui_companion_pairing_stop();assert(!s_timer&&!s_pair_view&&timer_deletes==1);
 ui_companion_pairing_stop();assert(timer_deletes==1);
 s_has_started=false;s_timer=&starts;start_error=9;event.button=INPUT_BTN_OK;
 input(&event,NULL);assert(s_start_failed&&s_drawn_state==COMPANION_SESSION_ERROR);
 return 0;
}
"""
    (tmp/'ui.c').write_text(source.split('#include')[0]+prefix+stop+function+suffix)
    cc=[*shlex.split(os.environ.get('CC','cc')),'-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined']
    subprocess.run([*cc,str(tmp/'ui.c'),'-o',str(tmp/'ui')],check=True,timeout=60)
    subprocess.run([str(tmp/'ui')],check=True,timeout=30)
    manager=(ROOT/'firmware_p4/components/Applications/ui/ui_manager.c').read_text()
    assert 'case SCREEN_COMPANION_PAIRING:\n      return ui_companion_pairing_stop;' in manager
    print('PASS: Companion transport selection, start failure, key toggle and exclusive BACK cleanup')


def core_hello_test(command, ldflags, tmp):
    source = (SERVICE / 'host_link/host_link.c').read_text()
    start = source.index('static void handle_hello(const uint8_t *payload, uint16_t plen) {')
    handler = source[start:source.index('static void dispatch_cmd(', start)]
    fixture = r"""
#include <assert.h>
#include <string.h>
#include "host_link_sec.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#define HOST_LINK_VER 1
#define HOST_TYPE_HELLO_ACK 0x11
#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))
static const char *TAG = "CORE_TEST";
static uint32_t s_generation, s_dispatch_generation, s_ready_generation;
static uint32_t s_worker_generation, s_tx_counter;
static size_t s_acc_len;
static int s_state_lock;
static void *s_writer;
static void *s_web_writer;
static void *s_lock;
static uint8_t s_ack[HOST_LINK_HELLO_ACK_SIZE];
static size_t s_ack_len;
static void teardown_session(void) {}
static void emit_frame(uint32_t generation, uint8_t type, uint8_t category,
                       uint8_t op, const uint8_t *payload, uint16_t length) {
  assert(generation == s_generation && type == HOST_TYPE_HELLO_ACK);
  assert(category == 0 && op == 0 && length == sizeof(s_ack));
  memcpy(s_ack, payload, length); s_ack_len = length;
}
"""
    wrapper = r"""
size_t core_test_hello(const uint8_t *payload, uint16_t length, uint8_t *ack) {
  if (!s_lock) s_lock = xSemaphoreCreateRecursiveMutex();
  s_generation = s_dispatch_generation = 1;
  s_writer = &s_state_lock; s_ack_len = 0;
  handle_hello(payload, length);
  if (s_ack_len) {
    assert(s_ready_generation == s_generation && s_dispatch_generation == 0);
    memcpy(ack, s_ack, s_ack_len);
  }
  return s_ack_len;
}
"""
    (tmp / 'core_hello.c').write_text(source.split('#include')[0] + fixture + handler + wrapper)
    subprocess.run([*command, str(tmp / 'core_hello.c'), '-shared', '-fPIC', *ldflags,
                    '-o', str(tmp / 'core_hello.so')], check=True, timeout=60)
    lib = ctypes.CDLL(str(tmp / 'core_hello.so'))
    lib.pairing_test_boot()
    lib.core_test_hello.argtypes = [ctypes.c_void_p, ctypes.c_uint16, ctypes.c_void_p]
    lib.core_test_hello.restype = ctypes.c_size_t
    lib.host_link_sec_is_authenticated.restype = ctypes.c_bool
    lib.host_link_sec_finish.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_uint32]
    lib.host_link_sec_finish.restype = ctypes.c_bool
    ack = ctypes.create_string_buffer(71)
    client = Handshake(bytes(range(1, 33)))
    wrong_psk = Handshake(bytes(32))
    for payload in (bytes([1]) + bytes(16), client.hello[:-1], bytes([1]) + client.hello[1:], wrong_psk.hello):
        lib.host_link_sec_reset()
        assert lib.core_test_hello(payload, len(payload), ack) == 0
        assert not lib.host_link_sec_is_authenticated()
    assert lib.core_test_hello(client.hello, len(client.hello), ack) == 71, 'production core discarded v2 HELLO'
    client.accept(ack.raw)
    assert not lib.host_link_sec_is_authenticated()
    span=bytes.fromhex('0101010000000300120000')
    assert lib.host_link_sec_finish(span,len(span),mac16(client.k_a2d,span),1)
    assert lib.host_link_sec_is_authenticated()
    print('PASS: production HELLO handler rejects wrong PSK and authenticates v2 with no UI/window')


def crypto_flags():
    cflags=shlex.split(os.environ.get('HOST_LINK_TEST_CFLAGS',''))
    ldflags=shlex.split(os.environ.get('HOST_LINK_TEST_LDFLAGS',''))
    if not ldflags:
        cflags+=shlex.split(subprocess.check_output(['pkg-config','--cflags','libsodium','openssl'],text=True))
        ldflags=shlex.split(subprocess.check_output(['pkg-config','--libs','libsodium','openssl'],text=True))
    return cflags, ldflags


def main():
    cflags, ldflags = crypto_flags()
    with tempfile.TemporaryDirectory(prefix='tos-pairing-') as tmp:
        tmp=Path(tmp);fixtures(tmp)
        command=[*shlex.split(os.environ.get('CC','cc')),'-std=c11','-D_XOPEN_SOURCE=700','-Wall','-Wextra','-Werror','-pthread',
                 '-I',str(tmp),'-I',str(SERVICE/'host_link/include'),*cflags,
                 str(SERVICE/'host_link/host_link_sec.c'),str(ROOT/'tools/host_link/tests/pairing_crypto_shim.c')]
        subprocess.run([*command,'-fsanitize=address,undefined','-fno-sanitize-recover=all',
                       str(ROOT/'tools/host_link/tests/test_pairing.c'),*ldflags,'-o',str(tmp/'test')],check=True,timeout=60)
        subprocess.run([str(tmp/'test')],check=True,timeout=30)
        subprocess.run([*command,'-shared','-fPIC',*ldflags,'-o',str(tmp/'pairing.so')],check=True,timeout=60)
        core_hello_test(command, ldflags, tmp)
        interop(tmp/'pairing.so')
        clients(ctypes.CDLL(str(tmp/'pairing.so')))
        web_accounts(tmp/'pairing.so')
        ui_test(command,tmp)

if __name__=='__main__':main()
