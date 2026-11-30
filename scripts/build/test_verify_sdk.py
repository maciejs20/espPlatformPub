# Unit tests of platform/scripts/build/verify_sdk.py (stdlib unittest): the package URL of platform_packages, the pin
# format, the origin of the installed package (.piopm), the sum check with a fake download, the pass marker, and the
# pin of platformio_common.ini.
# Run: python3 platform/scripts/build/test_verify_sdk.py
"""Tests of verify_sdk."""

import configparser
import hashlib
import json
import os
import shutil
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import verify_sdk  # noqa: E402

URL = "https://example.invalid/sdk/esp32-x.zip"
CONTENT = b"sdk package bytes"
SHA = hashlib.sha256(CONTENT).hexdigest()


def _fetch(content=CONTENT, calls=None):
    """A fetch stand-in that writes `content` and counts its calls in `calls`."""
    def fetch(url, dest):
        """Writes the fake archive."""
        if calls is not None:
            calls.append(url)
        with open(dest, "wb") as f:
            f.write(content)
    return fetch


def _failing_fetch(url, dest):
    """A fetch stand-in for a download that fails."""
    raise OSError("no network")


class VerifySdkTests(unittest.TestCase):
    """verify_sdk decisions."""

    def setUp(self):
        """A fresh marker directory and no installed package."""
        self.dir = tempfile.mkdtemp()
        self.piopm = os.path.join(self.dir, "pkg", ".piopm")

    def tearDown(self):
        """Removes the temporary directory."""
        shutil.rmtree(self.dir)

    def _install(self, uri):
        """Writes a .piopm naming `uri`."""
        os.makedirs(os.path.dirname(self.piopm), exist_ok=True)
        with open(self.piopm, "w", encoding="utf-8") as f:
            json.dump({"type": "tool", "spec": {"uri": uri}}, f)

    def test_package_url(self):
        """The libs entry of platform_packages; none for a stock env."""
        text = "\nplatformio/framework-arduinoespressif32-libs@%s\n" % URL
        self.assertEqual(verify_sdk.package_url(text), URL)
        self.assertEqual(verify_sdk.package_url(""), "")
        self.assertEqual(verify_sdk.package_url("platformio/tool-x@1.0"), "")

    def test_package_url_from_list(self):
        """PlatformIO gives a multi-line option as a list of lines: the URL is found in it; an empty list or None is
        the stock SDK."""
        lines = ["platformio/tool-x@1.0", "platformio/framework-arduinoespressif32-libs@%s" % URL]
        self.assertEqual(verify_sdk.package_url(lines), URL)
        self.assertEqual(verify_sdk.package_url([]), "")
        self.assertEqual(verify_sdk.package_url(None), "")

    def test_option_text(self):
        """A list is joined by newlines, a text stays, None is empty."""
        self.assertEqual(verify_sdk.option_text(["a", "b"]), "a\nb")
        self.assertEqual(verify_sdk.option_text(SHA), SHA)
        self.assertEqual(verify_sdk.option_text(None), "")

    def test_pin_format(self):
        """Missing, short and upper-case pins are refused; a full lower-case sum passes."""
        self.assertEqual(verify_sdk.pin_error(SHA), None)
        self.assertEqual(verify_sdk.pin_error(""), "no custom_sdk_sha256 pin for the SDK package")
        self.assertIsNotNone(verify_sdk.pin_error(SHA[:63]))
        self.assertIsNotNone(verify_sdk.pin_error(SHA.upper()))

    def test_match_writes_marker_and_skips_next_download(self):
        """A matching sum passes and leaves the marker; the next check downloads nothing."""
        calls = []
        self._install(URL)
        ok, _msg = verify_sdk.verify(URL, SHA, self.piopm, self.dir, _fetch(calls=calls))
        self.assertTrue(ok)
        self.assertTrue(os.path.isfile(verify_sdk.marker_path(self.dir, URL, SHA)))
        ok, msg = verify_sdk.verify(URL, SHA, self.piopm, self.dir, _fetch(calls=calls))
        self.assertEqual((ok, msg, calls), (True, "SDK package already verified (sha256 %s...)" % SHA[:8], [URL]))

    def test_mismatch_fails_without_marker(self):
        """Other content than pinned: refused, no marker, no leftover work directory."""
        ok, msg = verify_sdk.verify(URL, SHA, self.piopm, self.dir, _fetch(b"changed"))
        self.assertFalse(ok)
        self.assertEqual(msg, "SDK package sha256 %s, pinned %s (%s)" % (hashlib.sha256(b"changed").hexdigest(),
                                                                          SHA, URL))
        self.assertEqual(os.listdir(self.dir), [])

    def test_other_origin_fails(self):
        """A package installed from another URL is refused before any download."""
        self._install("https://example.invalid/other.zip")
        calls = []
        ok, msg = verify_sdk.verify(URL, SHA, self.piopm, self.dir, _fetch(calls=calls))
        self.assertEqual((ok, msg, calls), (False, "the installed SDK package did not come from %s" % URL, []))

    def test_download_failure_fails(self):
        """No network: the check fails, nothing marked."""
        ok, msg = verify_sdk.verify(URL, SHA, self.piopm, self.dir, _failing_fetch)
        self.assertEqual((ok, msg), (False, "SDK package download failed, not verified: no network"))
        self.assertFalse(os.path.isfile(verify_sdk.marker_path(self.dir, URL, SHA)))

    def test_changed_sum_checks_again(self):
        """The marker belongs to URL and sum: another sum is checked anew."""
        self.assertNotEqual(verify_sdk.marker_path(self.dir, URL, SHA), verify_sdk.marker_path(self.dir, URL, "0" * 64))

    def test_bad_piopm_fails(self):
        """An unreadable .piopm does not count as the pinned origin."""
        os.makedirs(os.path.dirname(self.piopm))
        with open(self.piopm, "w", encoding="utf-8") as f:
            f.write("{broken")
        self.assertFalse(verify_sdk.installed_from(self.piopm, URL))

    def test_common_ini_pin(self):
        """platformio_common.ini pins the package of platform_packages with a full sum."""
        ini = configparser.RawConfigParser()
        ini.read(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "platformio_common.ini"))
        self.assertNotEqual(verify_sdk.package_url(ini.get("platform_common", "platform_packages")), "")
        self.assertIsNone(verify_sdk.pin_error(ini.get("platform_common", "custom_sdk_sha256")))


if __name__ == "__main__":
    unittest.main()
