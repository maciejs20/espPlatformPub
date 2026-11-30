#!/usr/bin/env python3
# Self-test of scripts/web/web_shots.py (stdlib unittest): the scenario list from the preview fixtures, the section
# filter of the list the page reports, the shot names; and one real run on the fixture product when Playwright and
# Chromium are present (skipped otherwise).
# Run from the root of the tree: python3 scripts/web/test_web_shots.py
"""Tests of the screenshot script."""

import os
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import web_shots  # noqa: E402


class ScenarioTest(unittest.TestCase):
    """Scenarios come from the fixture directories, the base one first."""

    def test_base_first_then_sorted(self):
        with tempfile.TemporaryDirectory() as tmp:
            for name in ("zeta", "ok", "alpha"):
                os.mkdir(os.path.join(tmp, name))
            open(os.path.join(tmp, "file.json"), "w").close()
            self.assertEqual(web_shots.scenarios(tmp), ["ok", "alpha", "zeta"])

    def test_without_base(self):
        with tempfile.TemporaryDirectory() as tmp:
            os.mkdir(os.path.join(tmp, "b"))
            self.assertEqual(web_shots.scenarios(tmp), ["b"])

    def test_tree_fixtures_have_base(self):
        self.assertEqual(web_shots.scenarios()[0], "ok")


class SectionTest(unittest.TestCase):
    """The section list is the page's, in its order, filtered by --section."""

    def test_all_in_page_order(self):
        self.assertEqual(web_shots.pick_sections(["b", "a"]), ["b", "a"])

    def test_filter(self):
        self.assertEqual(web_shots.pick_sections(["a", "b", "c"], ["c", "a"]), ["a", "c"])

    def test_invalid_dropped(self):
        self.assertEqual(web_shots.pick_sections(["a", "", None, 3]), ["a"])

    def test_empty(self):
        self.assertEqual(web_shots.pick_sections([]), [])

    def test_shot_name(self):
        self.assertEqual(web_shots.shot_name("ok", "log", 360, "dark"), "ok-log-360-dark.png")


def _browser_ready():
    """True when Playwright imports and can launch Chromium."""
    try:
        from playwright.sync_api import sync_playwright
        with sync_playwright() as pw:
            try:
                pw.chromium.launch().close()
            except Exception:  # noqa: BLE001 - the installed executable, as web_shots.launch_browser() does
                path = os.environ.get("PLAYWRIGHT_CHROMIUM") or web_shots.FALLBACK_CHROMIUM
                pw.chromium.launch(executable_path=path).close()
        return True
    except Exception:  # noqa: BLE001 - any failure means no browser here
        return False


@unittest.skipUnless(_browser_ready(), "no Playwright browser")
class RunTest(unittest.TestCase):
    """One width and theme of the fixture product: every section of its table and the "Więcej" sheet."""

    def test_fixture_run(self):
        label = "selftest-web-shots"
        out = os.path.join(web_shots.ROOT, "build", "web-shots", label)
        res = subprocess.run([sys.executable, os.path.abspath(web_shots.__file__), "--label", label, "--scenario",
                              "ok", "--width", "360", "--theme", "dark"], capture_output=True, text=True,
                             timeout=300, check=False)
        try:
            self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
            pngs = sorted(f for f in os.listdir(out) if f.endswith(".png"))
            self.assertEqual(pngs, ["ok-%s-360-dark.png" % s for s in
                                    sorted(["overview", "objects", "settings", "network", "system", "log",
                                            "more-sheet"])])
        finally:
            subprocess.run(["rm", "-rf", out], check=False)


if __name__ == "__main__":
    unittest.main()
