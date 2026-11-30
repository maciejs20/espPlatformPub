# Pure helpers of platform/scripts/flash/flash.py: target.json and flash_args reading, firmware marker and version
# checks, flash set grammar (options line and path rules), binary partition table parsing and comparison (with the
# decision about a moved nvs/storage), asset header check and the decision whether and when an OTA run uploads
# assets.bin. No device or network access here, so platform/scripts/flash/test_flash.py tests every decision with the
# standard library only.
"""Helpers for flash.py (parsing and checks without hardware)."""

import json
import os
import re
import struct
import zlib

# Size of the partition table area read from the device (esptool read_flash 0x8000 0xC00).
PARTITION_TABLE_OFFSET = 0x8000
PARTITION_TABLE_SIZE = 0xC00
# Binary partition entry: magic 0x50AA, type, subtype, offset, size, 16-byte label, flags (ESP-IDF gen_esp32part).
_ENTRY = struct.Struct("<HBBII16sI")
_ENTRY_MAGIC = 0x50AA
# Partitions holding user data: a move of nvs requires --erase-all, a move of storage --erase-all or --move-storage.
PROTECTED = ("nvs", "storage")
# Asset image header: "PGAS" little-endian u32 then u16 format version (lib/assets/asset_image).
ASSETS_MAGIC = b"PGAS"
# Image marker (lib/web/stream_scan firmware_marker.h): "TOUCH-PANEL" from 0.3.6 (the older prefix is not read, 0.9.24).
_MARKER = re.compile(rb"#FW:TOUCH-PANEL:board=([^;#]+);variant=([^;#]+);chip=([^;#]+)#")
# Bytes of the device image the USB board check reads first: image header 0x18 + segment header 0x8 + esp_app_desc_t
# 0x100 = marker at 0x120 since espPlatform 0.30.0 (section .rodata_custom_desc); one flash sector.
MARKER_HEAD_BYTES = 0x1000


class FlashError(Exception):
    """A refused check; the message is the Polish text shown to the operator."""


def load_target(env_dir):
    """Returns the dict of <env_dir>/target.json; raises FlashError when missing or not valid JSON."""
    path = os.path.join(env_dir, "target.json")
    try:
        with open(path, encoding="utf-8") as f:
            return json.load(f)
    except OSError:
        raise FlashError("brak %s – skompiluj środowisko ponownie" % path) from None
    except ValueError as e:
        raise FlashError("błędny %s: %s" % (path, e)) from None


# Write options allowed on the first line of flash_args (esp32-cpp.md section Flash set): esptool names with '_' or '-'.
FLASH_OPTIONS = ("--flash_mode", "--flash-mode", "--flash_freq", "--flash-freq", "--flash_size", "--flash-size")
_OPTION_VALUE = re.compile(r"[A-Za-z0-9]+")
_OFFSET = re.compile(r"0x[0-9a-fA-F]+")


class SetupError(FlashError):
    """A setup problem of the run (no --port, missing port, esptool not found): flash.py exits with 2."""


def _parse_options(parts, line):
    """Returns the option list of a flash_args options line; raises FlashError on an unknown, repeated or valueless
    option or a bad value."""
    if len(parts) % 2:
        raise FlashError("opcja bez wartości w flash_args: '%s'" % line.strip())
    seen = set()
    for name, value in zip(parts[0::2], parts[1::2]):
        if name not in FLASH_OPTIONS:
            raise FlashError("nieznana opcja w flash_args: '%s'" % name)
        key = name.replace("-", "_")
        if key in seen:
            raise FlashError("powtórzona opcja w flash_args: '%s'" % name)
        if not _OPTION_VALUE.fullmatch(value):
            raise FlashError("błędna wartość opcji %s w flash_args: '%s'" % (name, value))
        seen.add(key)
    return list(parts)


