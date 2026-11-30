# Tests of platform/scripts/flash/device_http.py (stdlib unittest) against a fake device: an HTTP server on a free
# local port that records every request, with a session login like a session product (POST /api/login, cookie, CSRF
# headers) and a raw socket server that refuses an upload before its body arrived (answer, then reset).  Also the OTA
# path of flash.py (login, switch=1 query, empty image) and the network download of coredump.py.
# Run: python3 platform/scripts/flash/test_device_http.py
"""Tests of device_http."""

import base64
import contextlib
import http.server
import io
import json
import os
import socket
import sys
import tempfile
import threading
import types
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import coredump  # noqa: E402
import device_http  # noqa: E402
import flash  # noqa: E402
from flash_lib import FlashError  # noqa: E402

SESSION = {"style": "session", "password_env": "TEST_PW", "headers": {"X-Requested-With": "fetch"}}
PASSWORD = "s3cret!pw"
COOKIE = "dev_session=abc123"


class FakeDevice(http.server.BaseHTTPRequestHandler):
    """Session device: /api/login sets the cookie for the right password; every other request needs the cookie, the
    X-Requested-With header and an Origin equal to the Host; the server's `log` lists (method, path, headers,
    body)."""

    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        """Keeps the test output clean."""

    def _reply(self, status, obj, extra=None):
        """Sends `obj` as JSON with `status` and the headers of `extra`."""
        data = json.dumps(obj).encode()
        self.send_response(status)
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def _handle(self, method):
        """Records the request and answers it as the session device."""
        length = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(length) if length else b""
        self.server.log.append((method, self.path, dict(self.headers), body))
        if self.path == "/api/login":
            if json.loads(body).get("password") != PASSWORD:
                return self._reply(401, {"error": "błędne hasło"})
            cookie = self.server.cookie
            return self._reply(200, {"ok": True}, {"Set-Cookie": cookie + "; Path=/; HttpOnly"} if cookie else None)
        csrf = (self.headers.get("X-Requested-With") == "fetch"
                and self.headers.get("Origin") == "http://" + self.headers.get("Host"))
        if self.headers.get("Cookie") != COOKIE or not csrf:
            return self._reply(401, {"error": "wymagane logowanie"})
        if self.path == "/api/coredump":
            return self._reply(200, {"dump": True})
        return self._reply(200, {"ok": True, "bytes": len(body)})

    def do_GET(self):
        """GET of the fake device."""
        self._handle("GET")

    def do_POST(self):
        """POST of the fake device."""
        self._handle("POST")


@contextlib.contextmanager
def fake_device(cookie=COOKIE):
    """Runs FakeDevice on a free local port; yields the server (its `log` and `server_port`)."""
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), FakeDevice)
    server.log = []
    server.cookie = cookie
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        yield server
    finally:
        server.shutdown()
        server.server_close()


@contextlib.contextmanager
def refusing_device(answer=True):
    """Raw server that reads only the request head, answers 401 (when `answer`) and closes with the body unread, so
    the client's send ends in a reset; yields the port."""
    srv = socket.socket()
    srv.bind(("127.0.0.1", 0))
    srv.listen(1)

    def serve():
        """Accepts one connection and refuses it."""
        conn, _addr = srv.accept()
        head = b""
        while b"\r\n\r\n" not in head:
            head += conn.recv(1024)
        if answer:
            body = b'{"error":"wymagane logowanie"}'
            conn.sendall(b"HTTP/1.1 401 Unauthorized\r\nContent-Type: application/json\r\nContent-Length: %d\r\n"
                         b"Connection: close\r\n\r\n%s" % (len(body), body))
        conn.close()

    thread = threading.Thread(target=serve, daemon=True)
    thread.start()
    try:
        yield srv.getsockname()[1]
    finally:
        thread.join(5)
        srv.close()


def _image(size):
    """A temporary file of `size` bytes; the caller removes it."""
    fd, path = tempfile.mkstemp(suffix=".bin")
    os.write(fd, b"\xe9" * size)
    os.close(fd)
    return path


def _session(port, cfg=None, password=PASSWORD):
    """A DeviceSession to the local port with the session settings (or `cfg`)."""
    return device_http.DeviceSession("127.0.0.1", port, password, 5, device_http.auth_config(
        types.SimpleNamespace(SCRIPT_AUTH=cfg if cfg is not None else SESSION)))


