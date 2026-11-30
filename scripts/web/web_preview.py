#!/usr/bin/env python3
# Preview server of a product's web page.
#
# Serves the page files of the product (project_config.WEB_DIRS) and answers /api/* and /health/* from JSON fixtures in
# <project_config.PREVIEW_FIXTURES_DIR>/<scenario>/, so the page can be looked at and photographed on a PC without a
# device.  A scenario directory holds only the files that differ from the "ok" scenario; a missing file is taken from
# "ok".  This file answers the routes of the shared code; the product's routes and fixture tables come from
# project_config.preview_product() (docs/contract.md, "Product data of the scripts").  POST, PUT and DELETE answer the
# way the real API does and change nothing.  Every request (method, path, status) is appended to the request log, which
# the page checks of web_shots.py read.
#
# Login (Z-915, docs/contract.md 4.1): the session login of the firmware.  The admin password is MOCK_PASSWORD when
# the scenario status has auth.enabled, none otherwise (setup state).  The auth routes (/api/auth, /api/setup,
# /api/login, /api/logout, /api/password) keep their state per server instance: the password, live session tokens
# (cookie panelSession) and the lockout per client address (5 failures -> 429 for 300 s, web_session).  Every state
# change passes the CSRF check (X-Requested-With: fetch, Origin when present equal to http://<Host>), then the setup
# gate, then POST_OPEN or a live session.  Before setup every /api/ GET except /api/auth answers 401.
#
# Board features (Z-796): --off <feature> (repeatable) serves the page like an image without that feature: the page
# scripts of web_files.FEATURE_FILES of an off feature answer 404 and index.html loses them from its script list
# (web_files.script_list(), the rule of embed_web.py).  --strip serves the HTML, JS and CSS files without comments
# and indentation, as embed_web.py embeds them (web_strip.py, Z-525).
#
# Python standard library only.  Run from the project root:
#     python3 platform/scripts/web/web_preview.py --scenario ok --port 8000
#     python3 platform/scripts/web/web_preview.py --scenario devkit --off display --off modbus
#     python3 platform/scripts/web/web_preview.py --scenario ok --strip

import argparse
import json
import math
import secrets
import os
import sys
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "build"))
import project_paths  # noqa: E402
import project_config  # noqa: E402
import web_files  # noqa: E402
import web_strip  # noqa: E402

ROOT = project_paths.PROJECT_DIR
WEB_DIRS = [os.path.join(ROOT, d) for d in project_config.WEB_DIRS]
FIXTURES_DIR = os.path.join(ROOT, project_config.PREVIEW_FIXTURES_DIR)
PRODUCT = project_config.preview_product()
BASE_SCENARIO = "ok"

# Content types of the page files (the same list as platform/scripts/build/embed_web.py).
TYPES = {
    ".html": "text/html; charset=utf-8",
    ".js": "application/javascript; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".svg": "image/svg+xml",
    ".ico": "image/x-icon",
    ".json": "application/json",
}

# Admin password of the mock in a scenario with auth.enabled (web_shots.py --login uses it): product data.
MOCK_PASSWORD = project_config.PREVIEW_PASSWORD

# Session login of the firmware (lib/web/web_session, src/web/auth.cpp): cookie name, lockout and password rule.
COOKIE_NAME = "panelSession"
COOKIE_MAX_AGE_S = 7 * 24 * 3600
MAX_FAILED_LOGINS = 5
LOCKOUT_S = 300
PASSWORD_MIN_CHARS = 8
PASSWORD_MAX_CHARS = 256
# Answers of the firmware (texts copied from src/web/auth.cpp and web_session.h).
TEXT_SETUP_DONE = "Hasło ustawione. Jesteś zalogowany."
TEXT_LOGIN_DONE = "Zalogowano."
TEXT_PASSWORD_CHANGED = "Hasło zmienione."
TEXT_LOGGED_OUT = "Wylogowano."
TEXT_ALREADY_SET = "hasło jest już ustawione"
TEXT_FORBIDDEN = "zapytanie z innej strony odrzucone"
TEXT_SETUP_REQUIRED = "najpierw ustaw hasło administratora"
TEXT_LOGIN_REQUIRED = "wymagane logowanie"
TEXT_WRONG_PASSWORD = "błędne hasło"
TEXT_WRONG_CURRENT = "błędne obecne hasło"
TEXT_LOCKED = "za dużo prób, spróbuj za kilka minut"
TEXT_BAD_JSON = "niepoprawny JSON"
TEXT_NOT_OBJECT = "oczekiwany obiekt JSON"