def _check_image_path(name, line):
    """Raises FlashError unless name is a relative path without '..' parts and without '\\'."""
    if name.startswith("/") or "\\" in name or ".." in name.split("/"):
        raise FlashError("niedozwolona ścieżka w flash_args: '%s'" % line.strip())


def parse_flash_set(text):
    """Returns (options list, [(offset int, relative path)]) from flash_args text: an optional first line of write
    options, then '0x<hex> <path>' lines. Raises FlashError on any other line or without an image."""
    options = []
    images = []
    first = True
    for line in text.splitlines():
        parts = line.split()
        if not parts:
            continue
        if parts[0].startswith("-"):
            if not first:
                raise FlashError("opcje dozwolone tylko w pierwszym wierszu flash_args: '%s'" % line.strip())
            options = _parse_options(parts, line)
        elif len(parts) == 2 and _OFFSET.fullmatch(parts[0]):
            _check_image_path(parts[1], line)
            images.append((int(parts[0], 16), parts[1]))
        else:
            raise FlashError("błędny wiersz w flash_args: '%s'" % line.strip())
        first = False
    if not images:
        raise FlashError("flash_args nie zawiera obrazów")
    return options, images


def parse_flash_args(text):
    """Returns [(offset int, file name)] from flash_args text (the options line skipped); raises FlashError on a
    malformed line."""
    return parse_flash_set(text)[1]


def parse_marker(image):
    """Returns (board, variant, chip) from the firmware marker in the image bytes, or None without a marker."""
    m = _MARKER.search(image)
    if not m:
        return None
    return tuple(x.decode("ascii", "replace") for x in m.groups())


def marker_span(image):
    """Returns (start, end) byte offsets of the firmware marker in the image bytes, or None without a marker."""
    m = _MARKER.search(image)
    return (m.start(), m.end()) if m else None


def marker_head_problem(image):
    """Returns None when the firmware marker ends within the first MARKER_HEAD_BYTES of the image, else the English
    build error text."""
    span = marker_span(image)
    if span is None:
        return "no firmware marker in the image"
    if span[1] > MARKER_HEAD_BYTES:
        return "firmware marker at 0x%x, beyond the first %d bytes the USB board check reads" % (
            span[0], MARKER_HEAD_BYTES)
    return None


# First byte of an application image (ESP-IDF esp_image_format.h ESP_IMAGE_HEADER_MAGIC).
IMAGE_MAGIC = 0xE9


def board_check_plan(head):
    """Decides the USB board check from the first bytes read of the device app: "marker" (marker in them), "none"
    (empty or no app image: nothing to compare, no full read) or "full" (an app image without an early marker, built
    before espPlatform 0.30.0: read the whole image once)."""
    if marker_span(head) is not None:
        return "marker"
    if not head or head[0] != IMAGE_MAGIC:
        return "none"
    return "full"


# otadata (ESP-IDF esp_flash_partitions.h esp_ota_select_entry_t): two 32-byte entries, one per flash sector, each
# ota_seq u32, seq_label[20], ota_state u32, crc u32 (esp_rom_crc32_le(UINT32_MAX, &ota_seq, 4)).
OTADATA_SIZE = 0x2000
_OTA_ENTRY = struct.Struct("<I20sII")
_OTA_SECTOR = 0x1000
_OTA_SEQ_EMPTY = 0xFFFFFFFF
# ota_state values the bootloader skips (esp_ota_img_states_t ESP_OTA_IMG_INVALID, ESP_OTA_IMG_ABORTED).
_OTA_STATES_SKIPPED = (3, 4)


def _ota_seq(data, pos):
    """Returns the ota_seq of the otadata entry at pos when it is valid (full, crc, not empty, not invalid/aborted),
    else None."""
    if len(data) < pos + _OTA_ENTRY.size:
        return None
    seq, _label, state, crc = _OTA_ENTRY.unpack_from(data, pos)
    if seq == _OTA_SEQ_EMPTY or state in _OTA_STATES_SKIPPED:
        return None
    return seq if zlib.crc32(struct.pack("<I", seq), 0xFFFFFFFF) == crc else None


