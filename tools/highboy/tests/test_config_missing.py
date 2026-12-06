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

"""Missing optional configs must not be opened; real I/O errors stay visible."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[3]
source = (ROOT / "firmware_p4/components/Service/storage_api/tos_config.c").read_text()
start = source.index("static char *read_file_to_string(")
end = source.index("static esp_err_t write_string_to_file(", start)
code = source.split("#include")[0] + r'''
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
static int simulated_errno, opens, warnings;
static int inspect(const char *p,struct stat *s) {
 if(simulated_errno){errno=simulated_errno;return -1;}
 return stat(p,s);
}
static FILE *open_config(const char *p,const char *m) {++opens;return fopen(p,m);}
#define stat(p,s) inspect(p,s)
#define fopen(p,m) open_config(p,m)
#define ESP_LOGW(...) ((void)++warnings)
''' + source[start:end] + r'''
#undef stat
#undef fopen
int main(int argc,char **argv) {
 assert(argc==2);
 assert(read_file_to_string(argv[1])==NULL && !opens && !warnings);
 simulated_errno=EIO;
 assert(read_file_to_string(argv[1])==NULL && !opens && warnings==1);
 simulated_errno=EACCES;
 assert(read_file_to_string(argv[1])==NULL && !opens && warnings==2);
 simulated_errno=0;
 FILE *f=fopen(argv[1],"w");assert(f);fputs("{\"brightness\":42}",f);assert(fclose(f)==0);
 char *text=read_file_to_string(argv[1]);assert(text && !strcmp(text,"{\"brightness\":42}") && opens==1);
 free(text);remove(argv[1]);
 puts("PASS: missing config/tmp avoids open, I/O/permission warnings retained, existing config unchanged");
}
'''
with tempfile.TemporaryDirectory(prefix="config-reader-") as directory:
    work=Path(directory)
    (work/"test.c").write_text(code)
    subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-fsanitize=address,undefined",str(work/"test.c"),"-o",str(work/"test")],check=True)
    subprocess.run([str(work/"test"),str(work/"led.conf")],check=True)
