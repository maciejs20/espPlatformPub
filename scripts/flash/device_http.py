#!/usr/bin/env python3
# HTTP access of the operator scripts (flash.py --ota, coredump.py --ota) to a device: the login the product names in
# SCRIPT_AUTH of its scripts/build/project_config.py (docs/contract.md, section 11), the streamed image upload and the
# plain GET.  Two login styles:
#   basic    every request carries "Authorization: Basic base64(<user>:<password>)" (the default; kept until the
#            products log in by session, W-05);
#   session  POST <login_path> {"<password_field>": <password>} once, the session cookie of the answer on every request
#            after it, POST <logout_path> at the end.
# In both styles every request carries "X-Requested-With: fetch", Host and an Origin equal to it (since 0.9.29, so a
# product may require the CSRF check on every state change, W-05), then the product's headers, which may override them.
# The password comes from --password or the environment variable SCRIPT_AUTH["password_env"]; it is never printed.
# Imported by flash.py and coredump.py; tested by test_device_http.py against a fake HTTP server.

import base64
import http.client
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from flash_lib import FlashError  # noqa: E402

# Login of a product whose project_config.py names none: Basic with the user "admin".
DEFAULT_AUTH = {"style": "basic", "user": "admin", "password_env": "ADMIN_PASSWORD",
                "login_path": "/api/login", "logout_path": "/api/logout", "password_field": "password", "headers": {}}
STYLES = ("basic", "session")
# How much of a refusal body an error message shows.
ERROR_BODY_MAX = 200


def auth_config(product=None):
    """Returns the login settings: DEFAULT_AUTH overlaid with SCRIPT_AUTH of `product` (a project_config module, or
    None to import the project's own).  Raises FlashError on an unknown style or a misspelt key."""
    if product is None:
        product = _project_config()
    given = getattr(product, "SCRIPT_AUTH", None) or {}
    unknown = sorted(set(given) - set(DEFAULT_AUTH))
    if unknown:
        raise FlashError("SCRIPT_AUTH w project_config.py: nieznane klucze %s" % ", ".join(unknown))
    cfg = {**DEFAULT_AUTH, **given}
    if cfg["style"] not in STYLES:
        raise FlashError("SCRIPT_AUTH w project_config.py: styl %r, znane: %s" % (cfg["style"], ", ".join(STYLES)))
    return cfg


def _project_config():
    """Imports the product's project_config module (through project_paths of the shared build scripts); None when
    the project has none."""
    build_dir = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build")
    if build_dir not in sys.path:
        sys.path.insert(0, build_dir)
    try:
        import project_paths  # noqa: F401  (puts the product's scripts/build on sys.path)
        import project_config
    except ImportError:
        return None
    return project_config


def host_header(host, port):
    """The Host value of a request to host:port, as http.client sends it (no port for 80)."""
    return host if port == 80 else "%s:%d" % (host, port)


def _cookies(resp):
    """Returns "name=value; ..." of every Set-Cookie header of `resp` (attributes dropped), "" without one."""
    pairs = [value.split(";", 1)[0].strip() for value in resp.headers.get_all("Set-Cookie") or []]
    return "; ".join(p for p in pairs if "=" in p and p.split("=", 1)[1] != "")


def _text(body):
    """The start of a reply body as text for an error message."""
    return body[:ERROR_BODY_MAX].decode("utf-8", "replace").strip()


