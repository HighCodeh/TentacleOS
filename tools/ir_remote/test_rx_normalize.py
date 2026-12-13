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

"""Exercise production RX idle-prefix removal without changing optical pulses."""
from pathlib import Path
import subprocess
import tempfile
import sys
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/nfc_api"))
from test_emu_tx import extract
source = (ROOT / "firmware_p4/components/Service/ir/ir.c").read_text()
function = extract(source, "static esp_err_t normalize_capture(")
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "driver/rmt_types.h"
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_SIZE 1
#define ESP_ERR_INVALID_RESPONSE 2
#define ESP_ERR_NOT_FOUND 3
#define IR_MAX_SYMBOLS 512
#define IR_SYMBOL_HALVES 2
FUNCTION
int main(void) {
 rmt_symbol_word_t data[512] = {{.duration0=100,.level0=1,.duration1=200,.level1=0},
                              {.duration0=300,.level0=1}};
 rmt_symbol_word_t original[512]; memcpy(original,data,sizeof(data)); size_t count=99;
 assert(normalize_capture(data,2,&count)==ESP_OK && count==2);
 assert(!memcmp(data,original,2*sizeof(*data)));
 data[0]=(rmt_symbol_word_t){.duration0=900,.level0=0,.duration1=100,.level1=1};
 data[1]=(rmt_symbol_word_t){.duration0=200,.level0=0,.duration1=300,.level1=1};
 assert(normalize_capture(data,2,&count)==ESP_OK && count==2);
 assert(!memcmp(data,original,2*sizeof(*data)));
 data[0]=(rmt_symbol_word_t){.duration0=500,.duration1=600};
 data[1]=(rmt_symbol_word_t){.duration0=700,.duration1=123,.level1=1};
 data[2]=(rmt_symbol_word_t){.duration0=456,.level0=0};
 assert(normalize_capture(data,3,&count)==ESP_OK && count==1);
 assert(data[0].duration0==123 && data[0].level0==1 && data[0].duration1==456 && data[0].level1==0);
 data[0]=(rmt_symbol_word_t){.duration0=10,.duration1=20};
 assert(normalize_capture(data,1,&count)==ESP_ERR_NOT_FOUND && count==0);
 data[0]=(rmt_symbol_word_t){0};
 assert(normalize_capture(data,1,&count)==ESP_ERR_INVALID_RESPONSE && count==0);
 data[0]=(rmt_symbol_word_t){.duration0=1,.level0=1};data[1]=data[0];
 assert(normalize_capture(data,2,&count)==ESP_ERR_INVALID_RESPONSE && count==0);
 assert(normalize_capture(data,0,&count)==ESP_ERR_INVALID_SIZE && count==0);
 assert(normalize_capture(data,513,&count)==ESP_ERR_INVALID_SIZE && count==0);
 for(size_t i=0;i<512;i++)data[i]=(rmt_symbol_word_t){.duration0=32767,.level0=0,.duration1=1,.level1=1};
 assert(normalize_capture(data,512,&count)==ESP_OK && count==512);
 assert(data[0].duration0==1 && data[0].level0==1 && data[0].duration1==32767 && data[0].level1==0);
 assert(data[511].duration0==1 && data[511].level0==1 && data[511].duration1==0);
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix="ir-normalize-") as directory:
 path=Path(directory)/"test.c"; binary=Path(directory)/"test"
 notice="\n".join("//"+line[1:] for line in Path(__file__).read_text().splitlines()[1:15])+"\n"
 path.write_text(notice+fixture.replace("FUNCTION",function))
 subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-fsanitize=address,undefined","-I",str(ROOT/"tools/ir_api/fixtures"),str(path),"-o",str(binary)],check=True)
 subprocess.run([str(binary)],check=True)
print("IR RX mark preservation, idle prefix, malformed captures and full buffer repacking passed")
