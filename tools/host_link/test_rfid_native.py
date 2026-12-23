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

"""Actual LF Host Link and terminal adapters; worker is an explicit deterministic fake."""
import os
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
SERVICE=ROOT/'firmware_p4/components/Service'
NOTICE=(SERVICE/'host_link/host_link_rfid.c').read_text().split('#include',1)[0]
with tempfile.TemporaryDirectory(prefix='rfid-adapters-') as directory:
 tmp=Path(directory)
 errors=['ESP_OK','ESP_FAIL','ESP_ERR_INVALID_ARG','ESP_ERR_INVALID_STATE','ESP_ERR_NO_MEM','ESP_ERR_NOT_FOUND','ESP_ERR_INVALID_SIZE','ESP_ERR_NOT_SUPPORTED','ESP_ERR_INVALID_RESPONSE','ESP_ERR_NOT_ALLOWED','ESP_ERR_TIMEOUT']
 (tmp/'esp_err.h').write_text(NOTICE+'#pragma once\ntypedef int esp_err_t;\nconst char *esp_err_to_name(int);\n'+''.join(f'#define {n} {i}\n' for i,n in enumerate(errors)))
 for name,code in {
 'esp_attr.h':'#define EXT_RAM_BSS_ATTR\n',
 'esp_log.h':'#define ESP_LOGD(tag,...) ((void)(tag))\n#define ESP_LOGW(tag,...) ((void)(tag))\n#define ESP_LOGE(tag,...) ((void)(tag))\n',
 'esp_rom_crc.h':'#include <stdint.h>\nstatic inline uint16_t esp_rom_crc16_le(uint16_t c,const uint8_t *b,uint32_t n){(void)b;(void)n;return c;}\n',
 'highboy_nfc_compat.h':'typedef struct {int unused;} hb_nfc_card_data_t;\n',
 'led_control.h':'void led_signal_warning(void);\nvoid led_signal_error(void);\n',
 'host_link.h':'#include <stdbool.h>\nbool host_link_operations_are_idle(void);\n',
 }.items():(tmp/name).write_text(NOTICE+code)
 includes=[tmp,SERVICE/'host_link/include',SERVICE/'console/include',SERVICE/'rfid/include',SERVICE/'rfid',SERVICE/'spi_bridge/include',ROOT/'firmware_p4/components/Drivers/lf_rfid/include']
 command=[os.environ.get('CC','cc'),'-std=c11','-D_DEFAULT_SOURCE','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',*[ '-I'+str(p) for p in includes],str(SERVICE/'host_link/host_link_rfid.c'),str(SERVICE/'rfid/rfid_timing.c'),str(SERVICE/'rfid/rfid_text.c'),str(SERVICE/'console/commands/cmd_rfid_native.c'),str(ROOT/'tools/host_link/tests/test_rfid_native.c'),'-o',str(tmp/'test')]
 subprocess.run(command,check=True,timeout=60)
 result=subprocess.run([str(tmp/'test')],check=True,timeout=30,stdout=subprocess.PIPE,text=True)
 assert result.stdout.splitlines().count('OnlyAfterCleanup.rfid')==1
 assert 'BadPage' not in result.stdout and 'BadReport' not in result.stdout
 assert result.stdout.count("Invalid RFID file list.")==22
 assert result.stdout.count("No valid RFID report.")==14
 assert "File  Box/A.raw\nHeader  RAW v1\n" in result.stdout
 assert "Checking file information." in result.stdout
 assert 'Next: rfid search "AB" "Abc Test.raw" "My Lab"' in result.stdout
 assert "Searching RFID folders." in result.stdout and "No matching files." in result.stdout
 for message in ("Checking favorites.", "Favorite  pin  Box/A.raw", "Next: rfid favorites 2",
                 "File, favorite or page not found.", "Favorite already at the edge.",
                 "Favorites full (32) or file beyond the folder scan limit (4096).",
                 "Not enough memory for favorites.", "Check the favorites index and microSD card.",
                 "Change unconfirmed. Check rfid favorites before retrying."):
  assert message in result.stdout,message
 for message in ("Move  Box/A.raw -> A.raw", "File moved.", "Destination already exists.",
                 "Missing source or parent folder.", "Check the library and microSD card before retrying.",
                 "Folder change unconfirmed. Browse the library before retrying."):
  assert message in result.stdout,message
 assert "Too many entries to search." in result.stdout and "Not enough memory to search." in result.stdout
 assert "Not enough memory to inspect file." in result.stdout
 assert result.stdout.count("Check the favorites index.")>=4
 assert "File change unconfirmed. Check browse and favorites before retrying." in result.stdout
 for message in ("RAW rename  Lab/One.raw", "New filename  Two.RAW", "RAW delete  Lab/Two.RAW",
                 "RAW file renamed.", "RAW file deleted.", "RAW source file not found.",
                 "Check the favorites index.", "Check the RAW file and microSD card before retrying.",
                 "RAW change unconfirmed. Check raw_list and favorites before retrying."):
  assert message in result.stdout,message
 assert "Cannot inspect file. Check the filename and microSD card." in result.stdout
 for message in ("Malformed RAW file.", "Unsupported RAW version.", "RAW file empty or over 4 MiB.",
                 "RAW file not found. Check the folder and filename.",
                 "Not enough memory to analyze RAW file.", "Check the RAW filename, folder and microSD card.",
                 "More entries: repeat raw_list with the last name as cursor"):
  assert result.stdout.splitlines().count(message)==1,message
 assert "timer_duty_permille=456" not in result.stdout
 assert result.stdout.count("LF output high. Check GPIO2 and GPIO11 before retrying.")==5
 assert result.stdout.count("Report unconfirmed. Check /sdcard/rfid/test.txt before retrying.")==2
 assert result.stdout.count("Report name already in use  /sdcard/rfid/test.txt")==2
 assert result.stdout.count("Report saved  /sdcard/rfid/test.txt\nSignal totals")==2
 assert result.stdout.count("Check the LF frontend and the microSD report destination.")==4
 assert result.stdout.splitlines().count('LF field OFF')==1
 assert "rfid status shows ON, PAUSED, OFF or UNCONFIRMED. OFF requires both outputs low." in result.stdout
 assert "Retry rfid off if a manual stop is pending." in result.stdout
 assert 'Curaçao / 🇨🇼\nTemperature > 10 °C' in result.stdout
 assert 'LEDC model shows calculated Hz and duty percent to four decimals.' in result.stdout
 assert [s for s in result.stdout.splitlines() if s.startswith('LEDC model frequency_hz=')]==[
  'LEDC model frequency_hz=125000.0000 duty_percent=50.0000',
  'LEDC model frequency_hz=140105.0788 duty_percent=89.8438',
 ]
 previews=[s for s in result.stdout.splitlines() if s.startswith('LEDC preview ')]
 assert previews==[
  'LEDC preview target_hz=125000 duty_permille=500 divider_q8=640 high_ticks=128 estimated_hz=125000 estimated_duty_permille=500',
  'LEDC preview target_hz=140000 duty_permille=898 divider_q8=571 high_ticks=230 estimated_hz=140105 estimated_duty_permille=898',
 ]
 assert result.stdout.count("Tag unverified. Its contents may have changed.")==4
 assert result.stdout.count("Write outcome unknown. Tag unverified.")==3
 assert result.stdout.count("Write result pending release.")==1
 assert result.stdout.count("Write unsupported for this target.")==1
 assert result.stdout.count("Readback mismatch.")==1
 assert result.stdout.count("Write timed out.")==1
 assert result.stdout.count("Readback verified.")==1 and "FE11223344" not in result.stdout
 assert "try an ASCII filename" in result.stdout
 assert result.stdout.count("Check /sdcard/rfid and the microSD card.")==2
 assert "rfid locate ENTRY | folder RELATIVE_PATH locate ENTRY" in result.stdout
 assert "rfid [folder RELATIVE_PATH] raw_locate ENTRY" in result.stdout
 assert result.stdout.splitlines().count("Finding entry.")==2
 assert "Located entry on page 2, row 2\nPrevious page ends at Anchor.raw\nB.raw\n> [folder] Café\n" in result.stdout
 assert "Located entry on page 2, row 2\nPrevious page ends at Anchor.rfid\nB.rfid\n> [folder] Café\n" in result.stdout
 assert "RFID entry not found. Check the folder and exact name." in result.stdout
 assert "Not enough memory to list files." in result.stdout
 assert "rfid prepare (check or create /sdcard/rfid on microSD)" in result.stdout
 assert result.stdout.splitlines().count("Checking /sdcard/rfid.")==1
 assert result.stdout.splitlines().count("Library ready at /sdcard/rfid.")==1
 assert result.stdout.count("RFID name already in use. Choose another filename.")==2
 assert result.stdout.count("Check the microSD card and RFID directory.")==4
 assert result.stdout.count("RFID folder not found.")==1
 assert result.stdout.count('Inspect with rfid file_info "A.rfid"')==3
 assert result.stdout.count('Inspect with rfid file_info "new.rfid"')==4
 assert result.stdout.count('Inspect with rfid file_info "A.raw"')==3
 assert result.stdout.count('Inspect with rfid folder "Top/Box" file_info "Old file.rfid"')==1
 assert result.stdout.count("Unsupported RFID file version or protocol.")==3
 for message in ("Invalid RFID file. Check its header and data.",
                 "Invalid RFID file size. Expected 1 to 512 bytes.", "RFID file not found."):
  assert result.stdout.count(message)==2,message
 assert result.stdout.count("[folder] B")==1
 assert result.stdout.count("T5577 config read unsupported")==1
 assert result.stdout.count("No verified public EM4305 configuration")==1
 assert "Set the Highboy clock or use a different name style." in result.stdout
 assert "RFID filename suggestion unavailable." in result.stdout
 assert "RFID record details unavailable." in result.stdout
 assert result.stdout.count("File  /sdcard/rfid/Café/Office.rfid\n")==2
 assert "Rejected.rfid" not in result.stdout
 assert result.stdout.count("RFID busy. Wait for the active operation to finish.")==2
 assert result.stdout.count("Not enough memory to start RFID.")==1
 assert "Test1.rfid" in result.stdout
 assert "Ctrl+C at an empty prompt" in result.stdout
 assert "Stop requested. Use rfid job to confirm release." in result.stdout
 assert "RFID stop: fixture" in result.stdout
 assert "RFID stopping. Resources still held." in result.stdout
 assert "RFID cancelled. Resources released." in result.stdout
 assert result.stdout.count("Emulation active. Use rfid stop or Ctrl+C on an empty line.")==1
 assert result.stdout.count("Emulation finished. Resources released.")==1
 assert result.stdout.splitlines().count("Layout test")==1
 assert result.stdout.count("Over 4096 entries")==1
 assert "rfid job shows the first eligible sample and adjustment status after an adjustment." in result.stdout
 assert [s for s in result.stdout.splitlines() if s.startswith("adjustment_first_sample=")]==[
  "adjustment_first_sample=2 adjustment=pending",
  "adjustment_first_sample=2 adjustment=sampled",
  "adjustment_first_sample=2 adjustment=not_sampled",
 ]
 assert "samples=1 field=1 measured_hz=123390 data_edges=7 target_hz=123400 duty_permille=456 timer_hz=123457 timer_duty_permille=457" in result.stdout
 assert "mode=PSK auto=1 signal=0 confirming=1" in result.stdout
 assert result.stdout.count("last_mode=PSK ask_starts=1 psk_starts=1 signal_starts=3 candidate_starts=1")==2
 assert result.stdout.count("Read events 2-9  Signal detected > Signal ended > Signal detected > Signal ended > PSK started > Signal detected > Signal ended > Confirming\n")==1
 assert result.stdout.count("Read events 3-10  Signal ended > Signal detected > Signal ended > PSK started > Signal detected > Signal ended > Confirming > Confirmation ended\n")==1
 assert "Reader settling" in result.stdout
 assert result.stdout.count('reader="auto" timeout_ms=15000')==3
 assert result.stdout.count('reader="EM4100" timeout_ms=25000')==2
 assert result.stdout.count("Format summary: Variant  EM4100/64")==4
 assert result.stdout.count("Format summary: Variant  EM4100/64\nProtocol  EM4100\nFamily  EM-Micro\n")==4
 assert result.stdout.count("RFID description unavailable.")==1
 for name in ('ask','psk'):
  assert result.stdout.count(f'reader="{name}" timeout_ms=2000')==2
 print(result.stdout.splitlines()[-1])