# Largest request body the mock reads (the firmware OTA slot is 6 MB).
MAX_BODY = 8 * 1024 * 1024
# Piece of a throttled answer.
SEND_PIECE = 4096


# Reads one fixture of `scenario` (falling back to the base scenario); returns the parsed JSON or
# None when neither directory has the file.
def load_fixture(scenario, name):
    for scn in (scenario, BASE_SCENARIO):
        path = os.path.join(FIXTURES_DIR, scn, name)
        if os.path.isfile(path):
            with open(path, encoding="utf-8") as f:
                return json.load(f)
    return None


# Handler of one HTTP request; the server object carries the scenario and the request log.
class Handler(BaseHTTPRequestHandler):
    server_version = "web-preview"

    # Quiet console: the request log file replaces the default stderr line.
    def log_message(self, fmt, *args):
        pass

    # Appends "METHOD path status" to the request log (one line per request, thread-safe).
    def note(self, status):
        with self.server.log_lock:
            with open(self.server.log_path, "a", encoding="utf-8") as f:
                f.write("%s %s %d\n" % (self.command, self.path, status))

    # One fixture of the scenario, or None.
    def fixture(self, name):
        return load_fixture(self.server.scenario, name)

    # Sends `body` (bytes) with a status, content type and extra headers, then logs the request.
    # `rate` > 0 sends it in pieces no faster than `rate` bytes per second.
    def reply(self, status, body, ctype, headers=None, rate=0):
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        for k, v in (headers or {}).items():
            self.send_header(k, v)
        self.end_headers()
        if self.command != "HEAD" and rate > 0:
            start = time.monotonic()
            for at in range(0, len(body), SEND_PIECE):
                self.wfile.write(body[at:at + SEND_PIECE])
                self.wfile.flush()
                ahead = (at + SEND_PIECE) / rate - (time.monotonic() - start)
                if ahead > 0:
                    time.sleep(ahead)
        elif self.command != "HEAD":
            self.wfile.write(body)
        self.note(status)

    # Sends a JSON document like send_json() of the firmware.
    def reply_json(self, status, obj):
        self.reply(status, json.dumps(obj, ensure_ascii=False).encode("utf-8"), "application/json")

    # Sends an error in the firmware format {"error": ..., "field": ...}.
    def reply_error(self, status, message, field=None):
        obj = {"error": message}
        if field:
            obj["field"] = field
        self.reply_json(status, obj)

    # Reads and discards the request body (bounded); returns its bytes.
    def read_body(self):
        length = int(self.headers.get("Content-Length") or 0)
        return self.rfile.read(min(length, MAX_BODY)) if length > 0 else b""

    # The session token named by the cookie of the request, or "".
    def cookie_token(self):
        for pair in (self.headers.get("Cookie") or "").split(";"):
            name, _, value = pair.strip().partition("=")
            if name == COOKIE_NAME:
                return value
        return ""

    # True when the request names a live session.
    def session_valid(self):
        token = self.cookie_token()
        with self.server.state_lock:
            return token != "" and token in self.server.sessions

    # CSRF check of web_session: X-Requested-With: fetch, and Origin (when present) equal to http://<Host>.
    def csrf_ok(self):
        if self.headers.get("X-Requested-With") != "fetch":
            return False
        origin = self.headers.get("Origin")
        return origin is None or origin == "http://%s" % (self.headers.get("Host") or "")

    # Access decision of a state change like src/web/auth.cpp: sends the refusal and returns True when refused.
    # `open_route` = the route needs no session once a password is set (POST_OPEN).
    def refused(self, open_route=False):
        if not self.csrf_ok():
            self.reply_error(403, TEXT_FORBIDDEN)
            return True
        if not self.server.password_set:
            self.reply_error(401, TEXT_SETUP_REQUIRED)
            return True
        if not open_route and not self.session_valid():
            self.reply_error(401, TEXT_LOGIN_REQUIRED)
            return True
        return False

    # The JSON object of a request body, or None (after a 400 answer) when it is not one.
    def json_body(self, body):
        try:
            obj = json.loads(body or b"null")
        except ValueError:
            self.reply_error(400, TEXT_BAD_JSON)
            return None
        if not isinstance(obj, dict):
            self.reply_error(400, TEXT_BAD_JSON if obj is None else TEXT_NOT_OBJECT)
            return None
        return obj

    # Starts a session and answers {"ok": true, "message"} with its cookie.
    def answer_with_session(self, message):
        token = secrets.token_hex(16)
        with self.server.state_lock:
            self.server.sessions.add(token)
        cookie = "%s=%s; Path=/; Max-Age=%d; HttpOnly; SameSite=Strict" % (COOKIE_NAME, token, COOKIE_MAX_AGE_S)
        self.reply(200, json.dumps({"ok": True, "message": message}, ensure_ascii=False).encode("utf-8"),
                   "application/json", {"Set-Cookie": cookie})

    # Sends a 400 with the password rule text and returns True when `password` breaks the rule.
    def password_refused(self, password):
        text = password_problem(password)
        if text:
            self.reply_error(400, text, "password")
            return True
        return False

    # POST of one auth route; returns True when `path` is one (the answer is sent).
    def post_auth(self, path, body):
        handlers = {"/api/setup": self.post_setup, "/api/login": self.post_login, "/api/logout": self.post_logout,
                    "/api/password": self.post_password}
        if path not in handlers:
            return False
        handlers[path](body)
        return True

    # POST /api/setup {"password"}: only while no password is set; logs in on success.
    def post_setup(self, body):
        if not self.csrf_ok():
            return self.reply_error(403, TEXT_FORBIDDEN)
        if self.server.password_set:
            return self.reply_error(409, TEXT_ALREADY_SET)
        obj = self.json_body(body)
        if obj is None or self.password_refused(text_field(obj, "password")):
            return None
        with self.server.state_lock:
            self.server.password = text_field(obj, "password")
            self.server.password_set = True
        return self.answer_with_session(TEXT_SETUP_DONE)

    # POST /api/login {"password"}: lockout per client address after MAX_FAILED_LOGINS failures.
    def post_login(self, body):
        if self.refused(open_route=True):
            return None
        left = self.server.lockout.seconds_left(self.client_address[0])
        if left:
            # Retry-After as the firmware sends it (src/web/auth.cpp): whole seconds left, rounded up.
            return self.reply(429, json.dumps({"error": TEXT_LOCKED}, ensure_ascii=False).encode("utf-8"),
                              "application/json", {"Retry-After": str(left)})
        obj = self.json_body(body)
        if obj is None:
            return None
        if text_field(obj, "password") != self.server.password:
            self.server.lockout.failed(self.client_address[0])
            return self.reply_error(401, TEXT_WRONG_PASSWORD, "password")
        self.server.lockout.succeeded(self.client_address[0])
        return self.answer_with_session(TEXT_LOGIN_DONE)

    # POST /api/logout: ends the session of the cookie and clears the cookie.
    def post_logout(self, body):
        if self.refused():
            return None
        with self.server.state_lock:
            self.server.sessions.discard(self.cookie_token())
        cookie = "%s=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict" % COOKIE_NAME
        return self.reply(200, json.dumps({"ok": True, "message": TEXT_LOGGED_OUT}, ensure_ascii=False).encode(
            "utf-8"), "application/json", {"Set-Cookie": cookie})

    # POST /api/password {"current", "password"}: session required; ends every session and starts a new one.
    def post_password(self, body):
        if self.refused():
            return None
        obj = self.json_body(body)
        if obj is None:
            return None
        if text_field(obj, "current") != self.server.password:
            return self.reply_error(400, TEXT_WRONG_CURRENT, "current")
        if self.password_refused(text_field(obj, "password")):
            return None
        with self.server.state_lock:
            self.server.password = text_field(obj, "password")
            self.server.sessions.clear()
        return self.answer_with_session(TEXT_PASSWORD_CHANGED)

    # GET: page files, fixtures, the product's routes and the incremental log.
    def do_GET(self):
        url = urllib.parse.urlsplit(self.path)
        path = url.path
        if path == "/api/auth":
            pw_set = self.server.password_set
            set_name, in_name = PRODUCT.AUTH_FIELDS
            return self.reply_json(200, {set_name: pw_set, in_name: pw_set and self.session_valid()})
        if path.startswith("/api/") and not self.server.password_set:
            return self.reply_error(401, TEXT_SETUP_REQUIRED)
        if path == "/api/logs":
            return self.get_logs(urllib.parse.parse_qs(url.query))
        if path == "/api/status":
            return self.reply_json(200, self.server.status())
        if PRODUCT.get_route(self, path, urllib.parse.parse_qs(url.query)):
            return None
        fixtures = {"/api/memory": "memory.json", **PRODUCT.GET_FIXTURES}
        if path in fixtures:
            data = self.fixture(fixtures[path])
            if data is None:
                return self.reply_error(404, "nie znaleziono")
            return self.reply_json(200, data)
        if path.startswith("/api/") or path.startswith("/health/"):
            return self.reply_error(404, "nie znaleziono")
        return self.get_asset(path)

    # Serves one file of web/ ("/" = index.html) with the type list of the firmware.
    # A file of web/; 404 for a page script of a feature switched off with --off (Z-796).  index.html gets the
    # script list of an image with the served features (web_files.script_list()); --strip serves the stripped text.
    def get_asset(self, path):
        rel = "index.html" if path == "/" else path.lstrip("/")
        full = web_file(rel)
        ext = os.path.splitext(full)[1].lower()
        if full is None or ext not in TYPES:
            return self.reply_error(404, "nie znaleziono")
        if web_files.FEATURE_FILES.get(rel) in self.server.off:
            return self.reply_error(404, "nie znaleziono")
        with open(full, "rb") as f:
            body = f.read()
        if rel == "index.html" and self.server.off:
            body = web_files.script_list(body.decode("utf-8"), served_files(self.server.off)).encode("utf-8")
        if self.server.strip:
            body = web_strip.strip_file(rel, body)
        self.reply(200, body, TYPES[ext])

    # GET /api/logs?since=<id>: entries from the fixture with id >= since, and "next" after the last.
    def get_logs(self, query):
        data = load_fixture(self.server.scenario, "logs.json") or {"entries": []}
        entries = data.get("entries", [])
        try:
            since = int(query.get("since", ["0"])[0])
        except ValueError:
            since = 0
        nxt = entries[-1]["id"] + 1 if entries else 0
        out = [e for e in entries if e["id"] >= since]
        self.reply_json(200, {"next": max(nxt, since), "dropped": 0, "entries": out})

    # POST: the answers of the API for a successful request; nothing is stored.
    def do_POST(self):
        path = urllib.parse.urlsplit(self.path).path
        body = self.read_body()
        if self.post_auth(path, body):
            return None
        if self.refused(open_route=path in PRODUCT.POST_OPEN):
            return None
        if PRODUCT.post_route(self, path, body):
            return None
        if path == "/api/reboot":
            return self.reply_json(200, {"ok": True})
        if path == "/api/ota":
            # The mock never takes an image: the same rejection the firmware sends for a foreign image.
            return self.reply_error(400, "obraz nie jest firmware tego panelu (brak znacznika; ?force=1 aby wymusić)",
                                    "force")
        return self.reply_error(404, "nie znaleziono")

    # PUT: only the product's routes; nothing is stored.
    def do_PUT(self):
        path = urllib.parse.urlsplit(self.path).path
        body = self.read_body()
        if self.refused():
            return None
        if PRODUCT.put_route(self, path, body):
            return None
        return self.reply_error(404, "nie znaleziono")

    # DELETE: only the core dump has it.
    def do_DELETE(self):
        path = urllib.parse.urlsplit(self.path).path
        if self.refused():
            return None
        if path == "/api/coredump":
            return self.reply_json(200, {"ok": True})
        return self.reply_error(404, "nie znaleziono")


