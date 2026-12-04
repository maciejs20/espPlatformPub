# PlatformIO post script: copies the finished images to <project>/bin and builds the asset image.
#
# The build runs in a local directory (workspace_dir of platformio_local.ini) because SCons loses temporary files
# on a network share. After the firmware .bin is linked this script writes the set of the env to
# bin/<variant>/<env>/<version>/ (layout: platform/scripts/build/bin_layout.py, which also places an env with
# custom_bin_path in its board.ini; variant lite/full from the board spec, version
# of the first CHANGELOG.md header; a rebuild of the same version overwrites only its own directory):
#  - firmware.bin – for the web update (Serwis -> Aktualizacja firmware) or platform/scripts/flash/ota_upload.py,
#  - the USB set (bootloader, partition table, boot_app0 on OTA tables, firmware) and assets.bin – the asset image of
#    the "assets" partition built by scripts/build/build_assets.py from assets/gen (D-47, 0.1.265), only when the
#    board has the "assets" feature,
#  - partitions.csv, assets_version and the flash set files of platform/scripts/build/flash_set.py
#    (esp32-cpp.md section Flash set, docs/contract.md section 1): flash_args (first line the write options flash
#    mode/frequency/size of this env as pioarduino uses them, then "<offset> <file>"), upload.sh (runs
#    platform/scripts/flash/flash.py on its own set: `upload.sh --port <dev>`) and FLASH_USB.txt matching the set
#    content (the custom_flash_note of the env's board.ini first, the assets paragraph only with assets); the build
#    fails when the written set is not complete,
#  - firmware.elf – for decoding memory dumps (esp-coredump), also copied with `commit` to bin/elf/<the set's path
#    below bin/>/ (bin_layout.archive_elf), which the retention never removes,
#  - target.json – env, board, variant, chip, flash/PSRAM size, OTA, offsets, firmware version, table hash.
# Afterwards it points bin/<variant>/<env>/current and CURRENT.txt at the highest version present (never back to an
# older one rebuilt later); it never reads `current` itself. Then it removes old version sets of that env directory
# (bin_layout.prune: keeps the 3 newest, `current` and versions in keep.txt; PLATFORM_BIN_KEEP_ALL=1 skips it).
# A version directory holds the source commit in `commit` (bin_layout.COMMIT_FILE, Z-855): the build fails when the
# directory exists with another commit (bump the version or remove the dir); a directory without the file (before
# Z-855) is overwritten and gets one. It also holds the commit of the shared tree in `platform_commit` and in
# target.json (bin_layout.PLATFORM_COMMIT_FILE): a set of another tree commit is refused the same way.
# It fails the build when firmware.bin does not fit the app partition or the asset image does not fit "assets"
# (sizes from the partition table of this env).

import hashlib
import json
import os
import shutil
import sys

Import("env")  # noqa: F821 – provided by PlatformIO (SCons)

PROJECT_DIR = env.subst("$PROJECT_DIR")  # noqa: F821
sys.path.insert(0, os.path.join(PROJECT_DIR, "scripts", "build"))
import project_config  # noqa: E402 (names the shared scripts and the asset builder)
from gen_common import changelog_version  # noqa: E402

import bin_layout  # noqa: E402
import board_features  # noqa: E402
import flash_set  # noqa: E402
import flash_lib  # noqa: E402 (on sys.path through flash_set)

# Taken while this script loads: SCons restores sys.path before the post action runs.
build_assets = project_config.asset_builder()


def _copy_into(out_dir, src, name=None):
    """Copies `src` into `out_dir` under `name` (default: its own name); returns the file name."""
    os.makedirs(out_dir, exist_ok=True)
    name = name or os.path.basename(src)
    dst = os.path.join(out_dir, name)
    shutil.copyfile(src, dst)
    print("[copy-bins] %s -> %s" % (src, dst))
    return name


def _partition_csv():
    """Absolute path of the partition table of this env (board_build.partitions)."""
    return os.path.join(PROJECT_DIR, env.GetProjectOption("board_build.partitions"))  # noqa: F821


def _partitions(csv_path):
    """Rows (name, type, subtype, offset, size) of a partition CSV."""
    rows = []
    with open(csv_path, encoding="utf-8") as f:
        for line in f:
            cols = [c.strip() for c in line.split("#", 1)[0].split(",")]
            if len(cols) >= 5 and cols[0]:
                rows.append((cols[0], cols[1], cols[2], int(cols[3], 0), int(cols[4], 0)))
    return rows


