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

"""Prepare a silent image/GIF/video loop for High Boy without firmware changes."""
import argparse
import array
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

HEADER = struct.Struct("<4sHHHHIII")
MAX_PIXELS = 76800
MAX_BYTES = 128 * 1024 * 1024


def encode_frame(frame):
    pixels = array.array("H", frame)
    if sys.byteorder != "little":
        pixels.byteswap()
    encoded = bytearray(b"\x01")
    start = 0
    while start < len(pixels):
        end = start + 1
        while end < len(pixels) and pixels[end] == pixels[start] and end - start < 65535:
            end += 1
        encoded.extend(struct.pack("<HH", end - start, pixels[start]))
        start = end
        if len(encoded) >= len(frame) + 1:
            return b"\x00" + frame
    return bytes(encoded)


def convert(source, target, width=240, height=320, fps=12, seconds=15, fit="cover", force=False):
    source, target = Path(source), Path(target)
    if not source.is_file():
        raise ValueError("Input file not found")
    if target.exists() and not force:
        raise ValueError("Output already exists; choose a new name or use --force")
    if source.resolve() == target.resolve():
        raise ValueError("Input and output must be different files")
    if target.suffix.lower() != ".hwp":
        raise ValueError("Output must use the .hwp extension")
    if fit not in ("cover", "contain"):
        raise ValueError("Fit must be cover or contain")
    if not (1 <= width <= 320 and 1 <= height <= 320 and width * height <= MAX_PIXELS):
        raise ValueError("Use up to 240x320 or 320x240 pixels")
    if not 1 <= fps <= 24 or not 0 < seconds <= 60:
        raise ValueError("Use 1-24 fps and up to 60 seconds")
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        raise ValueError("Install FFmpeg first (macOS: brew install ffmpeg)")
    if fit == "cover":
        scale = f"scale={width}:{height}:force_original_aspect_ratio=increase,crop={width}:{height}"
    else:
        scale = f"scale={width}:{height}:force_original_aspect_ratio=decrease,pad={width}:{height}:(ow-iw)/2:(oh-ih)/2:black"
    still = source.suffix.lower() in (".png", ".jpg", ".jpeg", ".bmp", ".webp")
    command = [ffmpeg, "-nostdin", "-v", "error"]
    if still:
        command += ["-loop", "1"]
    command += ["-i", str(source), "-t", str(seconds), "-an", "-sn", "-vf", f"fps={fps},{scale},setsar=1"]
    if still:
        command += ["-frames:v", "1"]
    command += ["-pix_fmt", "rgb565le", "-f", "rawvideo", "pipe:1"]
    target.parent.mkdir(parents=True, exist_ok=True)
    frame_bytes = width * height * 2
    count = 0
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(dir=target.parent, prefix=target.name + ".", suffix=".tmp", delete=False) as output, tempfile.TemporaryFile() as errors:
            temporary = Path(output.name)
            output.write(HEADER.pack(b"HWP1", width, height, fps, 0, 0, 0, 0))
            process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=errors)
            try:
                while True:
                    frame = process.stdout.read(frame_bytes)
                    if not frame:
                        break
                    if len(frame) != frame_bytes:
                        raise ValueError("Incomplete decoded video frame")
                    encoded = encode_frame(frame)
                    output.write(struct.pack("<I", len(encoded)))
                    output.write(encoded)
                    count += 1
                    if count > 1440 or output.tell() > MAX_BYTES:
                        raise ValueError("Loop exceeds the device limit; reduce duration or frame rate")
                result = process.wait()
                if result != 0:
                    errors.seek(0)
                    raise ValueError(errors.read().decode(errors="replace")[-2000:])
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait()
                process.stdout.close()
            if count == 0:
                raise ValueError("No video frames could be decoded")
            output.seek(0)
            output.write(HEADER.pack(b"HWP1", width, height, fps, 0, count, 0, 0))
            output.flush()
            os.fsync(output.fileno())
        os.replace(temporary, target)
        temporary = None
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)
    return {"file": str(target), "frames": count, "fps": fps, "seconds": count / fps, "bytes": target.stat().st_size}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path, nargs="?")
    parser.add_argument("--size", default="240x320", help="240x320 portrait or 320x240 landscape")
    parser.add_argument("--fps", type=int, default=12)
    parser.add_argument("--seconds", type=float, default=15)
    parser.add_argument("--fit", choices=("cover", "contain"), default="cover")
    parser.add_argument("--force", action="store_true")
    args = parser.parse_args()
    try:
        width, height = map(int, args.size.lower().split("x"))
        result = convert(args.input, args.output or args.input.with_suffix(".hwp"), width, height,
                         args.fps, args.seconds, args.fit, args.force)
    except (ValueError, OSError) as error:
        parser.exit(1, f"Cannot prepare wallpaper: {error}\n")
    print(f"Ready: {result['file']} ({result['frames']} frames, {result['fps']} fps, {result['bytes'] / 1048576:.2f} MiB)")
    print("Copy this .hwp to /wallpapers on the microSD. Choose Display > Wallpaper > File.")


if __name__ == "__main__":
    main()
