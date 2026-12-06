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

"""Legacy Battery entrypoint delegates to the unified Power screen."""
from pathlib import Path
import subprocess
import tempfile
root = Path(__file__).resolve().parents[3]
source = root / "firmware_p4/components/Applications/ui/screens/settings/battery_settings_ui.c"
notice = source.read_text().split("#include", 1)[0]
with tempfile.TemporaryDirectory() as directory:
    work = Path(directory)
    for name in ("battery_settings_ui.h", "power_ui.h"):
        (work / name).write_text(notice + "void ui_power_open(void); void ui_power_close(void);\n")
    (work / "test.c").write_text(notice + '#include <assert.h>\nstatic int opens, closes;\n'
        'void ui_power_open(void){++opens;} void ui_power_close(void){++closes;}\n'
        + '#include "' + str(source) + '"\n'
        + 'int main(void){ui_battery_settings_open();ui_battery_settings_close();'
          'assert(opens==1 && closes==1);}\n')
    subprocess.run(["cc", "-I"+str(work), str(work/"test.c"), "-o", str(work/"test")], check=True)
    subprocess.run([str(work/"test")], check=True)
print("PASS: legacy Battery route uses unified Power lifecycle")
