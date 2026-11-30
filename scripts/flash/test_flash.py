# Unit tests of platform/scripts/flash/flash_lib.py (stdlib unittest): partition table parse/compare, target and image
# checks, the decision about a moved nvs/storage (--erase-all, --move-storage), OTA refusal, the assets identity and
# the OTA assets plan and query; flash.resolve_set (the set of --dir, --version, current or the highest version of
# bin/<variant>/<env>/); the board of the image on the device (--new-board) and flash_mac.sh without an env.
# Fixtures are built in code: four partition tables (16 MB OTA, a 4 MB single with another
# nvs, the KC868-A8 single-app table before 0.5.10 and its 4mb_ota.csv), two target.json and a temporary bin/ tree.
# Run: python3 platform/scripts/flash/test_flash.py
"""Tests of flash_lib."""

import json
import os
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import flash  # noqa: E402
import flash_lib  # noqa: E402
from flash_lib import FlashError  # noqa: E402


def _table(entries):
    """Returns a 0xC00-byte binary partition table of (label, type, subtype, offset, size), 0xFF padded."""
    data = b"".join(struct.pack("<HBBII16sI", 0x50AA, t, s, o, z, n.encode(), 0) for n, t, s, o, z in entries)
    return data + b"\xff" * (flash_lib.PARTITION_TABLE_SIZE - len(data))


TABLE_16MB_OTA = _table([("nvs", 1, 2, 0x9000, 0x5000), ("otadata", 1, 0, 0xE000, 0x2000),
                         ("app0", 0, 0x10, 0x10000, 0x500000), ("app1", 0, 0x11, 0x510000, 0x500000),
                         ("storage", 1, 0x82, 0xC10000, 0x3E0000)])
TABLE_4MB_SINGLE = _table([("nvs", 1, 2, 0x9000, 0x6000), ("factory", 0, 0, 0x10000, 0x300000),
                           ("storage", 1, 0x82, 0x310000, 0xF0000)])
TABLE_4MB_OTA = _table([("nvs", 1, 2, 0x9000, 0x5000), ("otadata", 1, 0, 0xE000, 0x2000),
                        ("app0", 0, 0x10, 0x10000, 0x1E0000), ("app1", 0, 0x11, 0x1F0000, 0x1E0000),
                        ("storage", 1, 0x82, 0x3D0000, 0x20000), ("coredump", 1, 3, 0x3F0000, 0x10000)])
TABLE_4MB_SINGLE_N4 = _table([("nvs", 1, 2, 0x9000, 0x5000), ("factory", 0, 0, 0x10000, 0x370000),
                              ("storage", 1, 0x82, 0x380000, 0x70000), ("coredump", 1, 3, 0x3F0000, 0x10000)])
TARGET_S3 = {"env": "waveshare-s3-lcd43-n16r8", "board": "waveshare_s3_lcd43", "variant": "n16r8",
             "chip": "esp32s3", "flash_bytes": 16 << 20, "ota": True, "firmware_version": "0.2.46"}
TARGET_N4 = {"env": "kc868a8-n4", "board": "kc868a8", "variant": "n4", "chip": "esp32",
             "flash_bytes": 4 << 20, "ota": False, "firmware_version": "0.2.47"}
MARKER_S3 = b"#FW:TOUCH-PANEL:board=waveshare-s3-lcd43;variant=n16r8;chip=esp32s3#"
# Device app images: since 0.30.0 the marker at 0x120, before it after the first 4096 B; both with the 0xE9 header.
NEW_IMAGE = b"\xe9" + b"\0" * 0x11F + MARKER_S3 + b"\x000.2.46\x00" + b"\0" * 0x2000
OLD_IMAGE = b"\xe9" + b"\0" * 0x1FFF + MARKER_S3 + b"\x000.2.46\x00" + b"\0" * 0x100
IMAGE_S3 = b"xx\x000.2.46\x00yy#FW:TOUCH-PANEL:board=waveshare-s3-lcd43;variant=n16r8;chip=esp32s3#zz"


def _otadata(seq0, seq1, state0=0xFFFFFFFF):
    """Returns 8 KB otadata with entry 0 / entry 1 holding the given sequence (None = erased), crc as ESP-IDF."""
    data = bytearray(b"\xff" * 0x2000)
    for pos, seq, state in ((0, seq0, state0), (0x1000, seq1, 0xFFFFFFFF)):
        if seq is not None:
            crc = zlib.crc32(struct.pack("<I", seq), 0xFFFFFFFF)
            data[pos:pos + 32] = struct.pack("<I20sII", seq, b"\xff" * 20, state, crc)
    return bytes(data)


