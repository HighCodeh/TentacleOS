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

"""Validate the production V2.03 table and raw-GPIO access classification."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
DRIVER = ROOT / "firmware_p4/components/Drivers/gpio_header"
source = (DRIVER / "gpio_header.c").read_text()
notice = source.split("#include", 1)[0]

def function(signature):
    start = source.index(signature)
    end = source.index("{", start) + 1
    depth = 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end] + "\n"

table_start = source.index("static const gpio_hdr_info_t HEADER")
table_end = source.index("};", table_start) + 2
with tempfile.TemporaryDirectory(prefix="highboy-header-map-") as temporary:
    work = Path(temporary)
    (work / "esp_err.h").write_text(notice + "typedef int esp_err_t;\n")
    code = notice + '#include <assert.h>\n#include "gpio_header.h"\n#include "pin_def.h"\n'
    code += source[table_start:table_end] + "\n"
    code += function("static bool idx_ok(") + function("bool gpio_header_is_actionable(")
    code += r"""
int main(void) {
  const int gpio[] = {-1,19,31,30,38,37,24,-1,25,-1,-1,11,12,21,33,23,22,-1};
  assert(sizeof(gpio)/sizeof(gpio[0]) == GPIO_HEADER_COUNT);
  for (int index=0; index<GPIO_HEADER_COUNT; ++index) {
    assert(HEADER[index].pin == index+1);
    assert(HEADER[index].gpio == gpio[index]);
    assert(gpio_header_is_actionable(index) == (index == 12));
  }
  assert(!gpio_header_is_actionable(-1));
  assert(!gpio_header_is_actionable(GPIO_HEADER_COUNT));
  assert(HEADER[9].klass == GPIO_HDR_POWER);
  assert(HEADER[17].klass == GPIO_HDR_POWER);
  assert(HEADER[6].klass == GPIO_HDR_LOCKED);
  assert(HEADER[8].klass == GPIO_HDR_LOCKED);
  return 0;
}
"""
    (work / "test.c").write_text(code)
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(work),
                    "-I", str(DRIVER / "include"), "-I", str(ROOT / "firmware_p4/components/Drivers/pins/include"),
                    str(work / "test.c"), "-o", str(work / "test")], check=True)
    subprocess.run([str(work / "test")], check=True)
print("V2.03 header numbering and shared-pin exclusions passed")
