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

# Shared RF frontend

The High Boy V2 LF 125 kHz and NFC 13.56 MHz stages are electrically interlocked.
The V2.03 schematic shows separate LF and NFC coil connections; shared control
signals still require exclusive frontend ownership.
`firmware_p4/components/Drivers/rf_frontend` arbitrates the active mode.

`rf_frontend_claim()` rejects idle/out-of-range modes and returns
`ESP_ERR_INVALID_STATE` if the other stage owns the antenna. Reclaiming the same
mode is idempotent. `rf_frontend_release()` only releases the matching mode;
`rf_frontend_get_mode()` returns a coherent snapshot.

A statically initialized `portMUX_TYPE` protects the mode. No lazy mutex creation,
allocation or waiting is required. Critical sections contain only mode reads and
updates; logs and hardware operations run outside them. Callers release ownership
only after their stage has been disabled. An uncertain NFC shutdown retains the
reservation until a successful OFF transfer.

## Native LF RFID

`Drivers/lf_rfid` owns GPIO2 carrier generation, GPIO11 load modulation,
GPIO15 carrier feedback and GPIO16 RMT acquisition or DA edge counting. `Service/rfid` owns the
26-protocol catalog, codecs, microSD files and asynchronous worker. Native UI,
UART and Companion share that service. The obsolete YS-RFID2 UART module and
application wrappers are removed. See [native RFID](../rfid/README.md) for the
complete architecture, hardware evidence, navigation and acceptance limits.

The LF PCNT unit remains disabled at boot/idle and is enabled only during a
measurement. Passive detection claims the frontend with both outputs low.
Active tuning retains both the LF claim and reservation while
[pausing the LEDC output](../lf_rfid/README.md) between settings. A paused
output still excludes other clients, including another LF task. Checked shutdown retains frontend ownership after
a hardware failure. The RFID worker retries cleanup before releasing the
reservation and no-sleep lease. `test_rf_ownership.py` checks shared LF/HF arbitration and NFC
failure retention; `test_lf_counter.py`, `test_rfid_rmt.py` and
`test_rfid_service.py` exercise native LF lifecycle with explicit SDK fakes.

After the charger accepts the power-off command,
`rf_frontend_begin_lf_shutdown()` closes new LF claims and reservations
under the arbitration lock until reboot. Repeated calls are safe. The
existing owner retains access to release the field and reservation.
`rf_frontend_is_lf_shutting_down()` reads the permanent flag under that
lock. The LF driver uses it before activation and between diagnostic
waits, including when a task already owns a paused output or an open RMT
channel. A false result is not a new reservation. A true result still
permits cleanup. NFC follows the shared exclusion rules. `test_lf_shutdown` in the
[ownership test](../../tools/highboy/tests/rf_ownership_test.c) checks
this sequence with a request from another thread. The
[RFID service](../rfid/README.md#architecture-and-ownership) handles
cancellation and retains failed cleanup. A separate nonblocking
[driver guard](../lf_rfid/README.md) covers a manual control that is
already executing without a persistent reservation when shutdown begins.

## Exclusive companion reservations

`rf_frontend_reserve(mode)` atomically reserves an idle antenna for the calling
task. It refuses an active field, including one in the same mode. Until
`rf_frontend_unreserve(mode)` succeeds, claims and access from another task or
mode fail. Native claims remain idempotent within their existing unreserved mode.
The reservation survives a driver's successful field-off; unreserve is a separate
step and requires the active mode to be idle. Failed OFF therefore retains both
the stage claim and its external reservation.

`rf_frontend_owns_reservation(mode)` checks the calling task and the reserved
mode under the same lock. An unreserved claim cannot authorize a pause or
resume. The LF tuning worker also checks that the LF claim is still active.

`rf_frontend_can_access(mode)` is checked by LF public hardware operations and
NFC field lifecycle/SPI transfers. NFC initialization temporarily reserves the
antenna unless its caller already owns a reservation, avoiding a competing lazy
initialization. The companion uses the reservation across initialization, probe
and shutdown, and holds a no-sleep reference until cleanup succeeds. See the
[NFC/RFID commands](../host_link/rf-commands.md) for recovery and validation.

The [ABI 1.10 NFC/RFID reads](../app_sdk/README.md#native-nfcrfid-api-abi-110)
execute on the same persistent worker as companion capture. Reservations and
retained failed-OFF cleanup belong to that firmware task, so app exit does not
orphan antenna ownership. A forced app kill must quiesce the local-call gate
before deleting the caller; the worker's fixed request buffers outlive apps.