def active_ota_index(otadata, ota_count):
    """Returns the index of the OTA app slot the bootloader boots from otadata bytes ((highest valid seq - 1) %
    ota_count), or None without a valid entry (the bootloader then boots factory or ota_0)."""
    seqs = [s for s in (_ota_seq(otadata, 0), _ota_seq(otadata, _OTA_SECTOR)) if s is not None]
    if not seqs or ota_count < 1:
        return None
    return (max(seqs) - 1) % ota_count


def ota_apps(parts):
    """Returns [(label, entry)] of the OTA app partitions (type 0, subtype 0x10..0x1F) of a parsed table, by subtype."""
    apps = [(n, e) for n, e in parts.items() if e[0] == 0 and 0x10 <= e[1] <= 0x1F]
    return sorted(apps, key=lambda a: a[1][1])


def otadata_partition(parts):
    """Returns the entry of the otadata partition (type 1, subtype 0) of a parsed table, or None."""
    return next((e for e in parts.values() if e[0] == 1 and e[1] == 0), None)


def boot_app(parts, otadata):
    """Returns (label, entry) of the app partition the device boots: the slot otadata selects, else factory, else the
    first OTA slot; None without an app partition. otadata may be None (no otadata partition)."""
    apps = ota_apps(parts)
    index = active_ota_index(otadata, len(apps)) if otadata is not None else None
    if index is not None:
        return apps[index]
    factory = next(((n, e) for n, e in parts.items() if e[0] == 0 and e[1] == 0), None)
    return factory or (apps[0] if apps else None)


def board_mismatch(target, device_image):
    """Text naming the board/variant of the image read from the device when it differs from `target` (target.json
    of the set to flash), else None; None also without a marker on the device (an empty board or another firmware,
    nothing to compare, R10-09)."""
    marker = parse_marker(device_image)
    if marker is None:
        return None
    board, variant, _chip = marker
    if _norm(board) == _norm(target["board"]) and variant == target["variant"]:
        return None
    return ("na urządzeniu jest obraz płytki %s/%s, a zestaw jest dla %s/%s – sprawdź env; inną płytkę potwierdź "
            "--new-board" % (board, variant, target["board"], target["variant"]))


def _norm(name):
    """Normalises a board id: target.json uses '_' (<BOARD_MACRO>), the marker '-'."""
    return str(name).replace("_", "-")


def check_image(target, image):
    """Raises FlashError when the image has no marker, names another board/variant/chip, or lacks the version
    string of target.json (firmware.bin from another build)."""
    marker = parse_marker(image)
    if marker is None:
        raise FlashError("firmware.bin nie ma znacznika obrazu panelu – to nie jest obraz panelu")
    board, variant, chip = marker
    if _norm(board) != _norm(target["board"]) or variant != target["variant"] or chip != target["chip"]:
        raise FlashError("firmware.bin jest dla %s/%s (%s), a target.json opisuje %s/%s (%s)"
                         % (board, variant, chip, target["board"], target["variant"], target["chip"]))
    version = str(target["firmware_version"]).encode("ascii")
    if b"\0" + version + b"\0" not in image:
        raise FlashError("firmware.bin nie zawiera wersji %s z target.json – obraz z innej kompilacji"
                         % target["firmware_version"])


def parse_partitions(data):
    """Returns {label: (type, subtype, offset, size)} from a binary partition table; stops at the end marker."""
    parts = {}
    for pos in range(0, len(data) - _ENTRY.size + 1, _ENTRY.size):
        magic, ptype, subtype, offset, size, label, _flags = _ENTRY.unpack_from(data, pos)
        if magic != _ENTRY_MAGIC:
            break
        parts[label.rstrip(b"\0").decode("ascii", "replace")] = (ptype, subtype, offset, size)
    return parts