def _check_app_size(image_path, rows):
    """Stops the build when the firmware image is larger than the smallest app partition of the table."""
    sizes = [r[4] for r in rows if r[1] == "app"]
    size = os.path.getsize(image_path)
    if not sizes or size > min(sizes):
        sys.stderr.write("[copy-bins] error: firmware %d B does not fit the app partition (%s B)\n"
                         % (size, min(sizes) if sizes else "none"))
        env.Exit(1)  # noqa: F821
    print("[copy-bins] firmware %d B of %d B app partition" % (size, min(sizes)))


def _check_marker_head(image_path):
    """Stops the build when the firmware marker is missing or not within the first bytes the USB board check of
    flash.py reads (flash_lib.MARKER_HEAD_BYTES); prints its offset otherwise."""
    with open(image_path, "rb") as f:
        image = f.read()
    problem = flash_lib.marker_head_problem(image)
    if problem:
        sys.stderr.write("[copy-bins] error: %s\n" % problem)
        env.Exit(1)  # noqa: F821
    print("[copy-bins] firmware marker at 0x%x (USB board check reads %d B)"
          % (flash_lib.marker_span(image)[0], flash_lib.MARKER_HEAD_BYTES))


def _flash_options():
    """The write options of flash_args: the flash mode, frequency and size pioarduino puts into the image headers and
    uses for `pio upload`, so a set write equals a PlatformIO upload. Fails the build on an empty or invalid value."""
    values = (("--flash_mode", env.subst("${__get_board_flash_mode(__env__)}")),  # noqa: F821
              ("--flash_freq", env.subst("${__get_board_f_image(__env__)}")),  # noqa: F821
              ("--flash_size", str(env.BoardConfig().get("upload.flash_size", ""))))  # noqa: F821
    options = []
    for name, value in values:
        if not value.isalnum() or not value.isascii():
            sys.stderr.write("[copy-bins] error: flash option %s has no valid value (%r)\n" % (name, value))
            env.Exit(1)  # noqa: F821
        options += [name, value]
    return options


def _write_flash_files(out_dir, images, flash_cmd, with_assets):
    """Writes the flash set files of out_dir: flash_args with the write options line, upload.sh (flash_set.py) and
    FLASH_USB.txt (the board note custom_flash_note of the env first, when its board.ini has one)."""
    options = _flash_options()
    flash_py = os.path.join(os.path.dirname(os.path.abspath(bin_layout.__file__)), "..", "flash", "flash.py")
    try:
        flash_set.write_flash_set(out_dir, options, images, os.path.normpath(flash_py),
                                  env.subst("$PIOENV"), _firmware_version())  # noqa: F821
    except flash_set.SetError as exc:
        sys.stderr.write("[copy-bins] error: %s\n" % exc)
        env.Exit(1)  # noqa: F821
        return
    rel = os.path.relpath(out_dir, PROJECT_DIR).replace(os.sep, "/")
    note = env.GetProjectOption("custom_flash_note", "")  # noqa: F821
    text = flash_set.flash_usb_text(rel, env.BoardConfig().get("build.mcu"), options, images, flash_cmd,  # noqa: F821
                                    with_assets, note)
    flash_set.write_file(os.path.join(out_dir, flash_set.FLASH_USB), text)
    print("[copy-bins] flash set (flash_args, upload.sh, FLASH_USB.txt) -> %s/" % rel)


def _check_flash_set(out_dir):
    """Fails the build when the written set is not a complete flash set (flash_set.check_set)."""
    problems = flash_set.check_set(out_dir)
    for text in problems:
        sys.stderr.write("[copy-bins] error: flash set %s: %s\n" % (out_dir, text))
    if problems:
        env.Exit(1)  # noqa: F821


def _firmware_version():
    """Version of the first CHANGELOG.md header (the firmware version, project rules; the one parser of
    gen_common, which stops the build without a header)."""
    return changelog_version(PROJECT_DIR)


