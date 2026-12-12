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

# P4 system metrics sensor

`Drivers/sys_metrics` owns the P4 die-temperature sensor. Native diagnostics and
HostLink use the same lazily installed handle without UI/LVGL dependencies.
Atomic admission prevents concurrent installation/reading. Busy or failed reads
leave the output untouched. Installation/enable failure stays unavailable until
reboot; read failures can be retried. This is chip temperature, never battery
cell temperature or an input to charging policy.

Moved from `Applications/ui/screens/home`; Drivers explicitly registers source,
include path and `esp_driver_tsens` dependency. Reconfigure P4 after the move.
HostLink exposes opt-in diagnostics v2; see [system commands](../host_link/system-commands.md).
Wire tests do not establish physical sensor acceptance.

Host validation: `tools/highboy/tests/test_sys_metrics.py` compiles the production
module with ASan/UBSan and injected sensor functions. It checks null/busy reads,
reentrant installation/read rejection, one-time initialization, retry after read
failure, sticky install failure and cleanup after enable failure. This verifies
software admission and failure behavior, not sensor accuracy on hardware.
