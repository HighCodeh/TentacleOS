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

"""Exercise the production SD app scan with macOS metadata and bounded identities."""
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
source = (ROOT / "firmware_p4/components/Applications/ui/screens/apps/app_registry.c").read_text()
header = (ROOT / "firmware_p4/components/Applications/ui/screens/apps/include/app_registry.h").read_text()
start = source.index("int app_registry_scan(")
end = source.index("void app_registry_free(", start)
capacity = int(re.search(r"#define APP_REG_MAX\s+(\d+)", header).group(1))
code = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define APPS_DIR "/sdcard/apps"
typedef struct {char file[32]; char title[64];} app_reg_entry_t;
typedef struct {unsigned unused;} DIR;
struct dirent {char d_name[256];};
static DIR directory;
static struct dirent entry;
static char files[40][256];
static unsigned file_count, next_file, peeks, opens, closes;
static DIR *opendir(const char *path) {
 assert(strcmp(path, APPS_DIR)==0); next_file=0; opens++; return &directory;
}
static struct dirent *readdir(DIR *dir) {
 assert(dir==&directory); if(next_file==file_count)return NULL;
 strcpy(entry.d_name,files[next_file++]);return &entry;
}
static int closedir(DIR *dir) {assert(dir==&directory);closes++;return 0;}
static void peek_entry(app_reg_entry_t *app) {
 assert(app->file[0] && app->file[0]!='.');peeks++;
}
"""
code += "#define APP_REG_MAX " + str(capacity) + "\n" + source[start:end]
code += r"""
int main(void) {
 static const char *apps[]={"NRFScan","NRFCarrier","rfcheck","NRFImmunity","rfcheck2",
  "NRFView","rfdiag","SDRView","rfbound","Wardrive","irdiag","rfsoak","ThermalView","UHFView"};
 struct {app_reg_entry_t entries[APP_REG_MAX];uint32_t canary;} result={.canary=0x1234ABCD};
 for(unsigned i=0;i<sizeof(apps)/sizeof(apps[0]);i++) {
  snprintf(files[file_count++],sizeof(files[0]),"._%s.hb",apps[i]);
  snprintf(files[file_count++],sizeof(files[0]),"%s.hb",apps[i]);
 }
 assert(file_count>APP_REG_MAX);
 int count=app_registry_scan(result.entries,APP_REG_MAX);
 assert(count==14 && peeks==14 && result.canary==0x1234ABCD);
 for(int i=0;i<count;i++)assert(strcmp(result.entries[i].file,apps[i])==0);
 assert(strcmp(result.entries[count-1].file,"UHFView")==0);
 assert(opens==closes);
 peeks=0;count=app_registry_scan(result.entries,3);assert(count==3 && peeks==3);
 file_count=0;strcpy(files[file_count++],".hidden.hb");
 strcpy(files[file_count++],".hb");strcpy(files[file_count++],"README.txt");
 memset(files[file_count],'x',32);strcpy(files[file_count++]+32,".hb");
 memset(files[file_count],'y',31);strcpy(files[file_count++]+31,".hb");
 strcpy(files[file_count++],"UHFView.hb");peeks=0;
 memset(result.entries,0xA5,sizeof(result.entries));
 count=app_registry_scan(result.entries,APP_REG_MAX);
 assert(count==2 && peeks==2 && strlen(result.entries[0].file)==31);
 assert(strcmp(result.entries[1].file,"UHFView")==0 && result.canary==0x1234ABCD);
 unsigned before=opens;
 assert(app_registry_scan(NULL,APP_REG_MAX)==0);
 assert(app_registry_scan(result.entries,0)==0);
 assert(app_registry_scan(result.entries,-1)==0);
 assert(opens==before && opens==closes);
 puts("PASS: real SD app list survives interleaved AppleDouble metadata; all 14 apps, UHFView included, remain visible; basename/output bounds checked");
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix="app-registry-") as temporary:
    directory = Path(temporary)
    src, binary = directory / "test.c", directory / "test"
    src.write_text(code)
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=undefined,bounds", str(src), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=30)