# The string field `name` of a JSON object, "" when absent or not a string (ArduinoJson `doc[name] | ""`).
def text_field(obj, name):
    value = obj.get(name)
    return value if isinstance(value, str) else ""


# Polish text of a password that breaks the rule of web_session (src/web/auth.cpp), or None when it is valid.
def password_problem(password):
    if len(password) < PASSWORD_MIN_CHARS:
        return "hasło musi mieć co najmniej 8 znaków"
    if len(password) > PASSWORD_MAX_CHARS:
        return "hasło jest za długie"
    if not any("0" <= c <= "9" for c in password):
        return "hasło musi zawierać cyfrę"
    if not any(c >= "\x80" or ("!" <= c <= "~" and not c.isalnum()) for c in password):
        return "hasło musi zawierać znak specjalny"
    return None


# Lockout of web_session per client address: MAX_FAILED_LOGINS failures lock that address for LOCKOUT_S seconds.
# `clock` returns seconds; tests replace it.  Thread-safe.
class Lockout:
    # Empty table on `clock`.
    def __init__(self, clock):
        self.clock = clock
        self.lock = threading.Lock()
        self.failures = {}
        self.until = {}

    # True when `address` may try a login now (not locked, or the lock has run out).
    def attempt_allowed(self, address):
        with self.lock:
            until = self.until.get(address)
            if until is not None and self.clock() < until:
                return False
            self.until.pop(address, None)
            return True

    # Whole seconds left of the lock of `address`, rounded up; 0 when it may try a login now.
    def seconds_left(self, address):
        if self.attempt_allowed(address):
            return 0
        with self.lock:
            return max(1, math.ceil(self.until[address] - self.clock()))

    # Counts a failure of `address`; the MAX_FAILED_LOGINS-th locks it.
    def failed(self, address):
        with self.lock:
            n = self.failures.get(address, 0) + 1
            if n >= MAX_FAILED_LOGINS:
                self.until[address] = self.clock() + LOCKOUT_S
                n = 0
            self.failures[address] = n

    # A successful login of `address` clears its count.
    def succeeded(self, address):
        with self.lock:
            self.failures.pop(address, None)