def _target_json(out_dir, csv_path, rows, images, platform_sha):
    """Writes <out_dir>/target.json describing the target of this build."""
    flags = board_features.project_flags(env)  # noqa: F821
    board = board_features.flag_value(flags, project_config.BOARD_MACRO)
    variant = board_features.flag_value(flags, project_config.VARIANT_MACRO)
    spec = board_features.parse_variants(PROJECT_DIR, board).get(variant, {})
    bootloader = next((off for off, name in images if name == "bootloader.bin"), None)
    with open(csv_path, "rb") as f:
        digest = hashlib.sha256(f.read()).hexdigest()
    data = {
        "env": env.subst("$PIOENV"),  # noqa: F821
        "board": board,
        "variant": variant,
        "chip": env.BoardConfig().get("build.mcu"),  # noqa: F821
        "flash_bytes": spec.get("flash_bytes"),
        "psram_bytes": spec.get("psram_bytes"),
        "ota": any(r[1] == "data" and r[2] == "ota" for r in rows),
        "bootloader_offset": bootloader,
        "app_offset": env.subst("$ESP32_APP_OFFSET"),  # noqa: F821
        "firmware_version": _firmware_version(),
        "partitions_sha256": digest,
        "platform_commit": platform_sha,
    }
    with open(os.path.join(out_dir, "target.json"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(data, f, indent=2)
        f.write("\n")


def _write_set(out_dir, target, csv_path, rows, with_assets, flash_cmd):
    """Writes the whole image set of this build into `out_dir`; returns the (offset, file) list."""
    ota = any(r[1] == "data" and r[2] == "ota" for r in rows)
    images = []
    for offset, path in env.get("FLASH_EXTRA_IMAGES", []):  # noqa: F821
        name = os.path.basename(env.subst(path))  # noqa: F821
        # boot_app0 selects the OTA slot; a table without otadata does not use it.
        if name == "boot_app0.bin" and not ota:
            continue
        images.append((env.subst(offset), _copy_into(out_dir, env.subst(path))))  # noqa: F821
    for t in target:
        app_offset = env.subst("$ESP32_APP_OFFSET")  # noqa: F821
        images.append((app_offset, _copy_into(out_dir, t.get_abspath(), "firmware.bin")))
    if with_assets:
        # The asset image is rebuilt on every build so the set always matches this firmware.
        try:
            offset, _, _ = build_assets.build(PROJECT_DIR, os.path.join(out_dir, "assets.bin"), csv_path)
        except (build_assets.AssetError, OSError) as exc:
            sys.stderr.write("[copy-bins] error: asset image: %s\n" % exc)
            env.Exit(1)  # noqa: F821
            return images
        images.append(("0x%x" % offset, "assets.bin"))
        with open(os.path.join(out_dir, "assets_version"), "w", encoding="utf-8", newline="\n") as f:
            f.write("%d\n" % build_assets.VERSION)
    # flash_mac.sh checks the offsets and the protected partitions against the table of this very build.
    shutil.copyfile(csv_path, os.path.join(out_dir, "partitions.csv"))
    elf = env.subst("$BUILD_DIR/${PROGNAME}.elf")  # noqa: F821
    if os.path.exists(elf):
        _copy_into(out_dir, elf, "firmware.elf")
    _write_flash_files(out_dir, images, flash_cmd, with_assets)
    return images


def _guard_commit(out_dir):
    """(source commit, shared tree commit) of this build when it may write `out_dir` (Z-855); None after failing the
    build (git missing, or the directory holds images of another commit)."""
    try:
        commit = bin_layout.source_commit(PROJECT_DIR)
        platform_sha = bin_layout.platform_commit()
    except bin_layout.LayoutError as exc:
        sys.stderr.write("copy_bins: %s\n" % exc)
        env.Exit(2)  # noqa: F821
        return None
    problem = bin_layout.overwrite_problem(os.path.relpath(out_dir, PROJECT_DIR).replace(os.sep, "/"), commit,
                                           platform_sha)
    if problem is not None:
        sys.stderr.write("copy_bins: %s\n" % problem)
        env.Exit(1)  # noqa: F821
        return None
    return commit, platform_sha


def _set_paths(env):
    """(env directory, version set directory, with_assets) of the env being built; raises LayoutError or SpecError."""
    flags = board_features.project_flags(env)
    board = board_features.flag_value(flags, project_config.BOARD_MACRO)
    panel_variant = board_features.flag_value(flags, project_config.VARIANT_MACRO)
    variant = bin_layout.variant_of_board(PROJECT_DIR, board, panel_variant)
    with_assets = board_features.parse_features(PROJECT_DIR, board, variant).get("assets", False)
    env_dir = bin_layout.env_root(PROJECT_DIR, env.subst("$PIOENV"), variant)
    return env_dir, os.path.join(env_dir, _firmware_version()), with_assets


def _set_missing(env):
    """True when the version set of this build or its ELF archive entry is missing (deleted by hand), so the post
    action must run although the firmware is up to date (Z-998 of a product: a deleted set was not written again
    without a relink). Errors leave the decision to the build (False)."""
    try:
        _env_dir, out_dir, _assets = _set_paths(env)
    except (bin_layout.LayoutError, board_features.SpecError):
        return False
    set_ok = os.path.isfile(os.path.join(out_dir, "firmware.bin"))
    elf_ok = os.path.isfile(os.path.join(bin_layout.elf_archive_dir(PROJECT_DIR, out_dir), "firmware.elf"))
    return not (set_ok and elf_ok)


def _copy_firmware(target, source, env):
    """Post action of the firmware .bin: writes bin/<variant>/<env>/<version>/ (bin/<variant>/<custom_bin_path>/... for
    an env with that board.ini option, bin_layout.env_root) and updates current/CURRENT.txt of that env directory to
    the highest version present."""
    env_name = env.subst("$PIOENV")
    csv_path = _partition_csv()
    rows = _partitions(csv_path)
    for t in target:
        _check_app_size(t.get_abspath(), rows)
        _check_marker_head(t.get_abspath())
    try:
        env_dir, out_dir, with_assets = _set_paths(env)
    except (bin_layout.LayoutError, board_features.SpecError) as exc:
        sys.stderr.write("[copy-bins] error: %s\n" % exc)
        env.Exit(1)
        return
    version = _firmware_version()
    commits = _guard_commit(out_dir)
    if commits is None:
        return
    commit, platform_sha = commits
    images = _write_set(out_dir, target, csv_path, rows, with_assets,
                        "bash platform/scripts/flash/flash_mac.sh %s --version %s" % (env_name, version))
    _target_json(out_dir, csv_path, rows, images, platform_sha)
    _check_flash_set(out_dir)
    bin_layout.write_commit(out_dir, commit)
    bin_layout.write_platform_commit(out_dir, platform_sha)
    _archive_elf(out_dir)
    current = bin_layout.update_current(env_dir)
    print("[copy-bins] %s/current -> %s" % (os.path.relpath(env_dir, PROJECT_DIR).replace(os.sep, "/"), current))
    _prune(env_dir)


def _archive_elf(out_dir):
    """Copies the set's firmware.elf and commit to bin/elf/ (bin_layout.archive_elf, outside the retention) and names
    the directory; a refusal or a failed copy is a warning and never fails the build."""
    try:
        archived, warning = bin_layout.archive_elf(PROJECT_DIR, out_dir)
    except OSError as exc:
        archived, warning = None, "ELF not archived: %s" % exc
    if warning is not None:
        sys.stderr.write("[copy-bins] warning: %s\n" % warning)
    else:
        print("[copy-bins] ELF archived in %s" % os.path.relpath(archived, PROJECT_DIR).replace(os.sep, "/"))


def _prune(env_dir):
    """Removes old version sets of `env_dir` (bin_layout.prune, retention rule) and lists them; a failed removal is
    a warning and never fails the build. PLATFORM_BIN_KEEP_ALL=1 skips it."""
    if bin_layout.keep_all():
        print("[copy-bins] %s=1: old versions kept" % bin_layout.KEEP_ALL_ENV)
        return
    removed, warnings = bin_layout.prune(env_dir)
    for path in removed:
        print("[copy-bins] removed %s" % os.path.relpath(path, PROJECT_DIR).replace(os.sep, "/"))
    for text in warnings:
        sys.stderr.write("[copy-bins] warning: %s\n" % text)
    print("[copy-bins] retention: %d removed, %d warnings (keeps %d newest, current, %s)"
          % (len(removed), len(warnings), bin_layout.KEEP_VERSIONS, bin_layout.KEEP_FILE))


env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", _copy_firmware)  # noqa: F821
# A version set or ELF archive entry deleted by hand is written again on the next build: the .bin (a cheap
# elf2image, no relink) is rebuilt so its post action runs.
if _set_missing(env):  # noqa: F821
    env.AlwaysBuild(env.subst("$BUILD_DIR/${PROGNAME}.bin"))  # noqa: F821
