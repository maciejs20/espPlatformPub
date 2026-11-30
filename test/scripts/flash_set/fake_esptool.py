#!/usr/bin/env python3
# Fake esptool of test/scripts/flash_set/test_upload.py: logs its argv (one line, space-joined) to $FAKE_LOG and
# answers flash_id, read_flash and write_flash like esptool 5 from the set in $FAKE_SET; $FAKE_DEVICE_IMAGE replaces
# the image read from the application partition, otadata (0xe000) reads as erased;
# FAKE_FAIL=1 fails like a missing link (exit 2).
"""Fake esptool."""

import os
import sys


def _read_flash(args, set_dir):
    """read_flash <off> <size> <file>: the set's partitions.bin at 0x8000, erased otadata at 0xe000, else the device
    image head."""
    offset, size, out = int(args[0], 16), int(args[1], 16), args[2]
    if offset == 0xE000:
        with open(out, "wb") as f:
            f.write(b"\xff" * size)
        return
    if offset == 0x8000:
        src = os.path.join(set_dir, "partitions.bin")
    else:
        src = os.environ.get("FAKE_DEVICE_IMAGE") or os.path.join(set_dir, "firmware.bin")
    with open(src, "rb") as f:
        data = f.read()[:size]
    with open(out, "wb") as f:
        f.write(data)


def main(argv):
    """Runs the fake; returns the exit code."""
    with open(os.environ["FAKE_LOG"], "a", encoding="utf-8") as f:
        f.write(" ".join(argv) + "\n")
    if os.environ.get("FAKE_FAIL") == "1":
        print("A fatal error occurred: Failed to connect to ESP32-S3: No serial data received.")
        return 2
    cmd = next(a for a in argv if a in ("flash_id", "read_flash", "write_flash"))
    rest = argv[argv.index(cmd) + 1:]
    if cmd == "flash_id":
        print("Chip type: ESP32-S3")
        print("Detected flash size: 16MB")
    elif cmd == "read_flash":
        _read_flash(rest, os.environ["FAKE_SET"])
    else:
        print("Writing at 0x00010000... (100 %)")
        print("Hash of data verified.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