def diff_partitions(old, new):
    """Returns [(label, old entry or None, new entry or None)] for every partition that differs, sorted by label."""
    return [(n, old.get(n), new.get(n)) for n in sorted(set(old) | set(new)) if old.get(n) != new.get(n)]


def protected_moved(changes):
    """Returns the labels of nvs/storage that the device table holds and the change moves or drops (they need
    --erase-all); a partition new on the device (erased board) holds nothing to lose."""
    return [label for label, old, _new in changes if label in PROTECTED and old is not None]


def table_change_plan(changes, erase_all, move_storage):
    """Decides what a USB flash does about moved user-data partitions; returns the [(offset, size)] regions to erase
    before writing (the new storage when it moves with move_storage, so LittleFS formats cleanly at the first start).
    Raises FlashError when nvs moved without erase_all, or storage moved without erase_all or move_storage (its files
    would be lost unasked).  With erase_all the whole flash is erased anyway: no region."""
    if erase_all:
        return []
    moved = protected_moved(changes)
    if "nvs" in moved:
        raise FlashError("przesunięte partycje %s – wymagane --erase-all (ustawienia i pliki zostaną skasowane)"
                         % ", ".join(moved))
    if "storage" not in moved:
        return []
    if not move_storage:
        raise FlashError("przesunięta partycja storage – jej pliki przepadną: najpierw pobierz kopię ustawień, potem "
                         "--move-storage (ustawienia w nvs zostają) albo --erase-all (kasuje wszystko)")
    new = next(n for label, _old, n in changes if label == "storage")
    return [] if new is None else [(new[2], new[3])]


def check_flash_size(target, detected_bytes, env):
    """Raises FlashError when the device flash is smaller than the image needs; returns a warning text when it is
    larger (another variant fits better), else None."""
    need = int(target["flash_bytes"])
    if detected_bytes < need:
        raise FlashError("pamięć %d MB, obraz %s wymaga %d MB" % (detected_bytes >> 20, env, need >> 20))
    if detected_bytes > need:
        return "pamięć %d MB, obraz %s ma %d MB – sprawdź, czy jest wariant na większą pamięć" % (
            detected_bytes >> 20, target["variant"], need >> 20)
    return None


def check_assets(header, expected_version):
    """Raises FlashError unless the asset image header has the PGAS magic and the expected format version."""
    if header[:4] != ASSETS_MAGIC:
        raise FlashError("assets.bin nie jest obrazem assets (brak nagłówka PGAS)")
    version = struct.unpack_from("<H", header, 4)[0] if len(header) >= 6 else -1
    if version != int(expected_version):
        raise FlashError("assets.bin ma wersję %d, firmware oczekuje %s – skompiluj ponownie"
                         % (version, expected_version))


def assets_identity(data):
    """Returns (format version, content checksum as 8 lowercase hex digits) of an asset image: the u16 version at
    offset 4 and the CRC32 of the entry table at offset 16 (the panel's /api/status assets.version / checksum).
    Raises FlashError when the data is not an asset image."""
    if len(data) < 20 or data[:4] != ASSETS_MAGIC:
        raise FlashError("assets.bin nie jest obrazem assets (brak nagłówka PGAS)")
    version = struct.unpack_from("<H", data, 4)[0]
    checksum = struct.unpack_from("<I", data, 16)[0]
    return version, "%08x" % checksum


# Asset states of /api/status in which the panel uses its image (an incomplete one too: valid, other fonts).
_ASSETS_IN_USE = ("ok", "incomplete")


