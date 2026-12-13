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

"""Exercise the shared production MP4 parser without UI or device drivers."""
from pathlib import Path
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "firmware_p4/components/Service/media_player"

def box(kind, data):
    return struct.pack(">I4s", len(data) + 8, kind) + data

with tempfile.TemporaryDirectory(prefix="highboy-mp4-meta-") as directory:
    temp = Path(directory)
    mvhd = bytearray(24)
    struct.pack_into(">II", mvhd, 12, 1000, 125000)
    entry = bytearray(36)
    struct.pack_into(">I4s", entry, 0, len(entry), b"avc1")
    struct.pack_into(">HH", entry, 24, 1920, 1080)
    video = box(b"trak", box(b"mdia",
        box(b"hdlr", bytes(8) + b"vide") +
        box(b"minf", box(b"stbl", box(b"stsd", bytes(4) + struct.pack(">I", 1) + entry)))))
    audio = box(b"trak", box(b"mdia", box(b"hdlr", bytes(8) + b"soun")))
    title = box(bytes([169]) + b"nam", box(b"data", struct.pack(">II", 1, 0) + b"Test title"))
    meta = box(b"udta", box(b"meta", bytes(4) + box(b"ilst", title)))
    movie = box(b"moov", box(b"mvhd", mvhd) + video + audio + meta)
    file = temp / "movie.mp4"
    with file.open("wb") as stream:
        stream.write(box(b"ftyp", b"isom" + bytes(4)))
        # Sparse media data proves metadata discovery does not require buffering the movie.
        span = 64 * 1024 * 1024
        stream.write(struct.pack(">I4s", span, b"mdat"))
        stream.seek(span - 8, 1)
        stream.write(movie)
    (temp / "bad.mp4").write_bytes(b"not an MP4 container")
    (temp / "empty.mp4").write_bytes(b"")
    prefix = box(b"ftyp", b"isom" + bytes(4))
    nested = box(b"free", b"")
    for _ in range(10):
        nested = box(b"moov", nested)
    overflow_duration = bytearray(32)
    overflow_duration[0] = 1
    struct.pack_into(">IQ", overflow_duration, 20, 1, 1 << 32)
    invalid = [
        prefix + box(b"moov", box(b"mvhd", overflow_duration)),
        prefix + box(b"moov", box(b"mvhd", bytes([1]) + bytes(23))),
        prefix + box(b"moov", box(b"mvhd", bytes([2]) + bytes(23))),

        prefix + struct.pack(">I4sQ", 1, b"moov", (1 << 64) - 1),
        prefix + struct.pack(">I4s", 1, b"moov"),
        prefix + struct.pack(">I4s", 1000, b"moov") + bytes(8),
        prefix + box(b"moov", box(b"mvhd", b"") + box(b"free", bytes(32))),
        prefix + box(b"moov", box(b"hdlr", b"") + box(b"free", bytes(32))),
        prefix + box(b"meta", bytes(3)),
        prefix + nested,
        prefix + box(b"free", b"") * 4096,
        prefix + box(b"moov", box(b"ilst", struct.pack(">I4s", 0xffffffff, b"name"))),
        prefix + b"x",
        prefix + box(b"moov", box(b"stsd", bytes(4) + struct.pack(">I", 1) +
            struct.pack(">I4s", 1000, b"avc1"))),
        prefix + box(b"moov", box(b"stsd", bytes(4) + struct.pack(">I", 1))),

    ]
    cover = box(b"covr", box(b"data", struct.pack(">II", 14, 0) + b"cover-bytes"))
    cover_path = temp / "cover.mp4"
    cover_path.write_bytes(prefix + box(b"moov", box(b"udta", box(b"meta", bytes(4) + box(b"ilst", cover)))))
    invalid_paths = []
    for index, data in enumerate(invalid):
        path = temp / f"malformed-{index}.mp4"
        path.write_bytes(data)
        invalid_paths.append(str(path))
    (temp / "test.c").write_text(r"""
#include "mp4_meta.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
int main(int argc, char **argv) {
  assert(argc > 4);
  mp4_meta_t result;
  assert(!mp4_meta_parse(NULL, &result));
  assert(!mp4_meta_parse(argv[1], NULL));
  assert(!mp4_meta_parse(argv[2], &result));
  assert(!mp4_meta_parse(argv[3], &result));
  assert(mp4_meta_parse(argv[1], &result));
  assert(result.duration_sec == 125);
  assert(result.width == 1920 && result.height == 1080);
  assert(result.vcodec == MP4_VCODEC_H264 && result.has_audio);
  assert(strcmp(result.title, "Test title") == 0);
  assert(strcmp(mp4_vcodec_name(result.vcodec), "H.264") == 0);
  assert(result.cover_fmt == MP4_COVER_NONE && result.cover_size == 0);
  assert(mp4_meta_read_cover(argv[1], &result, NULL) == NULL);
  assert(mp4_meta_parse(argv[4], &result));
  assert(result.cover_fmt == MP4_COVER_PNG && result.cover_size == 11 && result.cover_off > 0);
  FILE *cover = fopen(argv[4], "rb");assert(cover != NULL);
  assert(fseek(cover, result.cover_off, SEEK_SET) == 0);
  char image[11];assert(fread(image, 1, sizeof(image), cover) == sizeof(image));
  assert(memcmp(image,"cover-bytes",sizeof(image)) == 0);assert(fclose(cover) == 0);
  for (int index = 5; index < argc; index++) {
    memset(&result, 0xAA, sizeof(result));
    assert(!mp4_meta_parse(argv[index], &result));
    assert(result.duration_sec == 0 && result.title[0] == 0);
  }
  return 0;
}
""")
    executable = temp / "test"
    subprocess.run(["cc", "-std=c11", "-fsanitize=address,undefined",
        "-I", str(SOURCE / "include"), str(SOURCE / "mp4_meta.c"),
        str(temp / "test.c"), "-o", str(executable)], check=True)
    subprocess.run([str(executable), str(file), str(temp / "bad.mp4"),
                    str(temp / "empty.mp4"), str(cover_path), *invalid_paths], check=True, timeout=10)
print("Shared MP4 metadata parser: passed (ASan/UBSan, sparse 64 MiB movie).")
