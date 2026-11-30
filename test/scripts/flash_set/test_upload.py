# Self-test of the generated upload.sh with platform/scripts/flash/flash.py (esp32-cpp.md section Flash set): runs
# upload.sh of a test set (set_builder.py) from cwd / with PLATFORMIO_CORE_DIR=<tmp>/core holding fake_esptool.py as
# penv/bin/esptool, the port an existing temporary file. Run through test/scripts/flash_set/run.sh.
"""Tests of upload.sh and flash.py against a fake esptool."""

import os
import shutil
import subprocess
import tempfile
import unittest

import set_builder

HERE = os.path.dirname(os.path.abspath(__file__))


class UploadTests(unittest.TestCase):
    """upload.sh of a flash set: arguments, exit codes, the exact esptool command and its output."""

    def setUp(self):
        """Temporary set, core with the fake esptool, port file and log."""
        self.tmp = tempfile.mkdtemp()
        self.set = os.path.join(self.tmp, "set")
        set_builder.build(self.set)
        tool = os.path.join(self.tmp, "core", "penv", "bin", "esptool")
        os.makedirs(os.path.dirname(tool))
        shutil.copy(os.path.join(HERE, "fake_esptool.py"), tool)
        os.chmod(tool, 0o755)
        self.port = os.path.join(self.tmp, "ttyUSB0")
        open(self.port, "w").close()
        self.log = os.path.join(self.tmp, "esptool.log")

    def tearDown(self):
        """Removes the temporary tree."""
        shutil.rmtree(self.tmp)

    def _run(self, *args, **extra):
        """Runs upload.sh with args from cwd /; returns the CompletedProcess."""
        env = dict(os.environ, PLATFORMIO_CORE_DIR=os.path.join(self.tmp, "core"), FAKE_LOG=self.log,
                   FAKE_SET=self.set, **extra)
        return subprocess.run([os.path.join(self.set, "upload.sh")] + list(args), cwd="/", env=env,
                              capture_output=True, text=True, timeout=60)

    def _logged(self):
        """Returns the logged esptool argv lines ([] without a call)."""
        if not os.path.exists(self.log):
            return []
        with open(self.log, encoding="utf-8") as f:
            return f.read().splitlines()

    def test_no_args_exit_2(self):
        """Without arguments: usage, exit 2."""
        self.assertEqual(self._run().returncode, 2)

    def test_unknown_option_exit_2(self):
        """An unknown option: usage on stderr, exit 2."""
        r = self._run("--port", self.port, "--erase-all")
        self.assertEqual((r.returncode, r.stderr), (2, "Usage: upload.sh --port <dev> [--baud <rate>]\n"))

    def test_bad_baud_exit_2(self):
        """A baud rate that is not a number: exit 2."""
        self.assertEqual(self._run("--port", self.port, "--baud", "fast").returncode, 2)

    def test_missing_flash_py_exit_2(self):
        """upload.sh whose flash.py is missing: exit 2, nothing run."""
        other = os.path.join(self.tmp, "other")
        set_builder.build(other, os.path.join(self.tmp, "missing", "flash.py"))
        self.set = other
        self.assertEqual(self._run("--port", self.port).returncode, 2)
        self.assertEqual(self._logged(), [])

    def test_missing_port_path_exit_2(self):
        """A port that does not exist: exit 2, esptool not called."""
        r = self._run("--port", os.path.join(self.tmp, "ttyNONE"))
        self.assertEqual(r.returncode, 2)
        self.assertIn("Błąd: brak portu", r.stdout)
        self.assertEqual(self._logged(), [])

    def test_write_exact_command(self):
        """A good set: exit 0 and the exact write command with the options of flash_args."""
        r = self._run("--port", self.port, "--baud", "115200")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        d = self.set
        self.assertEqual(self._logged()[-1],
                         "--chip esp32s3 --port %s --baud 115200 write_flash -z --flash_mode dio --flash_freq 80m "
                         "--flash_size 16MB 0x0 %s/bootloader.bin 0x8000 %s/partitions.bin 0xe000 %s/boot_app0.bin "
                         "0x10000 %s/firmware.bin" % (self.port, d, d, d, d))

    def test_default_baud_921600(self):
        """Without --baud every esptool call uses 921600."""
        self.assertEqual(self._run("--port", self.port).returncode, 0)
        self.assertTrue(all(" --baud 921600 " in line for line in self._logged()))

    def test_esptool_output_passes_unchanged(self):
        """esptool's lines appear verbatim on stdout."""
        out = self._run("--port", self.port).stdout.splitlines()
        for line in ("Chip type: ESP32-S3", "Detected flash size: 16MB", "Writing at 0x00010000... (100 %)",
                     "Hash of data verified."):
            self.assertIn(line, out)

    def test_link_failure_exit_1(self):
        """A failed connection: esptool's line verbatim and a Błąd: line on stdout, exit 1."""
        r = self._run("--port", self.port, FAKE_FAIL="1")
        out = r.stdout.splitlines()
        self.assertEqual(r.returncode, 1)
        self.assertIn("A fatal error occurred: Failed to connect to ESP32-S3: No serial data received.", out)
        self.assertEqual(out[-1], "Błąd: esptool zakończył się kodem 2")

    def test_other_board_refused_exit_1(self):
        """An image of another board on the device: refused, exit 1, nothing written."""
        device = os.path.join(self.tmp, "device.bin")
        with open(device, "wb") as f:
            f.write(set_builder.image("other-board"))
        r = self._run("--port", self.port, FAKE_DEVICE_IMAGE=device)
        self.assertEqual(r.returncode, 1)
        self.assertFalse(any("write_flash" in line for line in self._logged()))

    def _reads_of_app(self):
        """Returns the logged read_flash calls of the app partition without the temporary file name."""
        prefix = "--chip esp32s3 --port %s --baud 921600 read_flash 0x10000 " % self.port
        return [line.rsplit(" ", 1)[0] for line in self._logged() if line.startswith(prefix)]

    def _device(self, data):
        """Writes the device image file; returns its path."""
        path = os.path.join(self.tmp, "device.bin")
        with open(path, "wb") as f:
            f.write(data)
        return path

    def test_new_image_one_short_read(self):
        """A good set over an image of 0.30.0: exactly one read of 4096 B of the app."""
        r = self._run("--port", self.port)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(self._reads_of_app(),
                         ["--chip esp32s3 --port %s --baud 921600 read_flash 0x10000 0x1000" % self.port])

    def test_old_image_full_read_once(self):
        """An image from before 0.30.0: 4096 B, then the length of the set's firmware.bin once; exit 0."""
        r = self._run("--port", self.port, FAKE_DEVICE_IMAGE=self._device(set_builder.old_image()))
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        base = "--chip esp32s3 --port %s --baud 921600 read_flash 0x10000 " % self.port
        length = os.path.getsize(os.path.join(self.set, "firmware.bin"))
        self.assertEqual(self._reads_of_app(), [base + "0x1000", base + "0x%x" % length])

    def test_old_image_other_board_refused(self):
        """An old image of another board: exit 1, nothing written."""
        r = self._run("--port", self.port, FAKE_DEVICE_IMAGE=self._device(set_builder.old_image("other-board")))
        self.assertEqual(r.returncode, 1)
        self.assertFalse(any("write_flash" in line for line in self._logged()))


if __name__ == "__main__":
    unittest.main()