class PartitionTests(unittest.TestCase):
    """Binary table parsing and the comparison that decides --erase-all."""

    def test_parse_stops_at_end_marker(self):
        """Every entry is read with offset and size; padding is not an entry."""
        parts = flash_lib.parse_partitions(TABLE_16MB_OTA)
        self.assertEqual(len(parts), 5)
        self.assertEqual(parts["app0"], (0, 0x10, 0x10000, 0x500000))

    def test_same_table_has_no_changes(self):
        """Equal tables: no change, no erase needed."""
        p = flash_lib.parse_partitions(TABLE_16MB_OTA)
        self.assertEqual(flash_lib.diff_partitions(p, p), [])

    def test_n4_vs_n16_moves_nvs_and_storage(self):
        """Layout change n16 -> n4 moves nvs and storage, so --erase-all is required."""
        changes = flash_lib.diff_partitions(flash_lib.parse_partitions(TABLE_16MB_OTA),
                                            flash_lib.parse_partitions(TABLE_4MB_SINGLE))
        self.assertEqual(sorted(flash_lib.protected_moved(changes)), ["nvs", "storage"])
        self.assertIn("factory", [c[0] for c in changes])

    def test_empty_device_table(self):
        """An erased device (all 0xFF) has no partitions: every new one is a change."""
        changes = flash_lib.diff_partitions({}, flash_lib.parse_partitions(TABLE_4MB_SINGLE))
        self.assertEqual(len(changes), 3)

    def test_kc868_ota_table_moves_only_storage(self):
        """KC868-A8 single app -> 4mb_ota.csv (0.5.10): nvs stays, storage moves, otadata and the slots are new."""
        changes = flash_lib.diff_partitions(flash_lib.parse_partitions(TABLE_4MB_SINGLE_N4),
                                            flash_lib.parse_partitions(TABLE_4MB_OTA))
        self.assertEqual(flash_lib.protected_moved(changes), ["storage"])
        self.assertEqual([c[0] for c in changes], ["app0", "app1", "factory", "otadata", "storage"])

    def test_storage_move_refused_without_consent(self):
        """A moved storage without --move-storage or --erase-all is refused (its files would be lost unasked)."""
        changes = flash_lib.diff_partitions(flash_lib.parse_partitions(TABLE_4MB_SINGLE_N4),
                                            flash_lib.parse_partitions(TABLE_4MB_OTA))
        with self.assertRaises(FlashError) as ctx:
            flash_lib.table_change_plan(changes, False, False)
        self.assertIn("--move-storage", str(ctx.exception))

    def test_storage_move_erases_new_storage(self):
        """--move-storage: the new storage region is erased, nvs untouched; --erase-all needs no region."""
        changes = flash_lib.diff_partitions(flash_lib.parse_partitions(TABLE_4MB_SINGLE_N4),
                                            flash_lib.parse_partitions(TABLE_4MB_OTA))
        self.assertEqual(flash_lib.table_change_plan(changes, False, True), [(0x3D0000, 0x20000)])
        self.assertEqual(flash_lib.table_change_plan(changes, True, False), [])
        self.assertEqual(flash_lib.table_change_plan(changes, True, True), [])

    def test_nvs_move_needs_erase_all_even_with_move_storage(self):
        """A moved nvs is refused with --move-storage too; only --erase-all allows it."""
        changes = flash_lib.diff_partitions(flash_lib.parse_partitions(TABLE_16MB_OTA),
                                            flash_lib.parse_partitions(TABLE_4MB_SINGLE))
        with self.assertRaises(FlashError) as ctx:
            flash_lib.table_change_plan(changes, False, True)
        self.assertIn("nvs", str(ctx.exception))
        self.assertEqual(flash_lib.table_change_plan(changes, True, False), [])

    def test_unchanged_protected_partitions_need_nothing(self):
        """Same nvs and storage (only app slots differ): no refusal, no region, with or without the flags."""
        changes = flash_lib.diff_partitions(flash_lib.parse_partitions(TABLE_4MB_OTA),
                                            flash_lib.parse_partitions(TABLE_4MB_OTA))
        self.assertEqual(flash_lib.table_change_plan(changes, False, False), [])
        self.assertEqual(flash_lib.table_change_plan(changes, False, True), [])

    def test_removed_storage_with_move_storage_erases_nothing(self):
        """A table without storage: --move-storage accepts it and has no region to erase."""
        old = flash_lib.parse_partitions(TABLE_4MB_OTA)
        new = {k: v for k, v in old.items() if k != "storage"}
        self.assertEqual(flash_lib.table_change_plan(flash_lib.diff_partitions(old, new), False, True), [])

    def test_image_over_nvs_refused(self):
        """An image overlapping nvs is refused; one ending exactly at its start is allowed."""
        p = flash_lib.parse_partitions(TABLE_16MB_OTA)
        with self.assertRaises(FlashError):
            flash_lib.check_not_protected(0x8000, 0x1001, "x", p)
        flash_lib.check_not_protected(0x8000, 0x1000, "x", p)


