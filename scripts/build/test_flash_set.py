# Unit tests of platform/scripts/build/flash_set.py (stdlib unittest): flash_args text, upload.sh text (whole text
# against test/scripts/flash_set/upload_expected.sh) and mode, FLASH_USB.txt with and without assets, and the set
# completeness check. Sets are written to temporary directories.
# Run: python3 platform/scripts/build/test_flash_set.py
"""Tests of flash_set."""

import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import flash_set  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
EXPECTED_UPLOAD = os.path.join(HERE, "..", "..", "test", "scripts", "flash_set", "upload_expected.sh")
OPTIONS = ["--flash_mode", "dio", "--flash_freq", "80m", "--flash_size", "16MB"]
IMAGES = [("0x0000", "bootloader.bin"), ("0x8000", "partitions.bin"), ("0x10000", "firmware.bin")]


class FlashSetTests(unittest.TestCase):
    """Texts and the check of a flash set."""

    def setUp(self):
        """Temporary set directory with non-empty images."""
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = self.tmp.name
        for _off, name in IMAGES:
            with open(os.path.join(self.dir, name), "wb") as f:
                f.write(b"x")

    def tearDown(self):
        """Removes the temporary directory."""
        self.tmp.cleanup()

    def _write(self):
        """Writes flash_args and upload.sh into the set directory."""
        flash_set.write_flash_set(self.dir, OPTIONS, IMAGES, os.path.join(self.dir, "flash.py"), "env-x", "1.2.3")

    def test_flash_args_text_exact(self):
        """Options line first, then one line per image."""
        self.assertEqual(flash_set.flash_args_text(OPTIONS, IMAGES),
                         "--flash_mode dio --flash_freq 80m --flash_size 16MB\n0x0000 bootloader.bin\n"
                         "0x8000 partitions.bin\n0x10000 firmware.bin\n")

    def test_write_set_upload_executable(self):
        """upload.sh is written with mode 0755 and refers to flash.py relative to the set."""
        self._write()
        path = os.path.join(self.dir, "upload.sh")
        self.assertEqual(os.stat(path).st_mode & 0o777, 0o755)
        with open(path, encoding="utf-8") as f:
            self.assertIn("readonly kFlash='flash.py'\n", f.read())

    def test_upload_text_exact(self):
        """The whole upload.sh text equals the reviewed expected file."""
        with open(EXPECTED_UPLOAD, encoding="utf-8") as f:
            self.assertEqual(flash_set.upload_sh_text("env-x", "1.2.3", "../../flash/flash.py"), f.read())

    def test_check_set_complete(self):
        """A written set with every image has no problem."""
        self._write()
        self.assertEqual(flash_set.check_set(self.dir), [])

    def test_check_set_missing_image(self):
        """A listed image that is missing is a problem."""
        self._write()
        os.remove(os.path.join(self.dir, "firmware.bin"))
        self.assertEqual(flash_set.check_set(self.dir), ["firmware.bin missing"])

    def test_check_set_empty_image(self):
        """An empty listed image is a problem."""
        self._write()
        open(os.path.join(self.dir, "partitions.bin"), "wb").close()
        self.assertEqual(flash_set.check_set(self.dir), ["partitions.bin empty"])

    def test_check_set_upload_not_executable(self):
        """upload.sh without the executable bit is a problem."""
        self._write()
        os.chmod(os.path.join(self.dir, "upload.sh"), 0o644)
        self.assertEqual(flash_set.check_set(self.dir), ["upload.sh missing or not executable"])

    def test_check_set_no_flash_args(self):
        """A set without flash_args is a problem."""
        self._write()
        os.remove(os.path.join(self.dir, "flash_args"))
        self.assertEqual(flash_set.check_set(self.dir), ["flash_args missing"])

    def test_flash_usb_text_without_assets(self):
        """Without assets the text names no assets image and recommends upload.sh."""
        text = flash_set.flash_usb_text("bin/full/env-x/1.2.3", "esp32s3", OPTIONS, IMAGES, "flash_mac.sh env-x", False,
                                        "")
        self.assertNotIn("assets", text)
        self.assertIn("  bin/full/env-x/1.2.3/upload.sh --port <PORT> [--baud 921600]\n", text)
        self.assertIn("  esptool --chip esp32s3 --port <PORT> --baud 921600 write_flash -z @flash_args\n", text)
        self.assertIn("Nie używaj erase-flash", text)

    def test_flash_usb_text_with_assets_and_note(self):
        """The board note comes first; the assets paragraph is present with assets."""
        text = flash_set.flash_usb_text("r", "esp32s3", OPTIONS, IMAGES, "c", True, "Uwaga płytki.")
        self.assertTrue(text.startswith("Uwaga płytki.\n\nWgranie przez USB"))
        self.assertIn("assets_version", text)
        self.assertIn("--no-assets", text)


if __name__ == "__main__":
    unittest.main()
