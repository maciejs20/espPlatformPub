#!/usr/bin/env python3
# Tests of check_wifi_link.py: a board without Wi-Fi whose image links the Wi-Fi driver fails (0.37.2).
# Usage: PLATFORM_FIXTURE=1 python3 scripts/build/test_check_wifi_link.py

import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_wifi_link as cwl  # noqa: E402
import project_paths  # noqa: E402
from test_check_stack_frames import make_elf  # noqa: E402

kRet = b"\x0d\xf0"  # ret.n: the body of every fake function


class WifiLink(unittest.TestCase):
    """The symbol markers of the Wi-Fi driver decide the result for a board without Wi-Fi."""

    def setUp(self):
        """A fresh temporary directory for the ELF images of one test."""
        self.tmp = tempfile.TemporaryDirectory()

    def tearDown(self):
        """Removes the temporary images."""
        self.tmp.cleanup()

    def elf(self, names):
        """Writes an ELF with one function per name; returns its path."""
        path = os.path.join(self.tmp.name, "firmware.elf")
        with open(path, "wb") as f:
            f.write(make_elf([(n, kRet) for n in names]))
        return path

    def test_symbol_names_read(self):
        """Every named symbol of the table is read."""
        with open(self.elf(["app_main", "esp_wifi_init"]), "rb") as f:
            self.assertEqual(cwl.symbol_names(f.read()), {"app_main", "esp_wifi_init"})

    def test_markers_in_order(self):
        """Both markers are found, in kMarkers order; a near name is not a marker."""
        self.assertEqual(cwl.wifi_markers({"esp_wifi_init", "WiFi", "WiFiClass"}), ["WiFi", "esp_wifi_init"])
        self.assertEqual(cwl.wifi_markers({"WiFiClass", "esp_wifi_init_x"}), [])

    def test_off_with_driver_fails(self):
        """A board without Wi-Fi whose image holds the WiFi object fails."""
        self.assertEqual(cwl.main(["--expect-wifi", "0", self.elf(["app_main", "WiFi"])]), 1)

    def test_off_with_driver_entry_fails(self):
        """A board without Wi-Fi whose image holds esp_wifi_init fails."""
        self.assertEqual(cwl.main(["--expect-wifi", "0", self.elf(["esp_wifi_init"])]), 1)

    def test_off_without_driver_passes(self):
        """A board without Wi-Fi and an image without the driver passes."""
        self.assertEqual(cwl.main(["--expect-wifi", "0", self.elf(["app_main", "esp_eth_init"])]), 0)

    def test_on_with_driver_passes(self):
        """A board with Wi-Fi links the driver by design."""
        self.assertEqual(cwl.main(["--expect-wifi", "1", self.elf(["WiFi", "esp_wifi_init"])]), 0)

    def test_usage_errors(self):
        """Wrong argument count or a bad --expect-wifi value is a usage error."""
        self.assertEqual(cwl.main([]), 2)
        self.assertEqual(cwl.main(["--expect-wifi", "2", "x.elf"]), 2)
        self.assertEqual(cwl.main(["--expect-wifi", "x.elf"]), 2)
        self.assertEqual(cwl.main(["a", "b", "c"]), 2)

    def test_unreadable_elf(self):
        """A missing file or a non-ELF is exit 2."""
        self.assertEqual(cwl.main(["--expect-wifi", "0", os.path.join(self.tmp.name, "none.elf")]), 2)
        path = os.path.join(self.tmp.name, "bad.elf")
        with open(path, "wb") as f:
            f.write(b"not an elf")
        self.assertEqual(cwl.main(["--expect-wifi", "0", path]), 2)

    def test_env_features_read(self):
        """The fixture env's board has Wi-Fi; an unknown env is exit 2."""
        self.assertTrue(cwl.env_has_wifi(project_paths.PROJECT_DIR, "fixture-s3-n16r8"))
        self.assertEqual(cwl.main(["fixture-s3-n16r8", self.elf(["WiFi"])]), 0)
        self.assertEqual(cwl.main(["no-such-env", self.elf(["WiFi"])]), 2)


if __name__ == "__main__":
    unittest.main()
