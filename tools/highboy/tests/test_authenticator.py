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

"""Exercise production authenticator code with real SDK PSA and host SD fixtures."""
import argparse
import os
import json
import hashlib
import selectors
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/crypto"))
from host_psa import prepare_backend


def run(command, **kwargs):
    subprocess.run(command, check=True, timeout=300, **kwargs)


def upstream_sanitizer_flags(compiler):
    """LionKey casts its hash callbacks to generic signatures, which only Clang reports."""
    flag = "-fno-sanitize=function"
    probe = subprocess.run([*compiler, "-fsanitize=undefined", flag, "-x", "c", "-fsyntax-only", "-"],
                           input="int probe;\n", text=True, capture_output=True, timeout=60)
    return [flag] if probe.returncode == 0 else []


class ProductionDevice:
    """Only transport is simulated; CTAP, keys and vault run in production C."""

    def __init__(self, binary, work):
        from fido2.hid import CAPABILITY
        self.capabilities = CAPABILITY.CBOR
        self.binary, self.work = binary, work
        (work / "card").mkdir(parents=True)
        self.start(False)

    def start(self, existing):
        args = [str(self.binary), "fido"] + (["existing"] if existing else [])
        self.process = subprocess.Popen(args, cwd=self.work, stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, text=True, bufsize=1)
        self.selector = selectors.DefaultSelector()
        self.selector.register(self.process.stdout, selectors.EVENT_READ)

    def exchange(self, line):
        self.process.stdin.write(line + "\n")
        self.process.stdin.flush()
        if not self.selector.select(timeout=30):
            raise TimeoutError("production CTAP fixture stalled")
        result = self.process.stdout.readline().strip()
        if not result:
            raise AssertionError("production CTAP fixture exited")
        return result

    def call(self, command, data=b"", event=None, on_keepalive=None):
        from fido2.hid import CTAPHID
        assert command == CTAPHID.CBOR, command
        if event is not None and event.is_set():
            raise TimeoutError("cancelled before CTAP admission")
        result = self.exchange(data.hex())
        if result == "FAIL":
            raise OSError("production backend refused operation")
        return bytes.fromhex(result)

    def close(self):
        self.process.stdin.close()
        try:
            code = self.process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait()
            raise
        finally:
            self.selector.close()
            self.process.stdout.close()
        assert code == 0, code

    def restart(self):
        old_pid = self.process.pid
        self.close()
        self.start(True)
        assert self.process.pid != old_pid

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()


