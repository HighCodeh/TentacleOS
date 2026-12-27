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

"""Offline URI-to-code interoperability against Python Base32 and HMAC."""
import base64
import hashlib
import hmac
import itertools
import subprocess
from urllib.parse import quote, urlencode

DEMO_INVALID_URI = (
    "otpauth://totp/batman%3Auser?secret=FEIJAO&issuer=batman"
    "&algorithm=SHA1&digits=6&period=30"
)


def otp_interoperability(binary, work):
    cases = []
    secret = b"12345678901234567890"
    encoded = base64.b32encode(secret).decode().rstrip("=")
    prefix = "otpauth://totp/batman%3Auser?secret="
    base_uri = prefix + encoded

    def valid(uri=base_uri, raw=secret, *, label="batman:user", issuer="",
              algorithm="SHA1", digits=6, period=30, counter=0, kind=0, factor=1):
        digest = hmac.digest(raw, factor.to_bytes(8, "big"),
                             getattr(hashlib, algorithm.lower()))
        offset = digest[-1] & 15
        number = int.from_bytes(digest[offset:offset + 4], "big") & 0x7fffffff
        expected = "\t".join(map(str, (
            "OK", kind, ("SHA1", "SHA256", "SHA512").index(algorithm), digits,
            period, counter, label.encode().hex(), issuer.encode().hex(), raw.hex(),
            str(number % (10 ** digits)).zfill(digits))))
        cases.append((factor, uri, expected))

    def invalid(uri):
        cases.append((1, uri, "INVALID"))

    # Full URI import is exercised before calculating codes, including rollovers.
    for algorithm, digits, period in itertools.product(
            ("SHA1", "SHA256", "SHA512"), (6, 7, 8), (15, 30, 60, 120)):
        uri = base_uri + "&" + urlencode({"issuer": "batman", "algorithm": algorithm,
                                         "digits": digits, "period": period})
        for utc in (0, period - 1, period, period + 1, 2**31, 2**32, 20000000000):
            valid(uri, issuer="batman", algorithm=algorithm, digits=digits,
                  period=period, factor=utc // period)

    # Independent encoder covers every supported byte length and padding residue.
    for size in range(1, 65):
        raw = bytes((index * 37 + size) % 256 for index in range(size))
        padded = base64.b32encode(raw).decode()
        unpadded = padded.rstrip("=")
        for value in (padded, unpadded, unpadded.lower(), quote(padded, safe="")):
            valid(prefix + value, raw)
        if padded.endswith("="):
            alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567"
            tail = alphabet[alphabet.index(unpadded[-1]) | 1]
            invalid(prefix + unpadded[:-1] + tail)
            if padded.endswith("=="):
                invalid(prefix + padded[:-1])
            invalid(prefix + padded + "=")
    for size in range(1, 105):
        if size % 8 in (1, 3, 6):
            invalid(prefix + "A" * size)
    invalid(prefix + base64.b32encode(bytes(65)).decode())
    for value in ("FEIJAO", "", "========", "AA=A", "A0", "A1", "A8", "A9",
                  "AA!", "AA-", "AA%20", "%00AA", "%0AAA", "%FF", "%2541A"):
        invalid(prefix + value)
    try:
        base64.b32decode("FEIJAO==")
    except ValueError:
        pass
    else:
        raise AssertionError("reference decoder accepted malformed Base32")
    invalid(DEMO_INVALID_URI)
    valid(DEMO_INVALID_URI.replace("FEIJAO", encoded), issuer="batman")

    for label in ("batman:user", "mail+tag@example.test", "ação:usuário", "x" * 64,
                  "é" * 32, "service:/?&= user", "文字:アカウント"):
        issuer = "Équipe + Co"
        uri = "otpauth://totp/" + quote(label, safe="") + "?" + urlencode(
            {"secret": encoded, "issuer": issuer}, quote_via=quote)
        valid(uri, label=label, issuer=issuer)
    valid(base_uri + "&issuer=" + "é" * 32, issuer="é" * 32)
    # RFC 3986 percent escapes apply; raw plus is not form-decoded to a space.
    valid(base_uri + "&issuer=TOTP+Demo", issuer="TOTP+Demo")
    valid("otpauth://totp/batman:user?digits=06&period=030&secret=" + encoded)
    valid(base_uri + "&image=https%3A%2F%2Fexample.test%2Ficon.png")
    for algorithm in ("SHA1", "SHA256", "SHA512"):
        for counter in (0, 1, 2**32 - 1, 2**32, 2**64 - 1):
            uri = base_uri.replace("totp/", "hotp/") + "&" + urlencode(
                {"algorithm": algorithm, "counter": counter})
            valid(uri, algorithm=algorithm, kind=1, counter=counter, factor=counter)
    for field, value in {"secret": encoded, "issuer": "batman", "algorithm": "SHA1",
                         "digits": "6", "period": "30"}.items():
        uri = base_uri if field == "secret" else base_uri + f"&{field}={value}"
        invalid(uri + f"&{field}={value}")
    hotp = base_uri.replace("totp/", "hotp/")
    for tail in ("", "&counter=", "&counter=-1", "&counter=+1", "&counter=1.0",
                 "&counter=18446744073709551616", "&counter=0&counter=0",
                 "&counter=0&period=30"):
        invalid(hotp + tail)
    for field, values in {
        "digits": ("", "5", "9", "-6", "+6", "6.0", "6x", "18446744073709551616"),
        "period": ("", "0", "14", "121", "-30", "+30", "30.0", "4294967296"),
        "algorithm": ("", "MD5", "SHA-1", "sha1", "SHA256x"),
        "issuer": ("x" * 65, "é" * 33, "%00", "%7F", "%C0%AF", "%ED%A0%80"),
        "counter": ("0", "1"),
    }.items():
        for value in values:
            invalid(base_uri + f"&{field}={value}")
    for label in ("", "x" * 65, "é" * 33, "%", "%x0", "%00", "%0A", "%7F",
                  "%80", "%C0%AF", "%ED%A0%80", "%E2%82", "%F4%90%80%80"):
        invalid("otpauth://totp/" + label + "?secret=" + encoded)
    for tail in ("&", "&&issuer=x", "&issuer", "&=x", "&issuer=%", "&unknown=%00"):
        invalid(base_uri + tail)
    for uri in ("", "otpauth://totp/a", "otpauth://totp/a?issuer=x",
                "https://totp/a?secret=AA", "otpauth://other/a?secret=AA"):
        invalid(uri)
    maximum = base_uri + "&" + "x" * (1024 - len(base_uri) - 3) + "=a"
    assert len(maximum) == 1024
    valid(maximum)
    invalid(maximum + "a")

    result = subprocess.run([str(binary), "otp"], cwd=work,
                            input="".join(f"{factor}\t{uri}\n" for factor, uri, _ in cases),
                            text=True, capture_output=True, check=True, timeout=30)
    replies = result.stdout.splitlines()
    assert len(replies) == len(cases), (len(replies), len(cases), result.stderr)
    for (_, uri, expected), actual in zip(cases, replies):
        assert actual == expected, (uri, expected, actual)
    print(f"PASS: {len(cases)} production URI-to-OTP cases against Python Base32/HMAC; "
          "site parameters, rollovers, UTF-8, lengths, padding, duplicates and malformed inputs")
