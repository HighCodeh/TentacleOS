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


"""Exercise SLIX credential selection using the production selector."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]

def main():
    source = (ROOT / "firmware_p4/components/Applications/nfc/nfc_protocol_service.c").read_text()
    start = source.index("static const uint8_t *selected_slix_password(")
    end = source.index("\nstatic hb_nfc_err_t select_slix(", start)
    helper = source[start:end]
    fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#define SLIX_PASSWORD_COUNT 5
#define NFC_PROTOCOL_OP_SLIX_WRITE 15
static bool s_is_scoped_read;
static struct {uint8_t slix_mask,slix_passwords[5][4];} s_read_credentials;
static const char NATIVE_OWNER;
static const void *s_owner;
static struct {int operation;} s_status;
static bool s_has_slix_password[5];
static uint8_t s_slix_password[5][4];
static struct {bool has_password[5];uint8_t passwords[5][4];} s_v_card;
typedef int slix_password_t;
"""
    assertions = r"""
int main(void) {
  static const char remote_owner;
  for(int i=0;i<5;i++) {
    s_has_slix_password[i]=true;
    s_slix_password[i][0]=0xaa;
    s_v_card.has_password[i]=true;
    s_v_card.passwords[i][0]=0x55;
  }
  s_owner=&NATIVE_OWNER;
  for(int i=0;i<5;i++)assert(selected_slix_password(i)[0]==0xaa);
  s_owner=&remote_owner;
  s_status.operation=6;
  for(int i=0;i<5;i++)assert(selected_slix_password(i)==NULL);
  s_status.operation=NFC_PROTOCOL_OP_SLIX_WRITE;
  for(int i=0;i<5;i++)assert(selected_slix_password(i)[0]==0x55);
  s_v_card.has_password[1]=false;
  assert(selected_slix_password(1)==NULL);
  assert(selected_slix_password(-1)==NULL);
  assert(selected_slix_password(5)==NULL);
  s_is_scoped_read=true;
  s_read_credentials.slix_mask=4;s_read_credentials.slix_passwords[2][0]=0x33;
  assert(selected_slix_password(2)[0]==0x33);
  assert(selected_slix_password(0)==NULL);
  s_is_scoped_read=false;
  s_owner=NULL;
  for(int i=0;i<5;i++)assert(selected_slix_password(i)==NULL);
  s_owner=&NATIVE_OWNER;
  s_has_slix_password[2]=false;
  assert(selected_slix_password(2)==NULL);
  assert(s_slix_password[0][0]==0xaa);
}
"""
    with tempfile.TemporaryDirectory(prefix="highboy-slix-credentials-") as folder:
        test = Path(folder) / "test.c"
        binary = Path(folder) / "test"
        test.write_text(fixture + helper + assertions)
        subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", str(test), "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
    print("SLIX credential isolation passed (native, remote read, loaded restore, unowned).")

if __name__ == "__main__":
    main()
