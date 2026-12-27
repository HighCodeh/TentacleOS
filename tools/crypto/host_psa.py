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

"""Build the pinned SDK PSA software backend for native functional tests."""
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]


def prepare_backend(idf, work, build=None):
    source = Path(idf) / "components/mbedtls/mbedtls/tf-psa-crypto"
    headers = Path(work) / "headers"
    (headers / "mbedtls").mkdir(parents=True, exist_ok=True)
    notice = (ROOT / "common/crypto/firmware_crypto.h").read_text().split("#ifndef", 1)[0]
    for name in ("bignum", "ecp"):
        (headers / "mbedtls" / (name + ".h")).write_text(
            notice + '#include "mbedtls/private/' + name + '.h"\n')
    build = Path(build) if build else Path(work) / "build"
    cmake = os.environ.get("CMAKE", "cmake")
    subprocess.run([cmake, "-S", str(source), "-B", str(build), "-DENABLE_TESTING=OFF",
                    "-DENABLE_PROGRAMS=OFF", "-DGEN_FILES=OFF", "-DCMAKE_POSITION_INDEPENDENT_CODE=ON",
                    "-DCMAKE_C_FLAGS=-I" + str(headers), "-DPython3_EXECUTABLE=" + sys.executable],
                   check=True, timeout=300)
    subprocess.run([cmake, "--build", str(build), "--parallel", "4"], check=True, timeout=300)
    return source, headers, build / "core/libtfpsacrypto.a"
