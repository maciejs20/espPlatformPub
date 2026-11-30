# Helper of test/scripts/flash_set/test_upload.py: builds a complete flash set of an ESP32-S3 16 MB OTA target in a
# directory (target.json, firmware.bin with marker and version, partitions.bin/.csv, bootloader, boot_app0, and
# flash_args + upload.sh by platform/scripts/build/flash_set.py), as copy_bins.py would.
"""Test flash set builder."""

import hashlib
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TREE = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
FLASH_PY = os.path.join(TREE, "scripts", "flash", "flash.py")
sys.path.insert(0, os.path.join(TREE, "scripts", "build"))
import flash_set  # noqa: E402

OPTIONS = ["--flash_mode", "dio", "--flash_freq", "80m", "--flash_size", "16MB"]
IMAGES = [("0x0000", "bootloader.bin"), ("0x8000", "partitions.bin"), ("0xe000", "boot_app0.bin"),
          ("0x10000", "firmware.bin")]
VERSION = "0.2.46"
CSV = b"nvs,data,nvs,0x9000,0x5000\n"


def _marker(board):
    """Returns the image marker of board (variant n16r8, chip esp32s3)."""
    return b"#FW:TOUCH-PANEL:board=%s;variant=n16r8;chip=esp32s3#" % board.encode()


def image(board="waveshare-s3-lcd43"):
    """Returns firmware bytes as built since espPlatform 0.30.0: the 0xE9 header, the marker at 0x120, the version,
    padded beyond the marker offset of old_image() (a real image is megabytes long)."""
    return b"\xe9" + b"\0" * 0x11F + _marker(board) + b"\0" + VERSION.encode() + b"\0" * 0x3000


def old_image(board="waveshare-s3-lcd43"):
    """Returns firmware bytes as built before 0.30.0: the 0xE9 header and the marker after the first 4096 bytes."""
    return b"\xe9" + b"\0" * 0x1FFF + _marker(board) + b"\0" + VERSION.encode() + b"\0"


def table():
    """Returns the 16 MB OTA binary partition table (0xC00 bytes, 0xFF padded)."""
    entries = [("nvs", 1, 2, 0x9000, 0x5000), ("otadata", 1, 0, 0xE000, 0x2000), ("app0", 0, 0x10, 0x10000, 0x500000),
               ("app1", 0, 0x11, 0x510000, 0x500000), ("storage", 1, 0x82, 0xC10000, 0x3E0000)]
    data = b"".join(struct.pack("<HBBII16sI", 0x50AA, t, s, o, z, n.encode(), 0) for n, t, s, o, z in entries)
    return data + b"\xff" * (0xC00 - len(data))


def _put(path, data):
    """Writes bytes to path."""
    with open(path, "wb") as f:
        f.write(data)


def build(out_dir, flash_py=FLASH_PY):
    """Writes the set into out_dir; flash_py is the flash.py that upload.sh refers to."""
    os.makedirs(out_dir, exist_ok=True)
    _put(os.path.join(out_dir, "bootloader.bin"), b"\xe9boot")
    _put(os.path.join(out_dir, "boot_app0.bin"), b"\x00app0")
    _put(os.path.join(out_dir, "firmware.bin"), image())
    _put(os.path.join(out_dir, "partitions.bin"), table())
    _put(os.path.join(out_dir, "partitions.csv"), CSV)
    target = {"env": "waveshare-s3-lcd43-n16r8", "board": "waveshare_s3_lcd43", "variant": "n16r8", "chip": "esp32s3",
              "flash_bytes": 16 << 20, "ota": True, "firmware_version": VERSION,
              "partitions_sha256": hashlib.sha256(CSV).hexdigest()}
    with open(os.path.join(out_dir, "target.json"), "w", encoding="utf-8") as f:
        json.dump(target, f)
    flash_set.write_flash_set(out_dir, OPTIONS, IMAGES, flash_py, target["env"], VERSION)
