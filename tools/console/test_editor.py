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

"""Exercise actual command/hint/path callbacks with a temporary directory."""
import subprocess, tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
NOTICE=(ROOT/"firmware_p4/components/Service/console/console_editor.c").read_text().split("#include",1)[0]
fixture=r"""
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "console_editor.c"
static const char *cwd;
static bool (*interrupt_handler)(void);
bool cmd_rfid_native_interrupt(void) {return true;}
void highboy_linenoise_set_interrupt(bool (*callback)(void)) {interrupt_handler=callback;}
const char *console_editor_cwd(void) { return cwd; }
void linenoiseAddCompletion(linenoiseCompletions *out, const char *value) {
 out->cvec=realloc(out->cvec,(out->len+1)*sizeof(char*));assert(out->cvec);
 out->cvec[out->len++]=strdup(value);
}
void esp_console_get_completion(const char *line, linenoiseCompletions *out) {
 const char *names[]={"battery","wifi","cat","cd"};
 for(unsigned i=0;i<4;i++)if(!strncmp(names[i],line,strlen(line)))linenoiseAddCompletion(out,names[i]);
}
const char *esp_console_get_hint(const char *line,int *color,int *bold) {
 (void)color;(void)bold;return !strcmp(line,"battery")?" [regs|profiles]":NULL;
}
void linenoiseSetCompletionCallback(void (*fn)(const char *,linenoiseCompletions *)){assert(fn==complete);}
void linenoiseSetHintsCallback(char *(*fn)(const char *,int *,int *)){assert(fn==hint);}
static void check(const char *line,const char *expected) {
 linenoiseCompletions out={0};complete(line,&out);bool found=false;
 for(size_t i=0;i<out.len;i++){if(!strcmp(out.cvec[i],expected))found=true;free(out.cvec[i]);}
 free(out.cvec);assert(found);
}
int main(int argc,char **argv) {
 assert(argc==2);cwd=argv[1];console_editor_init();
 assert(interrupt_handler==cmd_rfid_native_interrupt && interrupt_handler());
 check("quartermaster sta","quartermaster start");check("quartermaster sta","quartermaster status");
 check("quartermaster upload start w","quartermaster upload start wigle");check("quartermaster node start b","quartermaster node start biscuit");
 check("quartermaster sdr air","quartermaster sdr aircraft");check("quartermaster quiet o","quartermaster quiet off");
 check("rfid sto","rfid stop");check("rfid jo","rfid job");check("rfid of","rfid off");
 check("auth p","auth password");check("auth passkey st","auth passkey start");check("auth b","auth backup");check("auth e","auth erase");
 check("rfid sc","rfid scan");check("rfid scan a","rfid scan ask");check("rfid scan p","rfid scan psk");
 check("rfid bro","rfid browse");check("rfid fo","rfid folder");
 check("rfid catalog l","rfid catalog labels");
 check("rfid name d","rfid name date");check("rfid name date-","rfid name date-first");
 check("rfid name w","rfid name words");check("rfid name words-","rfid name words-first");
 check("rfid na","rfid name");check("rfid read n","rfid read normal");check("rfid scan i","rfid scan indala");
 check("rfid sta","rfid status");check("rfid mod","rfid modtest");check("rfid be","rfid bench");
 check("rfid se","rfid selftest");check("rfid fie","rfid field");check("rfid sw","rfid sweep");
 check("rfid pre","rfid prepare");
 check("rfid sea","rfid search");
 check("rfid mk","rfid mkdir");check("rfid mov","rfid move");
 check("rfid favo","rfid favorites");check("rfid pi","rfid pin");check("rfid un","rfid unpin");
 check("rfid fav_u","rfid fav_up");check("rfid fav_d","rfid fav_down");
 check("rfid folder Box pi","rfid folder Box pin");check("rfid folder Box un","rfid folder Box unpin");
 check("rfid folder Box fav_d","rfid folder Box fav_down");
 check("rfid folder Box mov","rfid folder Box move");
 check("rfid raw_lo","rfid raw_locate");check("rfid folder Box raw_lo","rfid folder Box raw_locate");
 check("rfid raw_l","rfid raw_list");check("rfid raw_a","rfid raw_analyze");
 check("rfid raw_r","rfid raw_rename");check("rfid raw_d","rfid raw_delete");
 check("rfid folder Box raw_r","rfid folder Box raw_rename");
 check("rfid folder Box raw_d","rfid folder Box raw_delete");
 check("rfid folder Box raw_l","rfid folder Box raw_list");
 check("rfid folder Box raw_a","rfid folder Box raw_analyze");
 check("rfid file_","rfid file_info");check("rfid folder Box file_","rfid folder Box file_info");
 check("rfid loc","rfid locate");check("rfid loa","rfid load");
 check("rfid folder Box loc","rfid folder Box locate");
 check("rfid folder Box loa","rfid folder Box load");
 check("rfid folder \"Lab/Box A\" br","rfid folder \"Lab/Box A\" browse");
 check("rfid folder   Café   re","rfid folder   Café   rename");
 check("rfid folder Box e","rfid folder Box edit");
 check("rfid folder Box d","rfid folder Box delete");
 check("rfid folder Box s","rfid folder Box save");
 check("rfid lis","rfid listen");check("rfid det","rfid detect");check("rfid tu","rfid tune");
 check("rfid ti","rfid timer");check("rfid timer t","rfid timer ticks");check("rfid ad","rfid adjust");
 check("rfid si","rfid signal");check("rfid signal a","rfid signal ask");check("rfid signal p","rfid signal psk");
 check("rfid la","rfid layout");check("rfid co","rfid config");check("rfid config e","rfid config em4305");
 check("rfid in","rfid info");check("rfid re","rfid rename");check("rfid ed","rfid edit");
 check("wifi re","wifi region");check("wifi region B","wifi region BR");check("wifi region l","wifi region list");
 check("bat","battery");check("c5 spi","c5 spiclock");check("battery charge o","battery charge on");
 int color=0,bold=1;assert(!strcmp(hint("bat",&color,&bold),"tery")&&color==90&&bold==0);
 assert(!strcmp(hint("battery",&color,&bold)," [regs|profiles]"));
 assert(!strcmp(hint("rfid folder \"Box A\" loc",&color,&bold),"ate"));
 assert(!hint("rfid folder Lab lo",&color,&bold));
 const char *invalid[]={"rfid folder ","rfid folder Lab","rfid folder \"Lab A loc",
   "rfid folder Lab\" loc","rfid folder \"\" loc","rfid folder \"Lab\"loc",
   "rfid folder Lab write","rfid folder Lab pre","rfid folder Lab locate A",
   "rfid folder Lab\\ A loc","rfid folder Lab scan","rfid folder \"Lab\\\" A\" loc"};
 for(size_t i=0;i<sizeof(invalid)/sizeof(*invalid);i++){
   linenoiseCompletions bad={0};complete(invalid[i],&bad);
   assert(!bad.len&&!hint(invalid[i],&color,&bold));
 }
 char too_long[600];memset(too_long,'a',sizeof(too_long));
 memcpy(too_long,"rfid folder ",12);strcpy(too_long+580," loc");
 assert(!hint(too_long,&color,&bold));
 char filename[512];snprintf(filename,sizeof(filename),"%s/test.txt",cwd);
 FILE *f=fopen(filename,"w");assert(f);fclose(f);
 check("cat te","cat test.txt");check("ls te","ls test.txt");
 linenoiseCompletions out={0};complete("cd te",&out);assert(out.len==0);
 complete("cat \"te",&out);assert(out.len==0);
 char longline[600];memset(longline,'a',sizeof(longline));memcpy(longline,"cat /",5);longline[599]=0;
 complete(longline,&out);assert(out.len==0);
 unlink(filename);return 0;
}
"""
with tempfile.TemporaryDirectory(prefix='console-editor-') as tmp:
 p=Path(tmp);(p/'linenoise').mkdir()
 (p/'linenoise/linenoise.h').write_text(NOTICE+'#pragma once\n#include <stddef.h>\n#include <stdbool.h>\ntypedef struct {size_t len;char **cvec;} linenoiseCompletions;\nvoid linenoiseAddCompletion(linenoiseCompletions*,const char*);\nvoid linenoiseSetCompletionCallback(void(*)(const char*,linenoiseCompletions*));\nvoid linenoiseSetHintsCallback(char*(*)(const char*,int*,int*));\n')
 (p/'esp_console.h').write_text(NOTICE+'#include "linenoise/linenoise.h"\nvoid esp_console_get_completion(const char*,linenoiseCompletions*);\nconst char *esp_console_get_hint(const char*,int*,int*);\n')
 (p/'esp_log.h').write_text(NOTICE+'#define ESP_LOGD(tag,...) ((void)(tag))\n')
 (p/'test.c').write_text(NOTICE+fixture)
 source=ROOT/'firmware_p4/components/Service/console'
 subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I',str(p),'-I',str(source),'-I',str(source/'include'),str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test'),tmp],check=True)
print('PASS: command/subcommand hints, bounded path completion, directory filtering and unsupported quoting')
