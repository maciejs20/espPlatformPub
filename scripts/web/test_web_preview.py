#!/usr/bin/env python3
# Tests of the shared routes of web_preview.py with the fixture product's data.
# Run: python3 scripts/web/test_web_preview.py

import json
import os
import sys
import tempfile
import threading
import unittest
import urllib.error
import urllib.request

os.environ["PLATFORM_FIXTURE"] = "1"
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import web_preview  # noqa: E402


class ServerCase(unittest.TestCase):
    """One server per test on a free port of the loopback; request helpers, no tests."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.server = web_preview.make_server("ok", 0, os.path.join(self.tmp.name, "req.log"))
        self.base = "http://127.0.0.1:%d" % self.server.server_address[1]
        self.thread = threading.Thread(target=self.server.serve_forever)
        self.thread.start()

    def tearDown(self):
        self.server.shutdown()
        self.thread.join()
        self.server.server_close()
        self.tmp.cleanup()

    def get(self, path, method="GET"):
        """(status, body bytes) of a request without login."""
        status, body, _ = self.request(path, method)
        return status, body

    def request(self, path, method="GET", obj=None, headers=None):
        """(status, body bytes, Set-Cookie or None) of a request with a JSON body `obj` and extra headers."""
        data = None if obj is None else json.dumps(obj).encode("utf-8")
        req = urllib.request.Request(self.base + path, data=data, method=method, headers=headers or {})
        try:
            with urllib.request.urlopen(req, timeout=5) as resp:
                return resp.status, resp.read(), resp.headers.get("Set-Cookie")
        except urllib.error.HTTPError as err:
            with err:
                return err.code, err.read(), err.headers.get("Set-Cookie")

    def post(self, path, obj=None, cookie=None, fetch=True):
        """(status, parsed JSON body, Set-Cookie) of a POST with the CSRF header unless `fetch` is False."""
        headers = {"X-Requested-With": "fetch"} if fetch else {}
        if cookie:
            headers["Cookie"] = cookie
        status, body, set_cookie = self.request(path, "POST", obj, headers)
        return status, json.loads(body), set_cookie

    def login(self, password=None):
        """Cookie pair "panelSession=<token>" of a successful login."""
        status, _, set_cookie = self.post("/api/login", {"password": password or web_preview.MOCK_PASSWORD})
        self.assertEqual(status, 200)
        return set_cookie.split(";")[0]

    def auth(self, cookie=None):
        """Parsed GET /api/auth with `cookie`."""
        status, body, _ = self.request("/api/auth", headers={"Cookie": cookie} if cookie else {})
        self.assertEqual(status, 200)
        return json.loads(body)

    def unset_password(self):
        """Turns this server into the setup state (scenario without auth.enabled)."""
        self.server.password_set = False
        self.server.password = None


class PreviewTest(ServerCase):
    """Shared routes of the mock."""

    def test_status_comes_from_the_scenario(self):
        status, body = self.get("/api/status")
        self.assertEqual((status, json.loads(body)), (200, {"auth": {"enabled": True}, "version": "0.0.0"}))

    def test_product_fixture_table_is_read(self):
        status, body = self.get("/health/live")
        self.assertEqual((status, json.loads(body)), (200, {"internal": {"free": 200000}}))

    def test_auth_fields_are_the_products_names(self):
        status, body = self.get("/api/auth")
        self.assertEqual((status, json.loads(body)), (200, {"passwordSet": True, "loggedIn": False}))

    def test_unknown_api_route_answers_404(self):
        self.assertEqual(self.get("/api/none")[0], 404)

    def test_state_change_without_login_answers_401(self):
        self.assertEqual(self.request("/api/reboot", "POST", headers={"X-Requested-With": "fetch"})[0], 401)

    def test_product_notifier_routes(self):
        status, body = self.get("/api/notify")
        self.assertEqual((status, json.loads(body)["page"]["routes"]["check"]), (200, "/api/notify/check"))
        self.assertEqual(self.post("/api/notify/check", {"channel": "pushover"}, self.login())[:2],
                         (200, {"ok": True, "detail": "konto testowe, 100 SMS"}))

    def test_page_file_of_each_directory_is_served(self):
        self.assertEqual(self.get("/")[0], 200)
        self.assertEqual(self.get("/js/util.js")[0], 200)


class SessionLoginTest(ServerCase):
    """Session login of the mock like src/web/auth.cpp (Z-915)."""

    def test_login_sets_a_cookie_and_auth_reports_logged_in(self):
        status, body, set_cookie = self.post("/api/login", {"password": web_preview.MOCK_PASSWORD})
        self.assertEqual((status, body), (200, {"ok": True, "message": "Zalogowano."}))
        self.assertRegex(set_cookie, r"^panelSession=[0-9a-f]{32}; Path=/; Max-Age=604800; HttpOnly; SameSite=Strict$")
        self.assertEqual(self.auth(set_cookie.split(";")[0]), {"passwordSet": True, "loggedIn": True})

    def test_unknown_cookie_is_not_logged_in(self):
        self.assertEqual(self.auth("panelSession=00"), {"passwordSet": True, "loggedIn": False})

    def test_wrong_password_answers_401(self):
        self.assertEqual(self.post("/api/login", {"password": "x"})[:2],
                         (401, {"error": "błędne hasło", "field": "password"}))

    def test_login_without_csrf_header_answers_403(self):
        self.assertEqual(self.post("/api/login", {"password": web_preview.MOCK_PASSWORD}, fetch=False)[:2],
                         (403, {"error": "zapytanie z innej strony odrzucone"}))

    def test_foreign_origin_answers_403(self):
        status, body, _ = self.request("/api/login", "POST", {"password": web_preview.MOCK_PASSWORD},
                                       {"X-Requested-With": "fetch", "Origin": "http://evil.example"})
        self.assertEqual((status, json.loads(body)), (403, {"error": "zapytanie z innej strony odrzucone"}))

    def test_own_origin_passes(self):
        host = self.base[len("http://"):]
        status, _, _ = self.request("/api/login", "POST", {"password": web_preview.MOCK_PASSWORD},
                                    {"X-Requested-With": "fetch", "Origin": "http://" + host})
        self.assertEqual(status, 200)

    def test_malformed_body_answers_400(self):
        status, body, _ = self.request("/api/login", "POST", None, {"X-Requested-With": "fetch"})
        self.assertEqual((status, json.loads(body)), (400, {"error": "niepoprawny JSON"}))
        self.assertEqual(self.post("/api/login", [1])[:2], (400, {"error": "oczekiwany obiekt JSON"}))

    def test_lockout_after_fifth_failure_and_unlock_after_300_s(self):
        now = [1000.0]
        self.server.lockout.clock = lambda: now[0]
        for _ in range(4):
            self.assertEqual(self.post("/api/login", {"password": "x"})[0], 401)
        self.assertEqual(self.post("/api/login", {"password": web_preview.MOCK_PASSWORD})[0], 200)
        for _ in range(5):
            self.assertEqual(self.post("/api/login", {"password": "x"})[0], 401)
        self.assertEqual(self.post("/api/login", {"password": web_preview.MOCK_PASSWORD})[:2],
                         (429, {"error": "za dużo prób, spróbuj za kilka minut"}))
        now[0] += 299.9
        self.assertEqual(self.post("/api/login", {"password": web_preview.MOCK_PASSWORD})[0], 429)
        now[0] += 0.1
        self.assertEqual(self.post("/api/login", {"password": web_preview.MOCK_PASSWORD})[0], 200)

    def test_lockout_answer_names_seconds_left(self):
        now = [1000.0]
        self.server.lockout.clock = lambda: now[0]
        for _ in range(5):
            self.post("/api/login", {"password": "x"})
        req = urllib.request.Request(self.base + "/api/login", data=b'{"password":"x"}', method="POST",
                                     headers={"X-Requested-With": "fetch"})
        with self.assertRaises(urllib.error.HTTPError) as cm:
            urllib.request.urlopen(req, timeout=5)
        with cm.exception as err:
            self.assertEqual((err.code, err.headers.get("Retry-After")), (429, "300"))
        now[0] += 299.5
        with self.assertRaises(urllib.error.HTTPError) as cm:
            urllib.request.urlopen(req, timeout=5)
        with cm.exception as err:
            self.assertEqual(err.headers.get("Retry-After"), "1")

    def test_state_change_with_session_passes(self):
        cookie = self.login()
        self.assertEqual(self.post("/api/reboot", {}, cookie)[:2], (200, {"ok": True}))

    def test_state_change_without_session_answers_login_required(self):
        self.assertEqual(self.post("/api/reboot", {})[:2], (401, {"error": "wymagane logowanie"}))

    def test_state_change_without_csrf_header_answers_403(self):
        cookie = self.login()
        self.assertEqual(self.post("/api/reboot", {}, cookie, fetch=False)[:2],
                         (403, {"error": "zapytanie z innej strony odrzucone"}))

    def test_open_route_passes_without_session(self):
        original = web_preview.PRODUCT.POST_OPEN
        web_preview.PRODUCT.POST_OPEN = ("/api/reboot",)
        try:
            self.assertEqual(self.post("/api/reboot", {})[:2], (200, {"ok": True}))
        finally:
            web_preview.PRODUCT.POST_OPEN = original

    def test_logout_ends_the_session_and_clears_the_cookie(self):
        cookie = self.login()
        status, body, set_cookie = self.post("/api/logout", {}, cookie)
        self.assertEqual((status, body), (200, {"ok": True, "message": "Wylogowano."}))
        self.assertEqual(set_cookie, "panelSession=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict")
        self.assertEqual(self.auth(cookie), {"passwordSet": True, "loggedIn": False})
        self.assertEqual(self.post("/api/reboot", {}, cookie)[0], 401)

    def test_logout_without_session_answers_401(self):
        self.assertEqual(self.post("/api/logout", {})[:2], (401, {"error": "wymagane logowanie"}))

    def test_password_change_ends_old_sessions_and_starts_a_new_one(self):
        old = self.login()
        other = self.login()
        status, body, set_cookie = self.post("/api/password", {"current": web_preview.MOCK_PASSWORD,
                                                               "password": "nowe-haslo1"}, old)
        self.assertEqual((status, body), (200, {"ok": True, "message": "Hasło zmienione."}))
        self.assertEqual(self.auth(old)["loggedIn"], False)
        self.assertEqual(self.auth(other)["loggedIn"], False)
        self.assertEqual(self.auth(set_cookie.split(";")[0])["loggedIn"], True)
        self.login("nowe-haslo1")

    def test_password_change_with_wrong_current_answers_400(self):
        cookie = self.login()
        self.assertEqual(self.post("/api/password", {"current": "x", "password": "nowe-haslo1"}, cookie)[:2],
                         (400, {"error": "błędne obecne hasło", "field": "current"}))

    def test_password_change_without_session_answers_401(self):
        self.assertEqual(self.post("/api/password", {"current": web_preview.MOCK_PASSWORD,
                                                     "password": "nowe-haslo1"})[:2],
                         (401, {"error": "wymagane logowanie"}))

    def test_new_password_rule(self):
        cookie = self.login()
        cases = {"a1!": "hasło musi mieć co najmniej 8 znaków", "abcdefg!": "hasło musi zawierać cyfrę",
                 "abcdefg1": "hasło musi zawierać znak specjalny", "a1!" + "x" * 254: "hasło jest za długie"}
        for password, text in cases.items():
            body = {"current": web_preview.MOCK_PASSWORD, "password": password}
            self.assertEqual(self.post("/api/password", body, cookie)[:2], (400, {"error": text, "field": "password"}))
        body = {"current": web_preview.MOCK_PASSWORD, "password": "abcdef1!"}
        self.assertEqual(self.post("/api/password", body, cookie)[0], 200)

    def test_setup_when_password_is_set_answers_409(self):
        self.assertEqual(self.post("/api/setup", {"password": "abcdef1!"})[:2],
                         (409, {"error": "hasło jest już ustawione"}))


class SetupStateTest(ServerCase):
    """Setup state of the mock: no admin password yet."""

    def setUp(self):
        super().setUp()
        self.unset_password()

    def test_auth_reports_password_not_set(self):
        self.assertEqual(self.auth(), {"passwordSet": False, "loggedIn": False})

    def test_api_reads_answer_401_before_setup(self):
        self.assertEqual(self.get("/api/status"), (401, json.dumps(
            {"error": "najpierw ustaw hasło administratora"}, ensure_ascii=False).encode("utf-8")))
        self.assertEqual(self.get("/health/live")[0], 200)
        self.assertEqual(self.get("/")[0], 200)

    def test_state_change_before_setup_answers_401(self):
        self.assertEqual(self.post("/api/reboot", {})[:2], (401, {"error": "najpierw ustaw hasło administratora"}))
        self.assertEqual(self.post("/api/login", {"password": "abcdef1!"})[:2],
                         (401, {"error": "najpierw ustaw hasło administratora"}))

    def test_setup_rejects_a_weak_password(self):
        self.assertEqual(self.post("/api/setup", {"password": "abcdefgh"})[:2],
                         (400, {"error": "hasło musi zawierać cyfrę", "field": "password"}))
        self.assertEqual(self.auth()["passwordSet"], False)

    def test_setup_without_csrf_header_answers_403(self):
        self.assertEqual(self.post("/api/setup", {"password": "abcdef1!"}, fetch=False)[:2],
                         (403, {"error": "zapytanie z innej strony odrzucone"}))

    def test_setup_sets_the_password_and_logs_in(self):
        status, body, set_cookie = self.post("/api/setup", {"password": "abcdef1!"})
        self.assertEqual((status, body), (200, {"ok": True, "message": "Hasło ustawione. Jesteś zalogowany."}))
        self.assertEqual(self.auth(set_cookie.split(";")[0]), {"passwordSet": True, "loggedIn": True})
        self.assertEqual(self.get("/api/status")[0], 200)
        self.login("abcdef1!")


class OffFeatureStatusTest(unittest.TestCase):
    """--off <feature> also leaves the feature out of the status "features" list."""

    def test_off_feature_left_out_of_status_features(self):
        real = web_preview.load_fixture
        status = {"auth": {"enabled": True}, "features": ["display", "mqtt", "wifi"]}
        web_preview.load_fixture = lambda scn, name: dict(status) if name == "status.json" else real(scn, name)
        tmp = tempfile.TemporaryDirectory()
        try:
            server = web_preview.make_server("ok", 0, os.path.join(tmp.name, "req.log"), off=["mqtt", "display"])
            self.assertEqual(server.status()["features"], ["wifi"])
            server.server_close()
            plain = web_preview.make_server("ok", 0, os.path.join(tmp.name, "req2.log"))
            self.assertEqual(plain.status()["features"], ["display", "mqtt", "wifi"])
            plain.server_close()
        finally:
            web_preview.load_fixture = real
            tmp.cleanup()


if __name__ == "__main__":
    unittest.main()
