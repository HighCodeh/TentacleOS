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

"""Serve authenticated loopback PC telemetry to the embedded Highboy WebUI."""

import argparse
import hmac
from http.server import BaseHTTPRequestHandler, HTTPServer
import platform
import secrets
import threading
from urllib.parse import urlsplit

from pc_monitor import WIRE, local_address, pack_sample

DEFAULT_PORT = 8768
SOCKET_TIMEOUT = 5


def validate_origin(value):
    parsed = urlsplit(value)
    if (parsed.scheme not in ("http", "https") or not parsed.hostname or
            parsed.username or parsed.password or parsed.path not in ("", "/") or
            parsed.query or parsed.fragment or any(ord(c) < 33 for c in value)):
        raise ValueError("Use the exact Highboy origin, such as http://192.168.4.1")
    # Accessing port also rejects malformed or out-of-range ports.
    parsed.port
    return value.rstrip("/")


def make_handler(origin, token, sample):
    class Handler(BaseHTTPRequestHandler):
        def setup(self):
            super().setup()
            self.connection.settimeout(SOCKET_TIMEOUT)

        def log_message(self, *_args):
            pass

        def allowed(self):
            return (self.headers.get("Origin") == origin and
                    self.headers.get("Host") in
                    (f"127.0.0.1:{self.server.server_port}",
                     f"localhost:{self.server.server_port}"))

        def respond(self, status, data=b"", cors=False):
            self.send_response(status)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            if cors:
                self.send_header("Access-Control-Allow-Origin", origin)
                self.send_header("Vary", "Origin")
                self.send_header("Access-Control-Allow-Methods", "GET")
                self.send_header("Access-Control-Allow-Headers", "Authorization")
                self.send_header("Access-Control-Allow-Private-Network", "true")
            self.end_headers()
            if data:
                self.wfile.write(data)

        def do_OPTIONS(self):
            valid = (self.path == "/sample" and self.allowed() and
                     self.headers.get("Access-Control-Request-Method") == "GET" and
                     self.headers.get("Access-Control-Request-Headers", "").lower() == "authorization")
            self.respond(204 if valid else 403, cors=valid)

        def do_GET(self):
            if self.path != "/sample" or not self.allowed():
                self.respond(403)
                return
            auth = self.headers.get("Authorization", "")
            if not hmac.compare_digest(auth.encode(), ("Bearer " + token).encode()):
                self.respond(401, cors=True)
                return
            try:
                data = sample()
                if len(data) != WIRE.size:
                    raise ValueError("Invalid sample size")
            except Exception:
                self.respond(503, cors=True)
                return
            self.respond(200, data, cors=True)
    return Handler


def main():
    parser = argparse.ArgumentParser(description="Local telemetry for the embedded Highboy WebUI")
    parser.add_argument("--origin", required=True, help="Exact browser origin of Highboy")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT)
    parser.add_argument("--disk", default="/", help="Filesystem to measure")
    parser.add_argument("--interface", help="Local interface used for IP reporting")
    args = parser.parse_args()
    try:
        origin = validate_origin(args.origin)
        if not 1 <= args.port <= 65535:
            raise ValueError("Port must be 1–65535")
    except ValueError as error:
        parser.error(str(error))
    import psutil
    lock = threading.Lock()
    psutil.cpu_percent(interval=None)

    def sample():
        with lock:
            return pack_sample(psutil.cpu_percent(interval=None), psutil.virtual_memory(),
                               psutil.disk_usage(args.disk), platform.node(), args.disk,
                               local_address(args.interface, psutil), "")

    token = secrets.token_urlsafe(32)
    server = HTTPServer(("127.0.0.1", args.port), make_handler(origin, token, sample))
    print(f"Collector: http://127.0.0.1:{args.port}/sample", flush=True)
    print(f"Allowed Highboy origin: {origin}", flush=True)
    print(f"Session token: {token}", flush=True)
    print("Open PC Monitor in the Highboy WebUI on this computer. Ctrl-C stops sharing.", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
