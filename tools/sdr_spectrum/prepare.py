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

"""Adapt pinned SDR task scheduling and forbid bulk fallback to internal RAM."""
import hashlib
import sys
from pathlib import Path
source, destination = map(Path, sys.argv[1:])
raw = source.read_bytes()
if hashlib.sha256(raw).hexdigest() != "3b18773704001f7792c78b6c2542fd9c1f07c499655952e2c7ce31ec3e1dde6a":
    raise SystemExit("RTL-SDR source changed; review Highboy scheduling/memory adaptation")
s = raw.decode()
s = '#include "sys_prio.h"\n' + s
for old, new in (
    ('static constexpr int kUsbCore = 0;', 'static constexpr int kUsbCore = SYS_CORE_RADIO;'),
    ('static constexpr int kDeliveryCore = portNUM_PROCESSORS > 1 ? 1 : 0;', 'static constexpr int kDeliveryCore = SYS_CORE_RADIO;'),
    ('static constexpr UBaseType_t kUsbPrio = 20;', 'static constexpr UBaseType_t kUsbPrio = SYS_PRIO_SERVICE_HI;'),
    ('static constexpr UBaseType_t kClientPrio = 19;', 'static constexpr UBaseType_t kClientPrio = SYS_PRIO_SERVICE_HI;'),
    ('static constexpr UBaseType_t kDeliveryPrio = 18;', 'static constexpr UBaseType_t kDeliveryPrio = SYS_PRIO_SERVICE_HI;'),
    ('        if (temp[i].data == nullptr) {\n            temp[i].data =\n                static_cast<uint8_t *>(heap_caps_malloc(slot_bytes, MALLOC_CAP_INTERNAL));\n        }\n', ''),
):
    if s.count(old) != 1:
        raise SystemExit("RTL-SDR adaptation location changed")
    s = s.replace(old, new)
# Accept the factory RTL2832U PID through the same descriptor/tuner checks.
start = s.index("static RtlProfileId identify_profile(")
end = s.index("/** Probe address;", start)
identity = s[start:end]
identity = identity.replace("    RtlProfileProbeResult probe{};", "    const uint16_t profile_pid = dd->idVendor == kVid && dd->idProduct == 0x2832 ? kPid : dd->idProduct;\n    RtlProfileProbeResult probe{};")
identity = identity.replace("dd->idVendor, dd->idProduct, mfg, prod", "dd->idVendor, profile_pid, mfg, prod")
identity = identity.replace("dd->idProduct == kPid", "profile_pid == kPid")
s = s[:start] + identity + s[end:]
# Stop new enumeration before accepting the SDK's already-empty device list.
shutdown_start = s.index("struct SessionShutdown {")
shutdown_end = s.index("static esp_err_t session_release", shutdown_start)
shutdown = s[shutdown_start:shutdown_end]
old = """        if (s_usb_session.free_requested && s_usb_session.all_devices_free.load(std::memory_order_acquire)) return ESP_OK;"""
new = """        const esp_err_t power_err = usb_host_lib_set_root_port_power(false);
        if (power_err != ESP_OK) return power_err;
        if (s_usb_session.free_requested && s_usb_session.all_devices_free.load(std::memory_order_acquire)) return ESP_OK;"""
assert shutdown.count(old) == 1
shutdown = shutdown.replace(old, new)
old = """            // No enumerated devices does not prove the enumeration EP0 pipe is gone.
            // IDF exposes no public enumeration-idle query; retain the host safely.
            ESP_LOGE(TAG, "uninstall: empty device list cannot prove enumeration idle; host retained");
            return ESP_ERR_INVALID_STATE;"""
new = """            // Root port is stopped; free_all covers pending and enumerating devices too.
            s_usb_session.all_devices_free = true;
            return ESP_OK;"""
assert shutdown.count(old) == 1
shutdown = shutdown.replace(old, new)
old = "    esp_err_t uninstall() { return usb_host_uninstall(); }"
new = """    esp_err_t uninstall() {
        // Event task is joined; consume late flags before SDK uninstall validation.
        uint32_t flags = 0;
        const esp_err_t err = usb_host_lib_handle_events(0, &flags);
        if (err != ESP_OK) return err;
        return usb_host_uninstall();
    }"""
assert shutdown.count(old) == 1
shutdown = shutdown.replace(old, new)
s = s[:shutdown_start] + shutdown + s[shutdown_end:]
destination.parent.mkdir(parents=True, exist_ok=True)
if not destination.exists() or destination.read_text() != s:
    destination.write_text(s)