class AuthConfigTests(unittest.TestCase):
    """The login settings of project_config.py."""

    def test_default_is_basic(self):
        """A product without SCRIPT_AUTH gets Basic with the user admin."""
        cfg = device_http.auth_config(types.SimpleNamespace())
        self.assertEqual((cfg["style"], cfg["user"], cfg["password_env"]), ("basic", "admin", "ADMIN_PASSWORD"))

    def test_product_overrides(self):
        """SCRIPT_AUTH overrides the defaults it names and keeps the others."""
        cfg = device_http.auth_config(types.SimpleNamespace(SCRIPT_AUTH=SESSION))
        self.assertEqual((cfg["style"], cfg["password_env"], cfg["login_path"]), ("session", "TEST_PW", "/api/login"))

    def test_unknown_key_refused(self):
        """A misspelt key is refused, not ignored."""
        with self.assertRaises(FlashError):
            device_http.auth_config(types.SimpleNamespace(SCRIPT_AUTH={"loginpath": "/x"}))

    def test_unknown_style_refused(self):
        """Only basic and session are styles."""
        with self.assertRaises(FlashError):
            device_http.auth_config(types.SimpleNamespace(SCRIPT_AUTH={"style": "digest"}))

    def test_host_header(self):
        """Port 80 is left out of the Host value, any other is kept."""
        self.assertEqual(device_http.host_header("device.local", 80), "device.local")
        self.assertEqual(device_http.host_header("device.local", 8080), "device.local:8080")


class BasicTests(unittest.TestCase):
    """Basic style headers."""

    def test_basic_header(self):
        """The password goes as Basic admin:<password>, beside the CSRF headers (W-05)."""
        s = _session(80, {}, "pw")
        self.assertEqual(s.headers(), {"X-Requested-With": "fetch", "Host": "127.0.0.1", "Origin": "http://127.0.0.1",
                                       "Authorization": "Basic " + base64.b64encode(b"admin:pw").decode()})

    def test_basic_without_password(self):
        """Without a password only the CSRF headers are sent and login() sends nothing."""
        s = _session(1, {}, "")
        s.login()
        self.assertEqual(s.headers(), {"X-Requested-With": "fetch", "Host": "127.0.0.1:1",
                                       "Origin": "http://127.0.0.1:1"})

    def test_product_header_overrides(self):
        """A product header of the same name wins over the default CSRF value."""
        s = _session(80, {"headers": {"X-Requested-With": "XMLHttpRequest"}}, "")
        self.assertEqual(s.headers()["X-Requested-With"], "XMLHttpRequest")

    def test_basic_requests_carry_csrf(self):
        """A Basic GET and a Basic upload both send X-Requested-With, one Host and an equal Origin to the device."""
        with fake_device() as dev, tempfile.NamedTemporaryFile(suffix=".bin") as img:
            img.write(b"x" * 10)
            img.flush()
            s = _session(dev.server_port, {}, "pw")
            s.get("/api/coredump")
            s.post_stream("/api/ota", img.name, 4)
        own = "127.0.0.1:%d" % dev.server_port
        self.assertEqual(2, len(dev.log))
        for _m, _p, headers, _b in dev.log:
            self.assertEqual((headers["Host"], headers["Origin"], headers["X-Requested-With"]),
                             (own, "http://" + own, "fetch"))
            self.assertTrue(headers["Authorization"].startswith("Basic "))


class SessionTests(unittest.TestCase):
    """Session style against the fake device."""

    def test_login_get_logout(self):
        """Login posts the password as JSON with the CSRF headers; the GET carries the cookie; logout ends it."""
        with fake_device() as dev:
            s = _session(dev.server_port)
            s.login()
            self.assertEqual(s.get("/api/coredump"), (200, b'{"dump": true}'))
            s.logout()
        login, get, logout = dev.log
        self.assertEqual((login[0], login[1], json.loads(login[3])), ("POST", "/api/login", {"password": PASSWORD}))
        own = "127.0.0.1:%d" % dev.server_port
        for _m, _p, headers, _b in dev.log:
            self.assertEqual((headers["Host"], headers["Origin"], headers["X-Requested-With"]),
                             (own, "http://" + own, "fetch"))
        self.assertEqual((get[2]["Cookie"], logout[1], logout[2]["Cookie"]), (COOKIE, "/api/logout", COOKIE))
        self.assertEqual(s.cookie, "")

    def test_login_refused(self):
        """A wrong password ends in FlashError with the device's status and reason."""
        with fake_device() as dev:
            with self.assertRaises(FlashError) as ctx:
                _session(dev.server_port, password="wrong").login()
        self.assertEqual(str(ctx.exception),
                         'logowanie odrzucone (HTTP 401): {"error": "b\\u0142\\u0119dne has\\u0142o"}')

    def test_login_without_cookie(self):
        """A 200 without a session cookie is refused."""
        with fake_device(cookie="") as dev:
            with self.assertRaises(FlashError):
                _session(dev.server_port).login()

    def test_logout_without_device(self):
        """Logout to a device that does not answer is ignored (it may be restarting)."""
        s = _session(1)
        s.cookie = COOKIE
        s.logout()
        self.assertEqual(s.cookie, "")

    def test_upload_with_session(self):
        """The streamed upload carries the cookie and the CSRF headers; progress reaches the whole size."""
        path = _image(40000)
        seen = []
        try:
            with fake_device() as dev:
                s = _session(dev.server_port)
                s.login()
                status, body = s.post_stream("/api/ota?switch=1", path, 16384, lambda sent, size: seen.append(sent))
        finally:
            os.remove(path)
        self.assertEqual((status, json.loads(body)), (200, {"ok": True, "bytes": 40000}))
        self.assertEqual(seen, [16384, 32768, 40000])
        self.assertEqual(dev.log[1][2]["Cookie"], COOKIE)


