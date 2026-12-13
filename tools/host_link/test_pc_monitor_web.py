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

"""Exercise the local collector with real HTTP requests and deterministic samples."""
import http.client
from http.server import HTTPServer
import threading
import unittest
import test_pc_monitor as telemetry
import sys
from unittest.mock import patch
with patch.dict(sys.modules, {"pc_monitor": telemetry.monitor}):
    import pc_monitor_web as web


class CollectorTests(unittest.TestCase):
    def setUp(self):
        self.calls = 0
        self.failure = False
        def sample():
            self.calls += 1
            if self.failure:
                raise OSError("Unavailable")
            return telemetry.sample()
        self.server = HTTPServer(("127.0.0.1", 0), web.make_handler("http://192.168.4.1", "secret", sample))
        self.worker = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.worker.start()

    def tearDown(self):
        self.server.shutdown()
        self.worker.join()
        self.server.server_close()

    def request(self, method="GET", path="/sample", **headers):
        conn = http.client.HTTPConnection("127.0.0.1", self.server.server_port, timeout=2)
        try:
            conn.request(method, path, headers=headers)
            response = conn.getresponse()
            return response.status, dict(response.getheaders()), response.read()
        finally:
            conn.close()

    def test_authenticated_binary_sample(self):
        status, headers, data = self.request(Origin="http://192.168.4.1", Authorization="Bearer secret")
        self.assertEqual(status, 200)
        self.assertEqual(data, telemetry.sample())
        self.assertEqual(headers["Access-Control-Allow-Origin"], "http://192.168.4.1")
        self.assertEqual(headers["Cache-Control"], "no-store")
        self.assertEqual(self.calls, 1)

    def test_denied_requests_do_not_sample(self):
        for headers in ({}, {"Origin":"http://evil.test", "Authorization":"Bearer secret"},
                        {"Origin":"http://192.168.4.1", "Authorization":"Bearer wrong"},
                        {"Origin":"http://192.168.4.1", "Authorization":"Bearer secret", "Host":"evil.test"}):
            self.assertIn(self.request(**headers)[0], (401, 403))
        self.assertEqual(self.request(path="/sample?token=secret", Origin="http://192.168.4.1", Authorization="Bearer secret")[0], 403)
        self.assertEqual(self.calls, 0)

    def test_preflight_and_failure(self):
        status, headers, _ = self.request("OPTIONS", Origin="http://192.168.4.1", **{"Access-Control-Request-Method":"GET", "Access-Control-Request-Headers":"authorization"})
        self.assertEqual(status, 204)
        self.assertEqual(headers["Access-Control-Allow-Private-Network"], "true")
        self.assertEqual(self.calls, 0)
        self.failure = True
        self.assertEqual(self.request(Origin="http://192.168.4.1", Authorization="Bearer secret")[0], 503)

    def test_origin_validation(self):
        self.assertEqual(web.validate_origin("http://192.168.4.1/"), "http://192.168.4.1")
        for origin in ("*", "file:///tmp/a", "http://a/b", "http://user@a", "http://a?x", "http://a:99999", "http://a\r\n"):
            with self.assertRaises(ValueError):
                web.validate_origin(origin)


if __name__ == "__main__":
    unittest.main()
