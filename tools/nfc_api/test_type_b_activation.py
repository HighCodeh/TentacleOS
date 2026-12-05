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

"""Compile production Type B activation against independent synthetic wire vectors."""
from pathlib import Path
import os
import re
import shlex
import subprocess
import sys
import tempfile
from test_emu_tx import extract
from test_readers import defines

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "firmware_p4/components/Applications/nfc/protocols/iso14443b/iso14443b.c"
TYPES = ROOT / "firmware_p4/components/Drivers/st25r3916/include/highboy_nfc_types.h"


def main():
    source = (Path(sys.argv[1]) if len(sys.argv) > 1 else SOURCE).read_text()
    names = (
        "static bool iso14443b_parse_atqb(",
        "static uint16_t iso14443b_crc16(",
        "static bool iso14443b_check_crc(",
        "static int iso14443b_strip_crc(",
        "static size_t iso_dep_fsc_from_fsci(",
        "static size_t iso14443b_fsc_from_atqb(",
        "static uint8_t iso14443b_fwi_from_atqb(",
        "hb_nfc_err_t iso14443b_reqb(",
        "hb_nfc_err_t iso14443b_attrib(",
        "static bool pupi_equal(",
        "int iso14443b_anticoll(",
        "static int iso_dep_fwt_ms(",
        "static bool iso_dep_is_i_block(",
        "static bool iso_dep_is_r_block(",
        "static bool iso_dep_is_s_block(",
        "static bool iso_dep_is_wtx(",
        "static int iso14443b_tcl_request_retransmit(",
        "int iso14443b_tcl_transceive(",
    )
    # Ignore declarations so the test always compiles the complete production definitions.
    source = re.sub(r"^static [^;{]+;\n", "", source, flags=re.M)
    code = "\n".join(extract(source, name) for name in names)
    types = TYPES.read_text()
    layout = re.search(r"typedef struct \{\s*uint8_t pupi\[4\];.*?} highboy_nfc_iso14443b_t;", types, re.S)
    assert layout
    fixture = Path(__file__).with_suffix(".c").read_text()
    fixture = fixture.replace("/* TYPES */", layout.group() + "\ntypedef highboy_nfc_iso14443b_t nfc_iso14443b_data_t;")
    fixture = fixture.replace("/* CONSTANTS */", defines(source)).replace("/* PRODUCTION */", code)
    with tempfile.TemporaryDirectory(prefix="nfc-type-b-") as temporary:
        directory = Path(temporary)
        (directory / "test.c").write_text(fixture)
        subprocess.run([
            *shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            str(directory / "test.c"), "-o", str(directory / "test"),
        ], check=True, timeout=60)
        subprocess.run([str(directory / "test")], check=True, timeout=30)


if __name__ == "__main__":
    main()
