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

"""Local WebAuthn relying party with an explicit production-C CTAP adapter."""
import copy
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
from pathlib import Path
import secrets
import subprocess
import threading
from urllib.error import HTTPError
from urllib.request import Request, urlopen

from fido2.attestation import PackedAttestation
from fido2.client import Fido2Client, DefaultClientDataCollector, UserInteraction, ClientError
from fido2.ctap import CtapError
from fido2.ctap2 import Ctap2, ClientPin, PinProtocolV2
from fido2.server import Fido2Server
from fido2.utils import websafe_decode, websafe_encode
from fido2.webauthn import AuthenticationResponse

HERE = Path(__file__).resolve().parent
BODY_LIMIT = 16384
TEST_PIN = "81726354"


class FixtureInteraction(UserInteraction):
    def request_pin(self, permissions, rp_id):
        return TEST_PIN


def verify_attestation(attestation, client_hash):
    if attestation.fmt != "packed":
        raise ValueError("expected production packed attestation")
    PackedAttestation().verify(attestation.att_stmt, attestation.auth_data, client_hash)


class RelyingParty:
    def __init__(self, device, origin):
        self.device, self.origin = device, origin
        self.credentials, self.pending = [], {}
        self.counter = 0
        self.server = Fido2Server(
            {"id": "localhost", "name": "Highboy host test"}, attestation="direct",
            verify_origin=lambda value: value == origin, verify_attestation=verify_attestation)
        ClientPin(Ctap2(device), PinProtocolV2()).set_pin(TEST_PIN)
        self.new_client()

    def new_client(self):
        self.client = Fido2Client(self.device, DefaultClientDataCollector(self.origin),
                                  FixtureInteraction())

    def dispatch(self, path, data):
        if path == "/rp/register/begin":
            options, state = self.server.register_begin(
                {"id": b"highboy-test-user", "name": "test@localhost", "displayName": "Test account"},
                credentials=self.credentials, resident_key_requirement="required",
                user_verification="required")
            self.pending = {"register": state}
            return dict(options)
        if path == "/rp/register/complete":
            state = self.pending.pop("register")
            auth = self.server.register_complete(state, data)
            self.credentials = [auth.credential_data]
            self.counter = auth.counter
            return {"ok": True, "algorithm": auth.credential_data.public_key[3],
                    "userVerified": auth.is_user_verified(), "counter": self.counter}
        if path == "/rp/login/begin":
            if not self.credentials:
                raise ValueError("register first")
            options, state = self.server.authenticate_begin(
                None if data.get("discoverable") else self.credentials, user_verification="required")
            self.pending = {"login": state}
            return dict(options)
        if path == "/rp/login/complete":
            state = self.pending.pop("login")
            credential = self.server.authenticate_complete(state, self.credentials, data)
            response = AuthenticationResponse.from_dict(data)
            if response.response.user_handle != b"highboy-test-user":
                raise ValueError("wrong user handle")
            auth = response.response.authenticator_data
            if auth.counter <= self.counter:
                raise ValueError("signature counter did not advance")
            self.counter = auth.counter
            return {"ok": True, "userVerified": auth.is_user_verified(),
                    "counter": self.counter, "credentialId": websafe_encode(credential.credential_id)}
        if path == "/adapter/create":
            return dict(self.client.make_credential(data["publicKey"]))
        if path == "/adapter/get":
            return dict(self.client.get_assertion(data["publicKey"]).get_response(0))
        if path == "/adapter/restart":
            self.device.restart()
            self.new_client()
            return {"ok": True, "pinPersisted": Ctap2(self.device).info.options["clientPin"]}
        if path == "/adapter/presence":
            action = data.get("action")
            if action not in ("allow", "deny", "cancel"):
                raise ValueError("invalid presence fixture")
            assert self.device.exchange(action) == "OK"
            return {"ok": True}
        raise ValueError("unknown test endpoint")