class DeviceSession:
    """The login state of one device: login(), headers() for every request, logout().  Not thread-safe."""

    def __init__(self, host, port, password, timeout, cfg):
        """Keeps the address, password, timeout [s] and login settings (auth_config()); nothing is sent yet."""
        self.host = host
        self.port = port
        self.password = password
        self.timeout = timeout
        self.cfg = cfg
        self.cookie = ""

    @property
    def session_style(self):
        """True for the session login style."""
        return self.cfg["style"] == "session"

    def connection(self, timeout=None):
        """A new HTTP connection to the device."""
        return http.client.HTTPConnection(self.host, self.port, timeout=timeout or self.timeout)

    def headers(self):
        """The headers of every request: the CSRF ones (X-Requested-With, Host, Origin), the product headers, then the
        login (Basic with a password, or the session cookie once logged in)."""
        own = host_header(self.host, self.port)
        headers = {"X-Requested-With": "fetch", "Host": own, "Origin": "http://" + own, **self.cfg["headers"]}
        if not self.session_style:
            if self.password:
                pair = "%s:%s" % (self.cfg["user"], self.password)
                headers["Authorization"] = "Basic " + base64.b64encode(pair.encode()).decode()
        elif self.cookie:
            headers["Cookie"] = self.cookie
        return headers

    def login(self):
        """Session style with a password: POST login_path and keeps the session cookie; raises FlashError on a
        refusal or without a cookie.  Basic style or no password: nothing to do."""
        self.cookie = ""
        if not self.session_style or not self.password:
            return
        body = json.dumps({self.cfg["password_field"]: self.password}).encode()
        status, reply, resp = self._exchange("POST", self.cfg["login_path"], body)
        if status != 200:
            raise FlashError("logowanie odrzucone (HTTP %d): %s" % (status, _text(reply)))
        self.cookie = _cookies(resp)
        if not self.cookie:
            raise FlashError("logowanie bez ciasteczka sesji w odpowiedzi")

    def logout(self):
        """Ends the session on the device (session style with a cookie); best effort, a failure is ignored (the device
        may be restarting, which ends the session anyway)."""
        if not self.session_style or not self.cookie:
            return
        try:
            self._exchange("POST", self.cfg["logout_path"], b"")
        except FlashError:
            pass
        self.cookie = ""

    def get(self, path, timeout=None):
        """GET `path`; returns (status, body bytes).  Raises FlashError when the device does not answer."""
        status, body, _resp = self._exchange("GET", path, None, timeout)
        return status, body

    def _exchange(self, method, path, body, timeout=None):
        """One request with the login headers; returns (status, body, response).  Raises FlashError on a connection
        error."""
        conn = self.connection(timeout)
        headers = self.headers()
        if body is not None:
            headers.update({"Content-Type": "application/json", "Content-Length": str(len(body))})
        try:
            conn.request(method, path, body=body, headers=headers)
            resp = conn.getresponse()
            return resp.status, resp.read(), resp
        except (OSError, http.client.HTTPException) as e:
            raise FlashError("%s %s: brak odpowiedzi (%s)" % (method, path, e)) from None
        finally:
            conn.close()

    def post_stream(self, path, image, chunk, progress=None):
        """Streams the file `image` to `path` in `chunk` blocks (progress(sent, size) after each).  Returns (status,
        body text).  A send error is followed by a read of the device's answer: a device that refuses before the
        body arrived (login, size) answers and resets the connection, so its answer explains the reset.  Raises
        FlashError only when no answer can be read."""
        size = os.path.getsize(image)
        conn = self.connection()
        sent = 0
        send_error = None
        try:
            conn.putrequest("POST", path, skip_host=True, skip_accept_encoding=True)
            headers = {**self.headers(), "Content-Type": "application/octet-stream", "Content-Length": str(size)}
            for k, v in headers.items():
                conn.putheader(k, v)
            conn.endheaders()
            with open(image, "rb") as f:
                for block in iter(lambda: f.read(chunk), b""):
                    conn.send(block)
                    sent += len(block)
                    if progress is not None:
                        progress(sent, size)
        except OSError as e:
            send_error = e
        try:
            resp = conn.getresponse()
            body = resp.read().decode("utf-8", "replace").strip()
        except (OSError, http.client.HTTPException) as e:
            cause = send_error or e
            raise FlashError("połączenie zerwane po %d z %d B (%s), urządzenie nie podało powodu" %
                             (sent, size, cause)) from None
        finally:
            conn.close()
        if send_error is not None:
            print("Połączenie zerwane po %d z %d B (%s); odpowiedź urządzenia poniżej" % (sent, size, send_error),
                  file=sys.stderr)
        return resp.status, body