class EarlyRefusalTests(unittest.TestCase):
    """A device that refuses before the body arrived and resets the connection."""

    def test_answer_after_reset(self):
        """The upload's send fails with a reset, and the device's 401 is still read and returned."""
        path = _image(8 << 20)
        try:
            with refusing_device() as port, contextlib.redirect_stderr(io.StringIO()) as err:
                status, body = _session(port, {}).post_stream("/api/ota", path, 16384)
        finally:
            os.remove(path)
        self.assertEqual((status, body), (401, '{"error":"wymagane logowanie"}'))
        self.assertIn("Połączenie zerwane po ", err.getvalue())

    def test_reset_without_answer(self):
        """No answer at all: FlashError naming the bytes sent."""
        path = _image(8 << 20)
        try:
            with refusing_device(answer=False) as port:
                with self.assertRaises(FlashError) as ctx:
                    _session(port, {}).post_stream("/api/ota", path, 16384)
        finally:
            os.remove(path)
        self.assertIn("urządzenie nie podało powodu", str(ctx.exception))


class ScriptTests(unittest.TestCase):
    """flash.py --ota and coredump.py --ota through the session login."""

    def test_flash_ota_switch(self):
        """flash.py --ota --firmware --switch logs in, posts to /api/ota?switch=1 and does not log out of the
        restarting device."""
        path = _image(20000)
        try:
            with fake_device() as dev, mock.patch.object(flash.device_http, "auth_config",
                                                         return_value=device_http.auth_config(
                                                             types.SimpleNamespace(SCRIPT_AUTH=SESSION))), \
                    contextlib.redirect_stdout(io.StringIO()) as out:
                code = flash.main(["--ota", "127.0.0.1", "--http-port", str(dev.server_port), "--firmware", path,
                                   "--password", PASSWORD, "--switch"])
        finally:
            os.remove(path)
        self.assertEqual(code, 0)
        self.assertEqual([(m, p) for m, p, _h, _b in dev.log], [("POST", "/api/login"), ("POST", "/api/ota?switch=1")])
        self.assertNotIn(PASSWORD, out.getvalue())

    def test_flash_ota_password_from_env(self):
        """Without --password the variable SCRIPT_AUTH names gives it."""
        cfg = device_http.auth_config(types.SimpleNamespace(SCRIPT_AUTH=SESSION))
        with mock.patch.dict(os.environ, {"TEST_PW": "from-env"}):
            args = flash._parse_args(["--ota", "h", "--firmware", "f"], cfg)
        self.assertEqual(args.password, "from-env")

    def test_flash_ota_empty_image(self):
        """An empty firmware file is refused before any connection (no division by its size)."""
        path = _image(0)
        try:
            with mock.patch.object(flash.device_http, "auth_config", return_value=device_http.auth_config(
                    types.SimpleNamespace())), contextlib.redirect_stdout(io.StringIO()) as out:
                code = flash.main(["--ota", "127.0.0.1", "--http-port", "1", "--firmware", path])
        finally:
            os.remove(path)
        self.assertEqual(code, 1)
        self.assertIn("pusty plik", out.getvalue())

    def test_coredump_ota_session(self):
        """coredump.py --ota logs in, downloads /api/coredump and logs out."""
        out = tempfile.NamedTemporaryFile(delete=False)
        out.close()
        try:
            with fake_device() as dev, contextlib.redirect_stdout(io.StringIO()):
                auth = device_http.auth_config(types.SimpleNamespace(SCRIPT_AUTH=SESSION))
                args = types.SimpleNamespace(ota="127.0.0.1", http_port=dev.server_port, password=PASSWORD,
                                             out=out.name, auth=auth)
                coredump.read_ota(args)
            with open(out.name, "rb") as f:
                self.assertEqual(f.read(), b'{"dump": true}')
        finally:
            os.remove(out.name)
        self.assertEqual([p for _m, p, _h, _b in dev.log], ["/api/login", "/api/coredump", "/api/logout"])


if __name__ == "__main__":
    unittest.main()