class Harness:
    def __init__(self, device):
        self.nonce = secrets.token_hex(24)
        owner = self

        class Handler(BaseHTTPRequestHandler):
            def setup(self):
                super().setup()
                self.connection.settimeout(35)

            def log_message(self, *_):
                pass

            def reply(self, status, payload, content_type="application/json"):
                body = payload if isinstance(payload, bytes) else json.dumps(payload).encode()
                self.send_response(status)
                self.send_header("Content-Type", content_type)
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Cache-Control", "no-store")
                self.send_header("X-Content-Type-Options", "nosniff")
                self.send_header("Content-Security-Policy",
                                 "default-src 'none'; connect-src 'self'; "
                                 f"script-src 'nonce-{owner.nonce}'; style-src 'nonce-{owner.nonce}'; "
                                 "frame-ancestors 'none'; base-uri 'none'")
                self.end_headers()
                self.wfile.write(body)

            def do_GET(self):
                if self.headers.get("Host") != owner.host or self.path != "/":
                    self.reply(404, {"error": "not found"})
                    return
                page = (HERE / "authenticator_webauthn.html").read_text()
                self.reply(200, page.replace("TEST_NONCE", owner.nonce).encode(), "text/html; charset=utf-8")

            def do_POST(self):
                if (self.headers.get("Host") != owner.host or
                    self.headers.get("Origin") != owner.origin or
                    self.headers.get("X-Highboy-Test") != owner.nonce or
                    self.headers.get("Content-Type") != "application/json"):
                    self.reply(403, {"error": "local test session required"})
                    return
                try:
                    size = int(self.headers.get("Content-Length", "-1"))
                    if not 0 <= size <= BODY_LIMIT or self.headers.get("Transfer-Encoding"):
                        raise ValueError("bounded JSON body required")
                    data = json.loads(self.rfile.read(size))
                    if not isinstance(data, dict):
                        raise ValueError("JSON object required")
                    result = owner.rp.dispatch(self.path, data)
                except (ValueError, KeyError, TypeError, ClientError, CtapError, OSError) as error:
                    self.reply(400, {"error": type(error).__name__ + ": " + str(error)})
                else:
                    self.reply(200, result)

        self.http = HTTPServer(("127.0.0.1", 0), Handler)
        self.host = "localhost:" + str(self.http.server_port)
        self.origin = "http://" + self.host
        try:
            self.rp = RelyingParty(device, self.origin)
        except BaseException:
            self.http.server_close()
            raise
        self.thread = threading.Thread(target=self.http.serve_forever, daemon=True)
        self.thread.start()

    def close(self):
        self.http.shutdown()
        self.http.server_close()
        self.thread.join(timeout=10)
        assert not self.thread.is_alive()

    def post(self, path, data=None, expected=200, **headers):
        request = Request(self.origin + path, json.dumps(data or {}).encode(), headers={
            "Content-Type": "application/json", "Origin": self.origin,
            "X-Highboy-Test": self.nonce, **headers})
        try:
            response = urlopen(request, timeout=35)
        except HTTPError as error:
            response = error
        with response:
            payload = json.loads(response.read(BODY_LIMIT))
            assert response.status == expected, (path, response.status, payload)
            return payload


def exercise_http(harness):
    post = harness.post
    for headers in ({"Origin": "https://other.test"}, {"X-Highboy-Test": "wrong"},
                    {"Host": "other.test"}):
        post("/rp/register/begin", expected=403, **headers)
    options = post("/rp/register/begin")
    response = post("/adapter/create", options)
    result = post("/rp/register/complete", response)
    assert result["userVerified"] and result["algorithm"] == -7
    post("/rp/register/complete", response, expected=400)
    old_counter = result["counter"]
    for discoverable in (False, True):
        options = post("/rp/login/begin", {"discoverable": discoverable})
        response = post("/adapter/get", options)
        result = post("/rp/login/complete", response)
        assert result["userVerified"] and result["counter"] > old_counter
        old_counter = result["counter"]
        post("/rp/login/complete", response, expected=400)
    assert post("/adapter/restart")["pinPersisted"]
    options = post("/rp/login/begin", {"discoverable": True})
    response = post("/adapter/get", options)
    result = post("/rp/login/complete", response)
    assert result["counter"] > old_counter
    for field in ("challenge", "origin", "type", "signature", "rpIdHash", "userHandle"):
        options = post("/rp/login/begin")
        response = post("/adapter/get", options)
        damaged = copy.deepcopy(response)
        if field in ("challenge", "origin", "type"):
            client_data = json.loads(websafe_decode(damaged["response"]["clientDataJSON"]))
            client_data[field] = {"challenge": websafe_encode(b"unrelated challenge"),
                                  "origin": "https://other.test", "type": "webauthn.create"}[field]
            damaged["response"]["clientDataJSON"] = websafe_encode(json.dumps(client_data).encode())
        elif field == "userHandle":
            damaged["response"][field] = websafe_encode(b"another user")
        else:
            name = "authenticatorData" if field == "rpIdHash" else field
            value = bytearray(websafe_decode(damaged["response"][name]))
            value[0] ^= 1
            damaged["response"][name] = websafe_encode(value)
        post("/rp/login/complete", damaged, expected=400)
        post("/rp/login/complete", response, expected=400)
    # A signed assertion for a different challenge must not satisfy a new login.
    options = post("/rp/login/begin")
    response = post("/adapter/get", options)
    post("/rp/login/begin")
    post("/rp/login/complete", response, expected=400)
    for action in ("deny", "cancel"):
        post("/adapter/presence", {"action": action})
        options = post("/rp/login/begin")
        post("/adapter/get", options, expected=400)
    post("/adapter/presence", {"action": "allow"})
    options = post("/rp/login/begin")
    result = post("/rp/login/complete", post("/adapter/get", options))
    assert result["ok"] and result["userVerified"]
    print("PASS: local WebAuthn RP registration, packed attestation, PIN/UV, allow-list/discoverable login, process restart, persisted counters, consumed challenges, invalid responses, presence/cancel and HTTP isolation", flush=True)


def webauthn_interoperability(device_class, binary, work, browser, artifacts):
    with device_class(binary, work / "http") as device:
        harness = Harness(device)
        try:
            exercise_http(harness)
        finally:
            harness.close()
    if browser is not None:
        browser = browser.expanduser().resolve(strict=True)
        artifacts = (artifacts or work / "browser-evidence").resolve()
        artifacts.mkdir(parents=True, exist_ok=True)
        with device_class(binary, work / "browser") as device:
            harness = Harness(device)
            try:
                subprocess.run(["node", str(HERE / "authenticator_browser.mjs"), str(browser),
                                harness.origin + "/", str(artifacts)], check=True, timeout=120)
            finally:
                harness.close()