class TargetTests(unittest.TestCase):
    """target.json, marker, version, chip, flash size and OTA checks."""

    def test_load_target_fixture(self):
        """target.json is read from the env directory; a missing one is refused."""
        with tempfile.TemporaryDirectory() as d:
            with self.assertRaises(FlashError):
                flash_lib.load_target(d)
            with open(os.path.join(d, "target.json"), "w", encoding="utf-8") as f:
                json.dump(TARGET_N4, f)
            self.assertEqual(flash_lib.load_target(d)["variant"], "n4")

    def test_image_matches(self):
        """Marker with '-' matches the '_' board id of target.json, version present."""
        flash_lib.check_image(TARGET_S3, IMAGE_S3)

    def test_image_other_version_refused(self):
        """A version that is only a prefix of another string does not count."""
        with self.assertRaises(FlashError):
            flash_lib.check_image(dict(TARGET_S3, firmware_version="0.2.4"), IMAGE_S3)

    def test_image_other_variant_refused(self):
        """The marker names another variant."""
        with self.assertRaises(FlashError):
            flash_lib.check_image(dict(TARGET_S3, variant="n4"), IMAGE_S3)

    def test_image_without_marker_refused(self):
        """No marker = not a panel image."""
        with self.assertRaises(FlashError):
            flash_lib.check_image(TARGET_S3, b"\x000.2.46\x00")

    def test_ota_false_refused(self):
        """ota:false refuses OTA with the operator text; ota:true passes."""
        with self.assertRaisesRegex(FlashError, "nie ma OTA"):
            flash_lib.check_ota(TARGET_N4)
        flash_lib.check_ota(TARGET_S3)

    def test_flash_size(self):
        """Smaller flash refused, equal silent, larger warns."""
        with self.assertRaises(FlashError):
            flash_lib.check_flash_size(TARGET_S3, 8 << 20, "x")
        self.assertIsNone(flash_lib.check_flash_size(TARGET_N4, 4 << 20, "kc868a8-n4"))
        self.assertIn("16 MB", flash_lib.check_flash_size(TARGET_N4, 16 << 20, "kc868a8-n4"))

    def test_flash_id_parse_and_chip(self):
        """esptool 4 and 5 flash_id output gives the chip id of target.json and the size."""
        out = "Chip is ESP32-S3 (QFN56) (revision v0.2)\nDetected flash size: 16MB\n"
        chip, size = flash_lib.parse_flash_id(out)
        self.assertEqual((chip, size), ("esp32s3", 16 << 20))
        out5 = "Chip type:          ESP32-S3 (QFN56) (revision v0.2)\nDetected flash size: 16MB\n"
        self.assertEqual(flash_lib.parse_flash_id(out5), ("esp32s3", 16 << 20))
        flash_lib.check_chip(TARGET_S3, chip)
        with self.assertRaises(FlashError):
            flash_lib.check_chip(TARGET_N4, chip)
        with self.assertRaises(FlashError):
            flash_lib.parse_flash_id("garbage")

    def test_flash_args_and_assets(self):
        """flash_args lines parsed; bad line refused; PGAS header and version checked."""
        self.assertEqual(flash_lib.parse_flash_args("0x0 a.bin\n\n0x8000 b.bin\n"), [(0, "a.bin"), (0x8000, "b.bin")])
        with self.assertRaises(FlashError):
            flash_lib.parse_flash_args("8000 b.bin")
        flash_lib.check_assets(b"PGAS\x01\x00", "1")
        with self.assertRaises(FlashError):
            flash_lib.check_assets(b"PGAS\x02\x00", "1")
        with self.assertRaises(FlashError):
            flash_lib.check_assets(b"XXXX\x01\x00", "1")

    def test_chip_family_of_esptool_models(self):
        """Classic ESP32 models map to 'esp32', suffixed families keep their suffix (KC868: ESP32-D0WD-V3)."""
        self.assertEqual(flash_lib.chip_family("ESP32-D0WD-V3"), "esp32")
        self.assertEqual(flash_lib.chip_family("ESP32-D0WDQ6"), "esp32")
        self.assertEqual(flash_lib.chip_family("ESP32-PICO-D4"), "esp32")
        self.assertEqual(flash_lib.chip_family("ESP32-S3"), "esp32s3")
        self.assertEqual(flash_lib.chip_family("ESP32-C3"), "esp32c3")
        out = "Chip is ESP32-D0WD-V3 (revision v3.1)\nDetected flash size: 4MB\n"
        self.assertEqual(flash_lib.parse_flash_id(out), ("esp32", 4 << 20))

    def test_find_coredump_and_sha_mismatch(self):
        """The coredump partition is found by type/subtype; esp-coredump's SHA refusal gives the dump's SHA."""
        parts = {"nvs": (1, 2, 0x9000, 0x5000), "coredump": (1, 3, 0xFF0000, 0x10000), "app0": (0, 0x10, 0x10000, 1)}
        self.assertEqual(flash_lib.find_coredump(parts), (0xFF0000, 0x10000))
        with self.assertRaises(FlashError):
            flash_lib.find_coredump({"nvs": (1, 2, 0x9000, 0x5000)})
        out = "ERROR: Failed to load core dump: Invalid application image for coredump: " \
              "coredump SHA256(2358c85a3) != app SHA256(daf3e20d2)."
        self.assertEqual(flash_lib.parse_sha_mismatch(out), "2358c85a3")
        self.assertIsNone(flash_lib.parse_sha_mismatch("Crashed task handle: 0x3fcd01e8"))