# Full path of the page file `rel` in the page directories, or None (absent, or outside them).
def web_file(rel):
    for web_dir in WEB_DIRS:
        full = os.path.normpath(os.path.join(web_dir, rel))
        if full.startswith(web_dir + os.sep) and os.path.isfile(full):
            return full
    return None


# The page files an image without the features in `off` embeds (web_files.page_files(), sniffer page left out).
def served_files(off):
    flags = {feature: feature not in off for feature in web_files.FEATURE_FILES.values()}
    return sorted(rel for web_dir in WEB_DIRS for rel in web_files.page_files(web_dir, TYPES, "", flags))


# The mock server of `scenario` on `port`; `off` = board features switched off (--off), `strip` = serve the stripped
# page files (--strip).
def make_server(scenario, port, log_path, host="127.0.0.1", off=(), strip=False):
    if not os.path.isdir(os.path.join(FIXTURES_DIR, scenario)):
        raise SystemExit("[web-preview] no scenario %s in %s" % (scenario, FIXTURES_DIR))
    server = ThreadingHTTPServer((host, port), Handler)
    server.scenario = scenario
    server.off = frozenset(off)
    server.strip = strip
    server.log_path = log_path
    server.log_lock = threading.Lock()
    server.state_lock = threading.Lock()
    server.frame_step = 0
    server.power_state = None
    server.screen_rate = 0
    server.status_calls = 0
    # Login state of this instance: password from the scenario, live tokens, lockout (clock replaceable by tests).
    server.password_set = bool((load_fixture(scenario, "status.json") or {}).get("auth", {}).get("enabled"))
    server.password = MOCK_PASSWORD if server.password_set else None
    server.sessions = set()
    server.lockout = Lockout(time.monotonic)

    # /api/status of the scenario with the product's test changes applied; a feature switched off with --off is also
    # left out of the status "features" list, as an image without it reports (Z-935).
    def status():
        data = load_fixture(scenario, "status.json") or {}
        if isinstance(data.get("features"), list):
            data["features"] = [f for f in data["features"] if f not in server.off]
        with server.state_lock:
            PRODUCT.adjust_status(server, data)
        return data

    server.status = status
    with open(log_path, "w", encoding="utf-8"):
        pass
    return server


# Command line: scenario, port and log file; serves until Ctrl+C.
def main():
    ap = argparse.ArgumentParser(description="Preview server of the web page with a mock API.")
    ap.add_argument("--scenario", default=BASE_SCENARIO, help="directory in test/web/fixtures (default ok)")
    ap.add_argument("--port", type=int, default=8000)
    ap.add_argument("--log", default=os.path.join(ROOT, "build", "web-preview-requests.log"),
                    help="request log file (one line per request)")
    ap.add_argument("--off", action="append", default=[], choices=sorted(set(web_files.FEATURE_FILES.values())),
                    help="board feature the image lacks: its page scripts are not served (repeatable)")
    ap.add_argument("--strip", action="store_true", help="serve the page files without comments and indentation")
    args = ap.parse_args()
    os.makedirs(os.path.dirname(os.path.abspath(args.log)), exist_ok=True)
    server = make_server(args.scenario, args.port, args.log, off=args.off, strip=args.strip)
    print("[web-preview] scenario %s on http://127.0.0.1:%d/, log %s" % (args.scenario, args.port, args.log))
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    server.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
