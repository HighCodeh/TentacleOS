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

"""Exercise FFmpeg conversion and decode the result with the production C codec."""
import ctypes
import importlib.util
from pathlib import Path
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("converter", Path(__file__).with_name("convert.py"))
converter = importlib.util.module_from_spec(spec)
spec.loader.exec_module(converter)
with tempfile.TemporaryDirectory(prefix="wallpaper-converter-") as directory:
    base = Path(directory)
    library = base / "codec.dylib"
    service = ROOT / "firmware_p4/components/Service/wallpaper"
    subprocess.run(["cc", "-shared", "-fPIC", "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-I", str(service / "include"), str(service / "wallpaper_codec.c"),
                    "-o", str(library)], check=True)
    codec = ctypes.CDLL(str(library))
    decode = codec.wallpaper_codec_frame
    decode.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t]
    decode.restype = ctypes.c_bool
    for raw in (b"\x34\x12" * 76800, bytes(range(256)) * 600):
        encoded = converter.encode_frame(raw)
        output = ctypes.create_string_buffer(len(raw))
        assert decode(encoded, len(encoded), output, len(raw) // 2)
        assert output.raw == raw
    source = base / "Source with spaces.mp4"
    subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i",
                    "testsrc2=size=64x48:rate=12", "-t", "1", "-c:v", "libx264", str(source)], check=True)
    target = base / "wallpaper.hwp"
    result = converter.convert(source, target, 64, 48, 12, 1)
    blob = target.read_bytes()
    assert converter.HEADER.unpack(blob[:24]) == (b"HWP1", 64, 48, 12, 0, 12, 0, 0)
    raw = subprocess.check_output(["ffmpeg", "-v", "error", "-i", str(source), "-vf",
        "fps=12,scale=64:48:force_original_aspect_ratio=increase,crop=64:48,setsar=1",
        "-pix_fmt", "rgb565le", "-f", "rawvideo", "pipe:1"])
    offset = 24
    for index in range(result["frames"]):
        size = struct.unpack_from("<I", blob, offset)[0]
        encoded = blob[offset + 4:offset + 4 + size]
        decoded = ctypes.create_string_buffer(64 * 48 * 2)
        assert decode(encoded, len(encoded), decoded, 64 * 48)
        assert decoded.raw == raw[index * len(decoded):(index + 1) * len(decoded)]
        offset += 4 + size
    assert offset == len(blob)
    try:
        converter.convert(source, target)
        raise AssertionError("overwrite must be refused")
    except ValueError:
        assert target.read_bytes() == blob
    invalid = base / "broken.mp4"
    invalid.write_bytes(b"broken video")
    try:
        converter.convert(invalid, target, force=True)
        raise AssertionError("bad input must be refused")
    except ValueError:
        assert target.read_bytes() == blob
    assert not list(base.glob("*.tmp"))
print("PASS: raw/RLE C-codec roundtrip, 12 converted video frames exact RGB565, overwrite and failed-conversion preservation")