def _assets(version=1, table_crc=0x1A2B3C4D):
    """Returns the 32-byte header of an asset image with `version` and the table CRC `table_crc`."""
    return b"PGAS" + struct.pack("<HHIII", version, 2, 112, 4096, table_crc) + b"\0" * 12


class AssetsOtaTests(unittest.TestCase):
    """Identity of assets.bin and the decision of flash.py --ota whether and when to upload it."""

    def test_identity(self):
        """Version and the table CRC as 8 lowercase hex digits; a short or foreign file is refused."""
        self.assertEqual(flash_lib.assets_identity(_assets(1, 0xABC)), (1, "00000abc"))
        with self.assertRaises(FlashError):
            flash_lib.assets_identity(b"XXXX" + _assets()[4:])
        with self.assertRaises(FlashError):
            flash_lib.assets_identity(_assets()[:19])

    def test_plan_skip_when_same(self):
        """The same version and checksum in use (ok or incomplete) is not uploaded again."""
        panel = {"state": "ok", "version": 1, "version_expected": 1, "checksum": "1a2b3c4d"}
        self.assertEqual(flash_lib.assets_plan(panel, 1, "1a2b3c4d"), "skip")
        panel["state"] = "incomplete"
        self.assertEqual(flash_lib.assets_plan(panel, 1, "1a2b3c4d"), "skip")

    def test_plan_before_when_panel_takes_it(self):
        """Another checksum, or the same one not in use (invalid, updating), goes before the firmware when the running
        firmware has the upload and expects this version."""
        panel = {"state": "ok", "version": 1, "version_expected": 1, "checksum": "00000001"}
        self.assertEqual(flash_lib.assets_plan(panel, 1, "1a2b3c4d"), "before")
        panel = {"state": "invalid", "version": 0, "version_expected": 1, "checksum": "1a2b3c4d"}
        self.assertEqual(flash_lib.assets_plan(panel, 1, "1a2b3c4d"), "before")
        panel = {"state": "updating", "version": 1, "version_expected": 1, "checksum": "1a2b3c4d"}
        self.assertEqual(flash_lib.assets_plan(panel, 1, "1a2b3c4d"), "before")

    def test_plan_after_when_firmware_must_change_first(self):
        """No assets object, a firmware without the upload (no checksum field) or another expected version: after."""
        self.assertEqual(flash_lib.assets_plan(None, 1, "1a2b3c4d"), "after")
        old = {"state": "ok", "version": 1, "version_expected": 1}
        self.assertEqual(flash_lib.assets_plan(old, 1, "1a2b3c4d"), "after")
        other = {"state": "ok", "version": 1, "version_expected": 1, "checksum": "00000001"}
        self.assertEqual(flash_lib.assets_plan(other, 2, "1a2b3c4d"), "after")



class OtaQueryTests(unittest.TestCase):
    """The query of POST /api/ota."""

    def test_ota_query(self):
        """No flag: no query; force, switch and both joined by "&"."""
        self.assertEqual(flash_lib.ota_query(False, False), "")
        self.assertEqual(flash_lib.ota_query(True, False), "?force=1")
        self.assertEqual(flash_lib.ota_query(False, True), "?switch=1")
        self.assertEqual(flash_lib.ota_query(True, True), "?force=1&switch=1")


