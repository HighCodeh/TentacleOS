<!--
Copyright (c) 2025 HIGH CODE LLC

TentacleOS is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

TentacleOS is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.
-->

# IMU motion service

Implementation: `firmware_p4/components/Service/imu`. The service depends on the
[QMI8658A driver](../qmi8658a/README.md) and power manager, never on LVGL or UI
headers. `imu_orientation` contains orientation and calibration mathematics;
`imu_motion` owns the sampling worker, synchronized snapshots and control requests.

`imu_motion_start()` initializes shared state before creating a pinned worker
using `SYS_PRIO_SERVICE_LO` / `SYS_CORE_UI`, as a display-feeding task. Only the
worker accesses the sensor. Consumers copy snapshots through
`imu_motion_snapshot()`; they must not access the private snapshot directly.
Center/calibration requests and stop flags use the same critical section.

The worker holds a no-sleep lease and retries sensor startup up to three times,
250 ms apart. Three consecutive read errors trigger a stop/start recovery;
three recoveries without a valid sample exhaust that automatic retry cycle.
An eight-second initial data deadline accommodates the driver's five-second
warm-up; after receiving data, a one-second absence of fresh samples counts as
a timeout. Successful reinitialization restarts orientation and calibration.
Roll/pitch use gravity correction; yaw is relative and can drift without a
magnetometer. Calibration rejects moving or invalid windows.

Stop requests graceful shutdown and waits up to 500 ms. It returns `ESP_OK`
when the worker has stopped, independently of an earlier sampling error in the
snapshot. If cleanup is still pending, it returns `ESP_ERR_TIMEOUT`; the worker
continues retrying sensor shutdown and retains its no-sleep lease until shutdown
and lease release succeed. Repeated stop calls are safe, and a new start is
rejected while the previous worker still owns resources.

The [monitor UI](../ui/README.md#imu-motion-monitor) owns display objects, timer
and model buffers, not the sensor worker's sample storage. Canvas, depth, model,
transformed vertices and projected points allocate explicitly in PSRAM on entry.
Partial initialization and screen deletion free all five buffers after stopping
the refresh timer; no internal-RAM fallback is used.

Run `python3 tools/highboy/test_imu_orientation.py` for rotations, recentering,
gravity correction and calibration. `tests/test_imu_motion_service.py` executes
the actual worker with threaded RTOS, sensor and power fakes, including startup,
read/no-data recovery, cancellation, repeated stop and failed cleanup ownership.
`test_imu_motion_ui.py` checks UI lifecycle with simulated service snapshots.
These host checks do not validate physical SPI timing or sensor accuracy.

## Companion Motion monitor

WebUI Settings → Sound & haptics → Motion / IMU uses the same service snapshots,
orientation and calibration. Start is explicit. The browser shows a relative
orientation model alongside angles, acceleration (g), gyro/bias (degrees/s),
sensor die temperature, sampling rate, errors and gaps. Temperature is not the
battery temperature. Recenter and Calibrate are serialized between status
requests; the native 160-sample calibration and movement rejection are unchanged.
The Highboy's physical Companion screen remains locked.

The host session owns a checked 4 KiB PSRAM supervisor task. The sensor service
retains its existing sampling task and no-sleep lease. A failed service start
never stops an already-running service. Close, disconnect or a ten-second
poll lease expiry requests shutdown; the supervisor remains active and retries
until `imu_motion_stop()` confirms resource release. Its latest copied snapshot
is synchronized independently of the browser, and stale-data/recovery/cleanup
states are displayed. A rejected or lost START is not automatically replayed.

See the [Motion wire contract](../host_link/system-commands.md#motion-monitor).
`tools/host_link/test_motion.py` exercises the production adapter with task/sensor
fakes, including failed startup, tickets, controls, lease expiry and retained
cleanup. Browser tests cover validation, explicit start, values/orientation,
calibration serialization, pending-start cancellation and disconnect. These are
host checks; physical orientation axes, sensor calibration and rendered visual
acceptance remain pending.
