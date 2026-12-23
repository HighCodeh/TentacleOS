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

"""Actual RFID file parser/persistence against disposable files, with injected I/O failures."""
import os
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
SERVICE=ROOT/'firmware_p4/components/Service/rfid'
NOTICE=(SERVICE/'rfid_file.c').read_text().split('#include',1)[0]
with tempfile.TemporaryDirectory(prefix='rfid-files-') as directory:
 tmp=Path(directory)
 errors=['ESP_OK','ESP_FAIL','ESP_ERR_INVALID_ARG','ESP_ERR_INVALID_STATE','ESP_ERR_NO_MEM','ESP_ERR_NOT_FOUND','ESP_ERR_INVALID_SIZE','ESP_ERR_INVALID_RESPONSE','ESP_ERR_NOT_SUPPORTED','ESP_ERR_NOT_FINISHED','ESP_ERR_NOT_ALLOWED']
 (tmp/'esp_err.h').write_text(NOTICE+'#pragma once\ntypedef int esp_err_t;\nconst char *esp_err_to_name(int);\n'+''.join(f'#define {n} {i}\n' for i,n in enumerate(errors)))
 for name,code in {
 'esp_log.h':'#define ESP_LOGD(tag, ...) ((void)(tag))\nvoid test_log(const char *,const char *,...);\n#define ESP_LOGE(...) test_log(__VA_ARGS__)\n#define ESP_LOGW(...) test_log(__VA_ARGS__)\n#define ESP_LOGI(...) test_log(__VA_ARGS__)\n',
 'esp_heap_caps.h':'#include <stddef.h>\n#define MALLOC_CAP_SPIRAM 1U\n#define MALLOC_CAP_8BIT 2U\nvoid *heap_caps_malloc(size_t,unsigned);\n',
 'esp_rom_crc.h':'#include <stdint.h>\nuint16_t esp_rom_crc16_le(uint16_t,const uint8_t *,uint32_t);\n',
 'led_control.h':'void led_signal_warning(void);void led_signal_info(void);\nvoid led_signal_error(void);\n',
 'vfs_sdcard.h':'#include <stdbool.h>\nbool vfs_sdcard_try_acquire(void);\nbool vfs_sdcard_is_mounted(void);\nvoid vfs_sdcard_release(void);\n',
 'storage_mkdir.h':'int storage_mkdir_recursive(const char *);\n',
 }.items():(tmp/name).write_text(NOTICE+code)
 # Only the storage root is replaced. The file handler and path codec run together.
 host=SERVICE.parent/'host_link'
 (tmp/'host_link_files.c').write_text((host/'host_link_files.c').read_text().replace('"/sdcard"', 'RFID_FILE_VOLUME'))
 (tmp/'rfid_file.h').write_text((SERVICE/'include/rfid_file.h').read_text().replace('"/sdcard"','"."'))
 source=tmp/'test.c';source.write_text((ROOT/'tools/highboy/tests/rfid_file_test.c').read_text().replace('/* PRODUCTION */',(SERVICE/'rfid_file.c').read_text()))
 idf=Path(os.environ.get("HIGHBOY_P4_IDF_PATH") or os.environ.get("IDF_PATH")
          or Path.home()/"esp/v6.1/esp-idf")
 fatfs=idf/"components/fatfs/src"
 (tmp/'freertos').mkdir()
 for header in ("FreeRTOS.h", "semphr.h"):
  (tmp/'freertos'/header).write_text(NOTICE+"#pragma once\n")
 (tmp/'sdkconfig.h').write_text(NOTICE+"""#pragma once
#define CONFIG_FATFS_LFN_HEAP 1
#define CONFIG_FATFS_MAX_LFN 255
#define CONFIG_FATFS_VOLUME_COUNT 2
#define CONFIG_FATFS_CODEPAGE 437
#define CONFIG_FATFS_PER_FILE_CACHE 1
#define CONFIG_FATFS_FS_LOCK 0
#define CONFIG_FATFS_TIMEOUT_MS 1000
#define CONFIG_WL_SECTOR_SIZE 512
#define portTICK_PERIOD_MS 1
""")
 flags=[os.environ.get('CC','cc'),'-std=c11','-D_DEFAULT_SOURCE','-Wall','-Wextra','-Werror',
        '-fsanitize=address,undefined','-fno-sanitize-recover=all','-I',str(tmp),
        '-I',str(SERVICE/'include'),'-I',str(ROOT/'firmware_p4/components/Drivers/lf_rfid/include'),
        '-I',str(host/'include'),'-I',str(SERVICE.parent/'spi_bridge/include')]
 for encoding in ('UTF_8','ANSI_OEM'):
  work=tmp/encoding
  work.mkdir()
  extra=['-I',str(fatfs),str(fatfs/'ffunicode.c')] if encoding=='ANSI_OEM' else []
  subprocess.run([*flags,f'-DCONFIG_FATFS_API_ENCODING_{encoding}=1',str(source),str(SERVICE/'rfid_text.c'),
                  str(SERVICE/'rfid_favorites.c'),str(tmp/'host_link_files.c'),*extra,
                  '-o',str(work/'test')],check=True,timeout=60)
  subprocess.run([str(work/'test')],cwd=work,check=True,timeout=30)