class DeviceBoardTests(unittest.TestCase):
    """USB flash: no default env, the board of the image on the device (R10-09)."""

    def test_board_mismatch_same_board_none(self):
        """The device holds an image of the same board/variant: nothing to refuse."""
        self.assertIsNone(flash_lib.board_mismatch(TARGET_S3, IMAGE_S3))

    def test_board_mismatch_other_board_text(self):
        """Another board on the device names both boards and --new-board."""
        text = flash_lib.board_mismatch(dict(TARGET_S3, board="other_board"), IMAGE_S3)
        self.assertEqual(text, "na urządzeniu jest obraz płytki waveshare-s3-lcd43/n16r8, a zestaw jest dla "
                               "other_board/n16r8 – sprawdź env; inną płytkę potwierdź --new-board")

    def test_board_mismatch_no_marker_none(self):
        """An empty board or another firmware (no marker) is not refused."""
        self.assertIsNone(flash_lib.board_mismatch(TARGET_S3, b"\xff" * 64))

    def _check(self, target, new_board, image=None, otadata=None):
        """Runs flash._check_device_board on TABLE_16MB_OTA with read_flash answering `otadata` at 0xE000 (default
        erased) and the device image (default NEW_IMAGE) elsewhere; records each read as (offset, size) in
        self.reads.  Returns the printed lines joined by a space."""
        image = NEW_IMAGE if image is None else image
        otadata = b"\xff" * 0x2000 if otadata is None else otadata
        self.reads = []

        def fake_run(cmd, _dry, capture=False):
            offset, size = int(cmd[-3], 16), int(cmd[-2], 16)
            self.reads.append((offset, size))
            with open(cmd[-1], "wb") as f:
                f.write((otadata if offset == 0xE000 else image)[:size])
        args = mock.Mock(dry_run=False, new_board=new_board)
        device = flash_lib.parse_partitions(TABLE_16MB_OTA)
        with mock.patch.object(flash, "_run", fake_run), mock.patch("builtins.print") as out:
            flash._check_device_board(["esptool"], device, target, len(image), args)
        return " ".join(str(c.args[0]) for c in out.call_args_list)

    def test_device_other_board_refused(self):
        """A marker of another board on the device refuses the flash without --new-board."""
        with self.assertRaisesRegex(FlashError, "--new-board"):
            self._check(dict(TARGET_S3, board="other_board"), False)

    def test_device_other_board_with_new_board(self):
        """--new-board lets the flash go on with a note."""
        self.assertIn("(potwierdzone)", self._check(dict(TARGET_S3, board="other_board"), True))

    def test_device_same_board_ok(self):
        """The same board passes."""
        self.assertEqual(self._check(TARGET_S3, False), "płytka (app0): znacznik w pierwszych 4096 B obrazu na "
                         "urządzeniu ok: płytka obrazu na urządzeniu")

    def test_device_new_image_one_short_read(self):
        """An image of 0.30.0 or later: otadata, then one read of 4096 B of the app."""
        self._check(TARGET_S3, False)
        self.assertEqual(self.reads, [(0xE000, 0x2000), (0x10000, 0x1000)])

    def test_device_old_image_reads_whole_once(self):
        """An app image with the marker after 4096 B: the head, then the whole image once, path line named."""
        out = self._check(TARGET_S3, False, OLD_IMAGE)
        self.assertEqual(self.reads, [(0xE000, 0x2000), (0x10000, 0x1000), (0x10000, len(OLD_IMAGE))])
        self.assertEqual(out, "płytka (app0): brak znacznika w pierwszych 4096 B (starsze firmware) – czytam cały "
                              "obraz ok: płytka obrazu na urządzeniu")

    def test_device_old_image_other_board_refused(self):
        """An old image of another board is still refused after the full read."""
        with self.assertRaisesRegex(FlashError, "--new-board"):
            self._check(dict(TARGET_S3, board="other_board"), False, OLD_IMAGE)

    def test_device_erased_one_read(self):
        """An erased app (0xFF): one short read, nothing to compare."""
        out = self._check(TARGET_S3, False, b"\xff" * 0x2000)
        self.assertEqual(self.reads, [(0xE000, 0x2000), (0x10000, 0x1000)])
        self.assertEqual(out, "płytka (app0): brak obrazu aplikacji na urządzeniu – nie ma czego porównać ok: płytka "
                              "obrazu na urządzeniu")

    def test_device_boots_ota_1_checks_app1(self):
        """otadata selecting ota_1 makes the check read app1."""
        out = self._check(TARGET_S3, False, otadata=_otadata(2, None))
        self.assertEqual(self.reads, [(0xE000, 0x2000), (0x510000, 0x1000)])
        self.assertTrue(out.startswith("płytka (app1): znacznik"))

    def test_device_without_otadata_reads_factory(self):
        """A single-app table: no otadata read, the factory app is checked."""
        self.reads = []

        def fake_run(cmd, _dry, capture=False):
            self.reads.append((int(cmd[-3], 16), int(cmd[-2], 16)))
            with open(cmd[-1], "wb") as f:
                f.write(NEW_IMAGE)
        args = mock.Mock(dry_run=False, new_board=False)
        with mock.patch.object(flash, "_run", fake_run), mock.patch("builtins.print"):
            flash._check_device_board(["esptool"], flash_lib.parse_partitions(TABLE_4MB_SINGLE), TARGET_S3, 100, args)
        self.assertEqual(self.reads, [(0x10000, 0x1000)])