def assets_plan(panel, version, checksum):
    """Decides the assets upload of an OTA run from the panel's /api/status "assets" object (None when absent) and the
    set's (version, checksum): 'skip' when the panel already uses the same image; 'before' when the running firmware
    takes it now (it reports a checksum, so it has POST /api/ota/assets, and expects this format version) - upload it
    before the firmware; 'after' otherwise - upload it once the new firmware runs."""
    if panel is not None and panel.get("state") in _ASSETS_IN_USE and panel.get("version") == version \
            and panel.get("checksum") == checksum:
        return "skip"
    if panel is not None and "checksum" in panel and panel.get("version_expected") == version:
        return "before"
    return "after"


def check_not_protected(offset, length, name, parts):
    """Raises FlashError when an image written at offset overlaps nvs or storage of the partition table parts."""
    for label in PROTECTED:
        if label not in parts:
            continue
        p_off, p_size = parts[label][2], parts[label][3]
        if offset < p_off + p_size and offset + length > p_off:
            raise FlashError("%s pod 0x%x zachodzi na partycję %s – przerwano" % (name, offset, label))


def check_ota(target):
    """Raises FlashError when the variant has no OTA."""
    if not target.get("ota", False):
        raise FlashError("ten wariant nie ma OTA – wgraj przez USB")


def ota_query(force, switch):
    """The query of POST /api/ota: "?force=1" (skip the marker check), "switch=1" (agree to another product's image,
    docs/contract.md section 4.2), both joined by "&"; "" with neither."""
    parts = (["force=1"] if force else []) + (["switch=1"] if switch else [])
    return "?" + "&".join(parts) if parts else ""


def parse_flash_id(output):
    """Returns (chip, flash bytes) from esptool flash_id output: chip as in target.json ('esp32s3'), size 0 when
    esptool reports it unknown; raises FlashError when either line is missing. esptool 4 prints 'Chip is ...',
    esptool 5 'Chip type: ...'."""
    chip = re.search(r"(?:Chip is|Chip type:)\s+(ESP32[-\w]*)", output)
    size = re.search(r"Detected flash size: (\d+)MB|Detected flash size: (\w+)", output)
    if not chip or not size:
        raise FlashError("nie udało się odczytać chipu i rozmiaru pamięci z esptool flash_id")
    mb = size.group(1)
    return chip_family(chip.group(1)), int(mb) << 20 if mb else 0


# Chip families with a suffix in their esptool name; every other ESP32-* model (D0WD, D0WDQ6, U4WDH, PICO-D4, …) is the
# classic ESP32 („esp32” in target.json).
_SUFFIXED_FAMILIES = ("S2", "S3", "C2", "C3", "C5", "C6", "C61", "H2", "P4")


def chip_family(model):
    """Returns the target.json chip id of an esptool chip model: 'ESP32-S3' → 'esp32s3', 'ESP32-D0WD-V3' → 'esp32'."""
    parts = model.upper().split("-")
    if len(parts) > 1 and parts[1] in _SUFFIXED_FAMILIES:
        return "esp32" + parts[1].lower()
    return "esp32"


def check_chip(target, chip):
    """Raises FlashError when the detected chip differs from the chip of target.json."""
    if chip != target["chip"]:
        raise FlashError("na porcie jest %s, a obraz jest dla %s" % (chip, target["chip"]))


# Partition type data (1) / subtype coredump (3) of the ESP-IDF partition table.
_TYPE_DATA = 1
_SUBTYPE_COREDUMP = 3


def find_coredump(parts):
    """Returns (offset, size) of the coredump partition of a parse_partitions() result; FlashError without one."""
    for ptype, subtype, offset, size in parts.values():
        if ptype == _TYPE_DATA and subtype == _SUBTYPE_COREDUMP:
            return offset, size
    raise FlashError("w tablicy partycji urządzenia nie ma partycji coredump")


def parse_sha_mismatch(output):
    """Returns the core dump's ELF SHA prefix from an esp-coredump 'SHA256(...) != app SHA256(...)' refusal, else
    None (the ELF matched or the failure has another cause)."""
    m = re.search(r"coredump SHA256\(([0-9a-f]+)\) != app SHA256", output)
    return m.group(1) if m else None