def fido_interoperability(binary, work):
    from fido2.ctap2 import Ctap2, ClientPin, PinProtocolV2
    from fido2.ctap import CtapError

    with ProductionDevice(binary, work) as device:
        exchange = device.exchange
        ctap = Ctap2(device)
        assert "FIDO_2_1" in ctap.info.versions and ctap.info.options["rk"]
        assert any(a["alg"] == -7 for a in ctap.info.algorithms)
        challenge = hashlib.sha256(b"registration fixture").digest()
        rp = {"id": "example.test", "name": "Example"}
        user = {"id": b"alice", "name": "Alice", "displayName": "Alice fixture"}
        result = ctap.make_credential(challenge, rp, user, [{"type": "public-key", "alg": -7}], options={"rk": True})
        credential = result.auth_data.credential_data
        assert credential is not None and result.fmt == "packed"
        credential.public_key.verify(bytes(result.auth_data) + challenge, result.att_stmt["sig"])
        assertion_hash = hashlib.sha256(b"assertion fixture").digest()
        assertion = ctap.get_assertion("example.test", assertion_hash,
                                     [{"type": "public-key", "id": credential.credential_id}])
        credential.public_key.verify(bytes(assertion.auth_data) + assertion_hash, assertion.signature)
        count = assertion.auth_data.counter
        assert exchange("reopen") == "OK"
        ctap = Ctap2(device)
        assertion = ctap.get_assertion("example.test", assertion_hash,
                                     [{"type": "public-key", "id": credential.credential_id}])
        credential.public_key.verify(bytes(assertion.auth_data) + assertion_hash, assertion.signature)
        assert assertion.auth_data.counter > count
        for action, expected in (("deny", CtapError.ERR.OPERATION_DENIED), ("cancel", CtapError.ERR.KEEPALIVE_CANCEL)):
            assert exchange(action) == "OK"
            try:
                ctap.get_assertion("example.test", assertion_hash,
                                  [{"type": "public-key", "id": credential.credential_id}])
            except CtapError as error:
                assert error.code == expected, error
            else:
                raise AssertionError("presence refusal accepted")
        assert exchange("allow") == "OK"
        pin = ClientPin(ctap, PinProtocolV2())
        pin.set_pin("81726354")
        assert exchange("reopen") == "OK"
        ctap = Ctap2(device)
        assert ctap.info.options["clientPin"]
        pin = ClientPin(ctap, PinProtocolV2())
        token = pin.get_pin_token("81726354", ClientPin.PERMISSION.GET_ASSERTION, "example.test")
        auth = pin.protocol.authenticate(token, assertion_hash)
        assertion = ctap.get_assertion("example.test", assertion_hash, pin_uv_param=auth, pin_uv_protocol=2)
        credential.public_key.verify(bytes(assertion.auth_data) + assertion_hash, assertion.signature)
        assert assertion.auth_data.is_user_verified()
        try:
            pin.get_pin_token("wrong PIN", ClientPin.PERMISSION.GET_ASSERTION, "example.test")
        except CtapError as error:
            assert error.code == CtapError.ERR.PIN_INVALID, error
        else:
            raise AssertionError("incorrect PIN accepted")
        for maintenance in ("backup-rekey", "restore-backup"):
            assert exchange(maintenance) == "OK"
            ctap = Ctap2(device)
            assert ctap.info.options["clientPin"]
            pin = ClientPin(ctap, PinProtocolV2())
            token = pin.get_pin_token("81726354", ClientPin.PERMISSION.GET_ASSERTION, "example.test")
            auth = pin.protocol.authenticate(token, assertion_hash)
            assertion = ctap.get_assertion("example.test", assertion_hash, pin_uv_param=auth, pin_uv_protocol=2)
            credential.public_key.verify(bytes(assertion.auth_data) + assertion_hash, assertion.signature)
            assert assertion.auth_data.is_user_verified()
        print("PASS: real FIDO2 credential/PIN verification after password change and encrypted backup restoration", flush=True)
        assert exchange("fail-write") == "OK"
        try:
            ctap.get_assertion("example.test", assertion_hash,
                              [{"type": "public-key", "id": credential.credential_id}])
        except OSError:
            pass
        else:
            raise AssertionError("failed counter persistence published an assertion")
        print("PASS: independent python-fido2 CTAP2 registration/signatures, resident credentials, SD restart, presence/cancel, PIN v2, UV and failed persistence", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--browser", type=Path, metavar="CHROME",
                        help="also test the local RP page in this Chromium executable")
    parser.add_argument("--artifacts", type=Path,
                        help="browser evidence directory (requires --browser)")
    args = parser.parse_args()
    if args.artifacts and not args.browser:
        parser.error("--artifacts requires --browser")
    package = ROOT / "firmware_p4/components/Service/authenticator"
    manifest = json.loads((package / "upstream.json").read_text())
    for name, digest in manifest["sha256"].items():
        expected = manifest.get("patches", {}).get(name, {}).get("sha256", digest)
        assert hashlib.sha256((package / "upstream" / name).read_bytes()).hexdigest() == expected, name
    idf = Path(os.environ.get("IDF_PATH", Path.home() / "esp/v6.1/esp-idf"))
    notice = (ROOT / "common/crypto/firmware_crypto.h").read_text().split("#ifndef", 1)[0]
    service = ROOT / "firmware_p4/components/Service"
    with tempfile.TemporaryDirectory(prefix="hb-auth-") as directory:
        work = Path(directory)
        source, headers, library = prepare_backend(idf, work)
        (headers / "esp_err.h").write_text(notice + "#pragma once\ntypedef int esp_err_t;\n" +
            "\n".join("#define " + key + " " + str(value) for value, key in enumerate((
                "ESP_OK", "ESP_FAIL", "ESP_ERR_NO_MEM", "ESP_ERR_INVALID_ARG", "ESP_ERR_INVALID_STATE",
                "ESP_ERR_INVALID_SIZE", "ESP_ERR_NOT_FOUND", "ESP_ERR_INVALID_VERSION"))) + "\n")
        (headers / "esp_log.h").write_text(notice + "#pragma once\n" +
            "\n".join("#define ESP_LOG" + level + "(tag,...) ((void)(tag))" for level in "EWID") + "\n")
        (headers / "esp_heap_caps.h").write_text(notice + "#pragma once\n#include <stddef.h>\n"
            "#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_8BIT 2\n"
            "void *heap_caps_calloc(size_t,size_t,unsigned);\nvoid *heap_caps_malloc(size_t,unsigned);\n")
        (headers / "vfs_sdcard.h").write_text(notice + "#pragma once\n#include <stdbool.h>\n"
            "bool vfs_sdcard_try_acquire(void);\nbool vfs_sdcard_is_mounted(void);\nvoid vfs_sdcard_release(void);\n")
        compiler = shlex.split(os.environ.get("CC", "cc"))
        base = [*compiler, "-std=c11", "-D_POSIX_C_SOURCE=200809L",
                "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                '-DAUTH_VAULT_DIRECTORY="card/authentication"']
        for include in (headers, source / "include", source / "drivers/builtin/include",
                        service / "authenticator/include", service / "storage_api/include"):
            base += ["-I", str(include)]
        upstream = service / "authenticator/upstream"
        base += ["-DLIONKEY_DEBUG_LEVEL=0", "-DLIONKEY_DEVELOPMENT_OVERRIDE=0",
                 "-DCBOR_PARSER_MAX_RECURSIONS=4", "-DCBOR_NO_FLOATING_POINT", "-DCBOR_STATIC_DEFINE"]
        for include in ("core", "crypto/hash", "crypto/sha256", "crypto/hmac", "crypto/hkdf", "lib/tinycbor/src"):
            base += ["-I", str(upstream / include)]
        base += ["-I", str(service / "authenticator/cbor_config")]
        (headers / "fixture_vault_io.h").write_text(notice + """#include <sys/stat.h>
int fixture_stat(const char *, struct stat *);
int fixture_rename(const char *, const char *);
int fixture_unlink(const char *);
int fixture_rmdir(const char *);
#define stat(path, info) fixture_stat(path, info)
#define rename(from, to) fixture_rename(from, to)
#define unlink(path) fixture_unlink(path)
#define rmdir(path) fixture_rmdir(path)
""")
        objects = []
        for name in ("auth_crypto", "auth_otp", "auth_vault", "auth_accounts", "auth_fido"):
            obj = work / (name + ".o")
            extra = ["-Dstorage_write_atomic=fixture_write_atomic", "-include", str(headers / "fixture_vault_io.h")] if name == "auth_vault" else []
            if name == "auth_crypto":
                extra += ["-Dpsa_mac_compute=fixture_mac_compute"]
            run([*base, *extra, "-c", str(service / "authenticator" / (name + ".c")), "-o", str(obj)])
            objects.append(str(obj))
        upstream_sources = sorted((upstream / "core").glob("*.c"))
        upstream_sources += [upstream / "crypto" / name / (name + ".c") for name in ("sha256", "hmac", "hkdf")]
        upstream_sources += [upstream / "lib/tinycbor/src" / name for name in (
            "cborencoder.c", "cborencoder_close_container_checked.c", "cborerrorstrings.c",
            "cborparser.c", "cborvalidation.c", "cborparser_dup_string.c")]
        upstream_flags = upstream_sanitizer_flags(compiler)
        for index, path in enumerate(upstream_sources):
            obj = work / ("upstream_" + str(index) + ".o")
            run([*base, "-Wno-unused-parameter", "-Wno-unused-variable", "-Wno-unused-but-set-variable", "-Wno-unused-function",
                 *upstream_flags, "-c", str(path), "-o", str(obj)])
            objects.append(str(obj))
        run([*base, str(Path(__file__).with_name("authenticator_core_test.c")),
             str(service / "storage_api/storage_atomic.c"), *objects, str(library), "-pthread",
             "-o", str(work / "test")])
        (work / "card").mkdir()
        run([str(work / "test")], cwd=work)
        from authenticator_otp_test import otp_interoperability
        otp_interoperability(work / "test", work)
        fido_interoperability(work / "test", work / "interop")
        from authenticator_webauthn_test import webauthn_interoperability
        webauthn_interoperability(ProductionDevice, work / "test", work / "webauthn",
                                 args.browser, args.artifacts)


if __name__ == "__main__":
    main()