class BoardCheckPlanTests(unittest.TestCase):
    """The decision after the first 4096 B of the device app."""

    def test_marker(self):
        """A marker in the head: marker."""
        self.assertEqual(flash_lib.board_check_plan(NEW_IMAGE[:0x1000]), "marker")

    def test_none_erased(self):
        """Erased flash (no 0xE9): none."""
        self.assertEqual(flash_lib.board_check_plan(b"\xff" * 0x1000), "none")

    def test_none_empty(self):
        """Nothing read: none."""
        self.assertEqual(flash_lib.board_check_plan(b""), "none")

    def test_full_old_image(self):
        """An app image without an early marker: full."""
        self.assertEqual(flash_lib.board_check_plan(OLD_IMAGE[:0x1000]), "full")

    def test_marker_cut_at_boundary_full(self):
        """A marker crossing byte 4096 is not seen in the head: full."""
        head = (b"\xe9" + b"\0" * (0x1000 - 11) + MARKER_S3)[:0x1000]
        self.assertEqual(flash_lib.board_check_plan(head), "full")


class OtadataTests(unittest.TestCase):
    """The app slot the bootloader boots, from otadata (ESP-IDF esp_ota_select_entry_t)."""

    def test_empty_otadata_none(self):
        """Erased otadata: no valid entry."""
        self.assertIsNone(flash_lib.active_ota_index(b"\xff" * 0x2000, 2))

    def test_one_valid_entry(self):
        """One valid entry: its slot, (seq - 1) % count."""
        self.assertEqual(flash_lib.active_ota_index(_otadata(None, 2), 2), 1)
        self.assertEqual(flash_lib.active_ota_index(_otadata(3, None), 2), 0)

    def test_both_valid_highest_wins(self):
        """Both valid: the higher sequence."""
        self.assertEqual(flash_lib.active_ota_index(_otadata(5, 4), 2), 0)
        self.assertEqual(flash_lib.active_ota_index(_otadata(5, 6), 2), 1)

    def test_bad_crc_ignored(self):
        """An entry with a wrong crc is not valid."""
        data = bytearray(_otadata(5, 2))
        data[28] ^= 1
        self.assertEqual(flash_lib.active_ota_index(bytes(data), 2), 1)

    def test_seq_wrap(self):
        """The largest valid sequence below the empty value still maps by modulo."""
        self.assertEqual(flash_lib.active_ota_index(_otadata(0xFFFFFFFE, 1), 2), 1)

    def test_invalid_state_ignored(self):
        """An entry marked invalid (ota_state 3) is skipped as the bootloader does."""
        self.assertEqual(flash_lib.active_ota_index(_otadata(5, 2, state0=3), 2), 1)

    def test_boot_app_fallbacks(self):
        """No valid entry: ota_0 (app0); factory when the table has one."""
        parts = flash_lib.parse_partitions(TABLE_16MB_OTA)
        self.assertEqual(flash_lib.boot_app(parts, None)[0], "app0")
        self.assertEqual(flash_lib.boot_app(flash_lib.parse_partitions(TABLE_4MB_SINGLE), None)[0], "factory")
        self.assertIsNone(flash_lib.boot_app({}, None))

    def test_flash_mac_without_env_exit_2(self):
        """flash_mac.sh without env and without --dir prints the usage and exits 2 (no default board)."""
        script = os.path.join(os.path.dirname(os.path.abspath(__file__)), "flash_mac.sh")
        res = subprocess.run(["bash", script, "--port", "/dev/null"], capture_output=True, text=True, timeout=30)
        self.assertEqual(res.returncode, 2)
        self.assertIn("podaj środowisko", res.stderr)


class MarkerHeadTests(unittest.TestCase):
    """The build check that the marker lies within the bytes the USB board check reads (since 0.30.0)."""

    MARKER = b"#FW:TOUCH-PANEL:board=b;variant=v;chip=c#"

    def test_span_exact(self):
        """The span is the start and end offset of the marker."""
        self.assertEqual(flash_lib.marker_span(b"\0" * 0x120 + self.MARKER + b"\0"),
                         (0x120, 0x120 + len(self.MARKER)))

    def test_span_none_without_marker(self):
        """No marker: no span."""
        self.assertIsNone(flash_lib.marker_span(b"\xff" * 64))

    def test_marker_ending_at_4096_ok(self):
        """A marker ending exactly at byte 4096 is within the head."""
        self.assertIsNone(flash_lib.marker_head_problem(b"\0" * (4096 - len(self.MARKER)) + self.MARKER))

    def test_marker_ending_at_4097_text(self):
        """A marker ending one byte later is refused with its offset."""
        start = 4097 - len(self.MARKER)
        self.assertEqual(flash_lib.marker_head_problem(b"\0" * start + self.MARKER),
                         "firmware marker at 0x%x, beyond the first 4096 bytes the USB board check reads" % start)

    def test_missing_marker_text(self):
        """No marker at all is refused."""
        self.assertEqual(flash_lib.marker_head_problem(b"\0" * 64), "no firmware marker in the image")


class SetResolutionTests(unittest.TestCase):
    """flash.resolve_set in a temporary project root (variant fixed to "full", the spec is not read here)."""

    def setUp(self):
        """Temporary root with bin/full/env-x/{0.5.9,0.5.10}/ as the working directory; variant_of_env patched."""
        self.cwd = os.getcwd()
        self.tmp = tempfile.TemporaryDirectory()
        self.env_dir = os.path.join(self.tmp.name, "bin", "full", "env-x")
        for v in ("0.5.9", "0.5.10"):
            os.makedirs(os.path.join(self.env_dir, v))
        os.chdir(self.tmp.name)
        patcher = mock.patch.object(flash.bin_layout, "variant_of_env", return_value="full")
        patcher.start()
        self.addCleanup(patcher.stop)

    def tearDown(self):
        """Back to the original working directory; removes the temporary tree."""
        os.chdir(self.cwd)
        self.tmp.cleanup()

    def test_highest_without_link(self):
        """No version, no current link: the highest version (0.5.10, not the string-highest 0.5.9)."""
        self.assertEqual(flash.resolve_set("env-x"), os.path.join(self.tmp.name, "bin", "full", "env-x", "0.5.10"))

    def test_current_link(self):
        """No version: the current link wins over the highest directory."""
        os.symlink("0.5.9", os.path.join(self.env_dir, "current"))
        self.assertTrue(flash.resolve_set("env-x").endswith(os.path.join("env-x", "0.5.9")))

    def test_explicit_version(self):
        """--version picks that set; a version not built is refused."""
        self.assertTrue(flash.resolve_set("env-x", "0.5.9").endswith("0.5.9"))
        with self.assertRaises(FlashError):
            flash.resolve_set("env-x", "0.4.0")

    def test_dir(self):
        """--dir is used as given; together with --version it is refused."""
        self.assertEqual(flash.resolve_set(None, None, "some/set"), "some/set")
        with self.assertRaises(FlashError):
            flash.resolve_set("env-x", "0.5.9", "some/set")


class FlashSetGrammarTests(unittest.TestCase):
    """flash_args of a flash set: optional options first line, then image lines with relative paths."""

    def _refused(self, text):
        """Asserts that parse_flash_set refuses text."""
        with self.assertRaises(FlashError):
            flash_lib.parse_flash_set(text)

    def test_flash_set_options_first_line(self):
        """The first line gives the write options; images follow."""
        text = "--flash_mode dio --flash_freq 80m --flash_size 16MB\n0x0 bootloader.bin\n0x10000 firmware.bin\n"
        self.assertEqual(flash_lib.parse_flash_set(text),
                         (["--flash_mode", "dio", "--flash_freq", "80m", "--flash_size", "16MB"],
                          [(0, "bootloader.bin"), (0x10000, "firmware.bin")]))

    def test_flash_set_dashed_options(self):
        """The esptool 5 names with '-' are accepted as written."""
        text = "--flash-mode dio --flash-freq 80m --flash-size 16MB\n0x0 b.bin\n"
        self.assertEqual(flash_lib.parse_flash_set(text)[0],
                         ["--flash-mode", "dio", "--flash-freq", "80m", "--flash-size", "16MB"])

    def test_flash_set_options_not_first_refused(self):
        """Options after an image line are refused."""
        self._refused("0x0 b.bin\n--flash_mode dio\n")

    def test_flash_set_unknown_option_refused(self):
        """Only the three write options are allowed."""
        self._refused("--baud 921600\n0x0 b.bin\n")

    def test_flash_set_bad_value_refused(self):
        """A value with other characters than letters and digits is refused."""
        self._refused("--flash_mode dio;x\n0x0 b.bin\n")

    def test_flash_set_repeated_option_refused(self):
        """An option given twice (also in both spellings) is refused."""
        self._refused("--flash_mode dio --flash-mode qio\n0x0 b.bin\n")

    def test_flash_set_option_without_value_refused(self):
        """An option without a value is refused."""
        self._refused("--flash_mode dio --flash_size\n0x0 b.bin\n")

    def test_flash_set_absolute_path_refused(self):
        """An absolute image path is refused."""
        self._refused("0x0 /tmp/b.bin\n")

    def test_flash_set_dotdot_refused(self):
        """A '..' path part is refused."""
        self._refused("0x0 sub/../../b.bin\n")

    def test_flash_set_subdir_ok(self):
        """A relative path into a sub-directory is allowed."""
        self.assertEqual(flash_lib.parse_flash_set("0x0 boot/b.bin\n"), ([], [(0, "boot/b.bin")]))

    def test_flash_args_skips_options(self):
        """parse_flash_args returns only the images of a set with an options line."""
        self.assertEqual(flash_lib.parse_flash_args("--flash_mode dio\n0x8000 partitions.bin\n"),
                         [(0x8000, "partitions.bin")])

    def test_new_protected_partition_needs_nothing(self):
        """An erased device has no nvs/storage to lose: no --erase-all, no region to erase."""
        changes = flash_lib.diff_partitions({}, flash_lib.parse_partitions(TABLE_16MB_OTA))
        self.assertEqual(flash_lib.table_change_plan(changes, False, False), [])


def _exe(path):
    """Creates an executable file at path (directories included) and returns path."""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write("#!/bin/sh\n")
    os.chmod(path, 0o755)
    return path


class EsptoolAndExitTests(unittest.TestCase):
    """flash._esptool lookup order, _run streaming and the exit codes of main."""

    def setUp(self):
        """Temporary directory for fake cores and PATH entries; the Homebrew place made absent."""
        self.tmp = tempfile.TemporaryDirectory()
        patcher = mock.patch.object(flash, "ESPTOOL_HOMEBREW", os.path.join(self.tmp.name, "none", "esptool"))
        patcher.start()
        self.addCleanup(patcher.stop)

    def tearDown(self):
        """Removes the temporary directory."""
        self.tmp.cleanup()

    def test_esptool_product_core_first(self):
        """The esptool of the product's PlatformIO core wins over one on PATH."""
        core = os.path.join(self.tmp.name, "core")
        tool = _exe(os.path.join(core, "penv", "bin", "esptool"))
        _exe(os.path.join(self.tmp.name, "bin", "esptool"))
        env = {"PLATFORMIO_CORE_DIR": core, "PATH": os.path.join(self.tmp.name, "bin")}
        self.assertEqual(flash._esptool(env), [tool])

    def test_esptool_path_fallback(self):
        """Without esptool in the core, esptool.py on PATH is used."""
        tool = _exe(os.path.join(self.tmp.name, "bin", "esptool.py"))
        env = {"PLATFORMIO_CORE_DIR": os.path.join(self.tmp.name, "core"), "PATH": os.path.join(self.tmp.name, "bin")}
        self.assertEqual(flash._esptool(env), [tool])

    def test_esptool_missing_setup_error(self):
        """No esptool anywhere: SetupError (exit 2)."""
        env = {"PLATFORMIO_CORE_DIR": os.path.join(self.tmp.name, "core"), "PATH": os.path.join(self.tmp.name, "x")}
        with self.assertRaises(flash_lib.SetupError):
            flash._esptool(env)

    def test_esptool_never_home_platformio(self):
        """The IDE's ~/.platformio is never searched, even when it holds esptool."""
        home = os.path.join(self.tmp.name, "home")
        _exe(os.path.join(home, ".platformio", "penv", "bin", "esptool"))
        _exe(os.path.join(home, ".platformio", "packages", "tool-esptoolpy", "esptool.py"))
        env = {"HOME": home, "PATH": os.path.join(self.tmp.name, "x")}
        with mock.patch.dict(os.environ, {"HOME": home}), \
                mock.patch.object(flash.device_http, "_project_config", return_value=None):
            with self.assertRaises(flash_lib.SetupError):
                flash._esptool(env)

    def test_run_capture_streams_and_keeps_output_on_failure(self):
        """Captured output is printed line by line and returned; a failure still printed it first."""
        cmd = [sys.executable, "-c", "print('Chip type: ESP32-S3'); print('A fatal error occurred: x'); exit(2)"]
        with mock.patch("builtins.print") as out:
            with self.assertRaises(FlashError):
                flash._run(cmd, False, capture=True)
        printed = [c.args[0] for c in out.call_args_list]
        self.assertEqual(printed[1:], ["Chip type: ESP32-S3\n", "A fatal error occurred: x\n"])
        ok = [sys.executable, "-c", "print('one')"]
        with mock.patch("builtins.print"):
            self.assertEqual(flash._run(ok, False, capture=True), "one\n")

    def _main(self, argv):
        """Runs flash.main with argv; returns (exit code, stdout lines, stderr text)."""
        import contextlib
        import io
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = flash.main(argv)
        return code, out.getvalue().splitlines(), err.getvalue()

    def test_main_no_port_exit_2(self):
        """USB without --port is a setup error: exit 2, the reason on stdout."""
        code, out, err = self._main(["--dir", self.tmp.name])
        self.assertEqual((code, out[-1], err), (2, "Błąd: podaj --port", ""))

    def test_main_refusal_on_stdout_exit_1(self):
        """A refused set (no target.json) exits 1 with the reason on stdout."""
        port = _exe(os.path.join(self.tmp.name, "port"))
        code, out, err = self._main(["--dir", self.tmp.name, "--port", port])
        self.assertEqual((code, err), (1, ""))
        self.assertEqual(out[-1], "Błąd: brak %s – skompiluj środowisko ponownie"
                         % os.path.join(self.tmp.name, "target.json"))


if __name__ == "__main__":
    unittest.main()
