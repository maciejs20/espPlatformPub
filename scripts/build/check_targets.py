# Consistency check of the multi-board build targets (Python stdlib, no PlatformIO). Source trees, allow-lists and
# product names come from the product's scripts/build/project_config.py, the project directory from project_paths.py,
# the fixtures of the self-tests from the tree of this script.
#
#   python3 platform/scripts/build/check_targets.py
#   python3 platform/scripts/build/check_targets.py --report-includes
#
# Checks: every env of src/bsp/boards/*/board.ini names its own board directory (-D<BOARD_MACRO>) and a variant of
# that board's spec (-D<VARIANT_MACRO> = a kVariant_<id>), both (and -D<SNIFF_MACRO>) only in build_src_flags,
# never in build_flags (board_features.SRC_ONLY_MACROS: the shared objects stay identical across envs), its name
# ends with "-tfbus" exactly when that variant is of the tfbus class, a variant without PSRAM has no full env and a
# tfbus env's board has a kTfbus block with the UART, TX and RX; the lib_ignore of every env matches its features
# (board_features.py --check-all); every directory/library of the feature table (features.py) not marked planned
# exists; no source file of src/ or lib/ #includes a header that a board leaves out while it builds that file (a library
# or a file of a directory of a feature entry the board switches off, `requires` or `requires_off`; the thin headers of
# an entry's `headers` exist in every build and are checked like always-built files);
# the generated pin tables of docs/targets.md match the specs (scripts/gen/board_docs.py); no source file outside the
# board description (src/bsp/boards/, lib/core/board_spec/, lib/core/board_base/) and the allowed files below tests
# the PSRAM type, the PSRAM presence (a comparison of heap_caps_get_total_size(MALLOC_CAP_SPIRAM),
# esp_psram_is_initialized(,
# psramFound(, CONFIG_SPIRAM) or the chip (has_psram(, PsramType::, Chip::, CONFIG_IDF_TARGET_) – target facts
# belong in the board description (G8), whether a board has PSRAM is its spec's psram feature; no source line outside
# the allocation helpers of src/core/psram.* names the PSRAM capability (MALLOC_CAP_SPIRAM): every other allocation
# takes its capability from those helpers, chosen at compile time from the spec; no
# source file outside the internal-stack allow-list below calls a function that maps flash or reads otadata (a task
# with its stack in PSRAM must not: the cache and PSRAM are off during the mapping), and no board puts the httpd stack
# in PSRAM (.httpd_psram = true) while src/web/ is on that list; no source file of src/ outside the net task executor
# (_TCP_CONNECT_ALLOWED) calls socket connect() (Z-878: it asserts on a PSRAM stack); no source file calls
# setCpuFrequencyMhz, and only src/core/cpu_clock.cpp calls esp_pm_configure; the passive bus receiver writes nothing
# to its UART and routes no TX pin (check_rx_only.py, docs/contract.md section 20); every board spec has every
# field of the spec blocks
# (kFeatures_<class>, kModuleTypes_<class> and kLimits_<class> of every firmware class positional with the full count,
# the module types of kTfbus, kStacks and kDisplay designated with every
# field name); every name of a `requires` / `requires_off` list of features.py is a Features field, a
# "module_types.<ModuleTypes field>" or a "rtc_chip.<RtcChip enumerator>"; every board RTC chip has its own entry with
# its driver directory and codec library, listed by no other entry (op. 2026-10-23); no path or library is both in a
# `requires_off` entry and in an entry that requires one of its names; no source line outside the board description
# and _BOARD_NAME_ALLOWED names a board
# (its directory or spec id) or branches on <BOARD_MACRO> / <VARIANT_MACRO> in the preprocessor (G8); the symbol check of
# every env with a build output (platform/scripts/build/check_symbols.py, with its self-test); the TF-Bus sniffer
# (features.py
# "tfbus_sniff", build.<SNIFF_MACRO>) only in the envs named "*-sniff", which set -D<SNIFF_MACRO>=1 on a
# board with RS485, and its page web/sniff/ left out by embed_web.py elsewhere (operator 2026-10-23); the page scripts
# of a board feature (web_files.FEATURE_FILES: mqtt.js, modbus.js, screen.js) left out of an image without it, also
# from the script list of index.html (run on a sample tree).
# The startupPortal registration (features.py "startup_portal", build.PLATFORM_STARTUP_PORTAL) is on in no env of a
# tracked ini file (op. 2026-11-02: a public image has it off and its code not compiled in; a private build sets the
# flag from its environment, features_base.startup_portal_errors).
# The include and gating checks use the flags of every env (board spec plus the env's build.<MACRO> switches).
# No source or page line of src/, lib/ (third-party code left out), web/ and the same trees of platform/ holds the
# operator's environment (op. 2026-11-02, env_literals.py): an #include of app/secrets.h, a private IPv4 literal outside
# the configuration AP subnet, a home network host name; exceptions in _ENV_LITERAL_ALLOWED (files of the shared tree)
# and, since 0.57.0, in the optional ENV_LITERAL_ALLOWED of the product's project_config.py ("path:literal" -> why, the
# product's own files only; an entry without a why text, under platform/ or without a matching finding is an error,
# except for an absent gitignored file such as src/app/secrets.h of a fresh clone).
# The page trees are scanned for every text type embed_web.py packs (web_files.WEB_TEXT_EXT, R10-13).
# Does not check: the binary page files (.ico), the values of the local deny-list of scan_release.py (sources may
# hold listed words the images allow), generated or built files.
# Prints every problem and exits 1; exits 0 with a one-line summary when all is consistent.
# --report-includes: no check; lists every always-built source file that includes a header of the display (LVGL, UI),
# SmartPanel or assets features (library headers and headers of their src/ directories), one "file: header" per line.

import glob
import os
import re
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import board_features  # noqa: E402
import project_config  # noqa: E402
import project_paths  # noqa: E402
import check_platform_clean  # noqa: E402
import check_rx_only  # noqa: E402
import check_symbols  # noqa: E402
import env_literals  # noqa: E402
import features_base  # noqa: E402
import web_files  # noqa: E402

_INCLUDE_RE = re.compile(r"^\s*#\s*include\s*[<\"]([^>\"]+)[>\"]", re.M)
_SOURCE_EXT = (".c", ".cpp", ".h", ".hpp")


def check_envs(root, ini):
    """Errors of the board.ini envs: board directory and variant named by the build flags, the source-only macros
    outside build_flags (src_only_errors), and the firmware class of the variant (class_env_errors)."""
    errors = []
    for env_name, board_dir in sorted(ini.env_board_dir.items()):
        errors += src_only_errors(env_name, ini.get("env:" + env_name, "build_flags"))
        flags = ini.flags(env_name)
        board = board_features.flag_value(flags, project_config.BOARD_MACRO)
        variant = board_features.flag_value(flags, project_config.VARIANT_MACRO)
        if board != board_dir:
            errors.append("%s: -D%s=%s, its board.ini is in %s"
                          % (env_name, project_config.BOARD_MACRO, board, board_dir))
            continue
        if not os.path.isfile(board_features.spec_path(root, board)):
            errors.append("%s: no src/bsp/boards/%s/board_spec.h" % (env_name, board))
            continue
        if variant not in board_features.parse_variants(root, board):
            errors.append("%s: -D%s=%s is not a variant of %s"
                          % (env_name, project_config.VARIANT_MACRO, variant, board))
            continue
        errors += class_env_errors(root, env_name, board, variant)
    return errors


def src_only_errors(env_name, build_flags):
    """Errors for every macro of board_features.SRC_ONLY_MACROS that the resolved `build_flags` of env `env_name`
    define: those flags belong in build_src_flags, or every library and framework object of the env gets another
    command line and the compiler cache cannot share it between envs."""
    return ["%s: -D%s in build_flags, it belongs in build_src_flags" % (env_name, macro)
            for macro in board_features.SRC_ONLY_MACROS if re.search(r"-D%s\b" % macro, build_flags)]


# Name ending of the envs of the tfbus class (env name = board env prefix + variant id with "_" as "-"), optionally
# followed by one of the documented env suffixes (-ota, -test; docs/architektura.md "Build targets").
_TFBUS_SUFFIX = "-tfbus"
_TFBUS_NAME_RE = re.compile(r"-tfbus(?:-ota|-test)?$")


def tfbus_pins(root, board):
    """(uart, tx, rx) of the kTfbus block of the spec of `board`; None without one or when it cannot be read."""
    found = board_features.initializer(root, board, "kTfbus")
    items = top_level_items(found[1]) if found and found[1] else []
    try:
        return tuple(int(v, 0) for v in items[:3]) if len(items) == 5 else None
    except ValueError:
        return None


def class_env_errors(root, env_name, board, variant):
    """Errors of one env against the firmware class of its variant (docs/tfbus-spec.md 1.3): the name ends with
    "-tfbus" (or "-tfbus-ota", "-tfbus-test") exactly for the tfbus class, a variant without PSRAM
    builds no full image (per variant, as validate_board() rule 24), and a tfbus env's board has a kTfbus block with
    the UART, TX and RX."""
    info = board_features.parse_variants(root, board).get(variant)
    if info is None:
        return []
    cls = info["firmware"]
    errors = []
    named = _TFBUS_NAME_RE.search(env_name) is not None
    is_tfbus = cls == project_config.TFBUS_CLASS
    if project_config.TFBUS_CLASS is not None and is_tfbus != named:
        errors.append("%s: variant %s is of class %s, the env name %s with %s[-ota|-test]"
                      % (env_name, variant, cls, "ends" if named else "does not end", _TFBUS_SUFFIX))
    if cls in project_config.PSRAM_CLASSES and info["psram_bytes"] == 0:
        errors.append("%s: a %s image on a variant without PSRAM (operator 2026-10-23)" % (env_name, cls))
    pins = tfbus_pins(root, board) if is_tfbus else ()
    if pins is None or any(p == 0xFF for p in pins):
        errors.append("%s: the tfbus class needs a kTfbus block with the UART, TX and RX in %s"
                      % (env_name, board_features.spec_path(root, board)))
    return errors


# Patterns of a PSRAM or chip test in a source file (G8: target facts only in the board description).
_TARGET_TEST_RE = re.compile(r"\bhas_psram\(|\bPsramType::|\bChip::|\bCONFIG_IDF_TARGET_"
                             r"|\bheap_caps_get_total_size\(\s*MALLOC_CAP_SPIRAM\s*\)\s*(?:[<>]=?|[!=]=|\?)"
                             r"|\besp_psram_is_initialized\(|\bpsramFound\(|\bCONFIG_SPIRAM\b")
# The board description where such tests belong and the files allowed to do so: project_config.TARGET_DIRS,
# project_config.TARGET_TEST_ALLOWED.


def file_hits(path, regex, code_only=False):
    """True when a line of `path` matches `regex` (with `code_only` the part before a // comment)."""
    with open(path, encoding="utf-8", errors="replace") as f:
        return any(regex.search(line.split("//", 1)[0] if code_only else line) for line in f)


def check_allow_list(root, allowed, regex, name, prefixes=False, code_only=False):
    """Errors of a stale allow-list entry: a key of `allowed` that names no existing file (or, with `prefixes`, no
    existing file or directory) or under which no source line matches `regex`."""
    errors = []
    for key in sorted(allowed):
        path = os.path.join(root, key)
        if not os.path.exists(path):
            errors.append("%s: allowed entry %s does not exist (remove it)" % (name, key))
            continue
        files = [path] if os.path.isfile(path) else [
            p for p in glob.glob(os.path.join(path, "**", "*"), recursive=True) if p.endswith(_SOURCE_EXT)]
        if not prefixes and os.path.isdir(path):
            errors.append("%s: allowed entry %s is a directory, a file is expected" % (name, key))
            continue
        if not any(file_hits(p, regex, code_only) for p in files):
            errors.append("%s: allowed entry %s has no matching line any more (remove it)" % (name, key))
    return errors


def source_files(root, tops=None):
    """(path, path relative to `root` with "/") of every source file below the trees `tops` (every tree of
    project_config.SOURCE_ROOTS when None), third-party code left out, sorted per tree."""
    for top in project_config.SOURCE_ROOTS if tops is None else tops:
        for path in sorted(glob.glob(os.path.join(root, top, "**", "*"), recursive=True)):
            rel = os.path.relpath(path, root).replace(os.sep, "/")
            if rel.endswith(_SOURCE_EXT) and not rel.startswith(project_config.VENDOR_PREFIXES):
                yield path, rel


# Web page trees and their file types scanned by the environment rule next to project_config.SOURCE_ROOTS.
_WEB_ROOTS = ("web", "platform/web")
_WEB_EXT = web_files.WEB_TEXT_EXT
# Exceptions of the environment rule as "path:literal" (literal as reported), the path relative to the shared tree for
# its files (a product holds them below platform/); each needs a why-comment.
_ENV_LITERAL_ALLOWED = frozenset([
    # Example of a device's own mDNS name in the comment of the host name matcher; no deployment fact.
    "lib/web/captive_host/src/captive_host.cpp:panel.local",
    # Placeholder "name.local" for the device's own mDNS name in the matcher's contract comment.
    "lib/web/captive_host/src/captive_host.h:name.local",
])
# Prefix of the shared tree's files inside a product.
_SHARED_PREFIX = "platform/"


def env_literal_files(root):
    """(path, relative path) of every file the environment rule scans: the source trees and the web page trees."""
    yield from source_files(root)
    for top in _WEB_ROOTS:
        for path in sorted(glob.glob(os.path.join(root, top, "**", "*"), recursive=True)):
            if path.endswith(_WEB_EXT):
                yield path, os.path.relpath(path, root).replace(os.sep, "/")


def env_literal_line_errors(rel, text, allowed=_ENV_LITERAL_ALLOWED, product=frozenset(), used=None):
    """Errors of the environment rule in `text` of file `rel`, one per finding with its line, without the entries of
    `allowed` ("path:literal", a file of the shared tree under its path there) and of `product` ("path:literal" of a
    product file, never matching a file below platform/); adds every `product` entry that exempted a finding to the
    set `used` when given."""
    errors = []
    in_shared = rel.startswith(_SHARED_PREFIX)
    shared = rel[len(_SHARED_PREFIX):] if in_shared else rel
    for number, line in enumerate(text.split("\n"), 1):
        for _, kind, value in env_literals.findings(line):
            own = "%s:%s" % (rel, value)
            if not in_shared and own in product:
                if used is not None:
                    used.add(own)
            elif "%s:%s" % (shared, value) not in allowed:
                errors.append("%s:%d: %s of the operator's environment (op. 2026-11-02): %s"
                              % (rel, number, kind, value))
    return errors


# Name of the product's optional exception table of the environment rule in project_config.py (since 0.57.0).
PRODUCT_ENV_ALLOWED = "ENV_LITERAL_ALLOWED"


def product_env_allowed_errors(product_allowed):
    """Errors of the product's exception table `product_allowed` (dict "path:literal" -> why): not a dict, a key
    without "path:literal" form, a path of the shared tree (its exceptions live in _ENV_LITERAL_ALLOWED), an empty or
    missing why text."""
    if not isinstance(product_allowed, dict):
        return ["%s: a dict \"path:literal\" -> why is expected" % PRODUCT_ENV_ALLOWED]
    errors = []
    for key in sorted(product_allowed):
        path, sep, literal = str(key).partition(":")
        why = product_allowed[key]
        if not sep or not path or not literal:
            errors.append("%s: entry %s is not \"path:literal\"" % (PRODUCT_ENV_ALLOWED, key))
        elif path.startswith(_SHARED_PREFIX):
            errors.append("%s: entry %s names a file of the shared tree; the product lists only its own files"
                          % (PRODUCT_ENV_ALLOWED, key))
        if not isinstance(why, str) or not why.strip():
            errors.append("%s: entry %s has no why text" % (PRODUCT_ENV_ALLOWED, key))
    return errors


def check_env_literals(root, product_allowed=None):
    """Errors of the environment rule over every scanned file of the project at `root`, without the entries of
    _ENV_LITERAL_ALLOWED and of the product's table `product_allowed` (dict "path:literal" -> why, None = none),
    plus the errors of that table: malformed entries (product_env_allowed_errors()) and entries that exempt no
    finding any more (stale)."""
    product_allowed = {} if product_allowed is None else product_allowed
    errors = product_env_allowed_errors(product_allowed)
    if errors:
        return errors
    product = frozenset(product_allowed)
    used = set()
    for path, rel in env_literal_files(root):
        with open(path, encoding="utf-8", errors="replace") as f:
            errors += env_literal_line_errors(rel, f.read(), _ENV_LITERAL_ALLOWED, product, used)
    for key in sorted(set(product_allowed) - used):
        path = key.partition(":")[0]
        if not os.path.exists(os.path.join(root, path)) and git_ignored(root, path):
            continue
        errors.append("%s: allowed entry %s has no matching finding any more (remove it)" % (PRODUCT_ENV_ALLOWED, key))
    return errors


# Limit of the git call of git_ignored() (a local index lookup; seconds).
_GIT_TIMEOUT_S = 10


def git_ignored(root, rel):
    """True when git ignores the path `rel` of the repository at `root` (a gitignored file such as src/app/secrets.h
    is absent in a fresh clone, so its exceptions are not stale there); False when git is missing, fails or times
    out."""
    try:
        return subprocess.run(["git", "-C", root, "check-ignore", "-q", "--no-index", rel],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                              timeout=_GIT_TIMEOUT_S).returncode == 0
    except (OSError, subprocess.TimeoutExpired):
        return False


def check_target_tests(root):
    """Lines of the source trees (outside third-party code) that test the PSRAM type or the chip outside the board
    description
    and the allowed files, and allowed files that are missing or have no such test; returns the error list."""
    allowed = project_config.TARGET_TEST_ALLOWED
    errors = check_allow_list(root, allowed, _TARGET_TEST_RE, "TARGET_TEST_ALLOWED")
    for path, rel in source_files(root):
        if rel.startswith(project_config.TARGET_DIRS) or rel in allowed:
            continue
        with open(path, encoding="utf-8", errors="replace") as f:
            for number, line in enumerate(f, 1):
                if _TARGET_TEST_RE.search(line):
                    errors.append("%s:%d: PSRAM or chip test outside the board description (G8): %s"
                                  % (rel, number, line.strip()))
    return errors


# The PSRAM heap capability in a code line (not a comment): only the allocation helpers name it.
_PSRAM_CAPS_RE = re.compile(r"\bMALLOC_CAP_SPIRAM\b")
# Files allowed to name it: project_config.PSRAM_CAPS_ALLOWED.


def check_psram_caps(root):
    """Code lines of the source trees (outside third-party code and PSRAM_CAPS_ALLOWED) that name MALLOC_CAP_SPIRAM, and
    stale PSRAM_CAPS_ALLOWED entries; returns the error list."""
    allowed = project_config.PSRAM_CAPS_ALLOWED
    errors = check_allow_list(root, allowed, _PSRAM_CAPS_RE, "PSRAM_CAPS_ALLOWED", code_only=True)
    for path, rel in source_files(root):
        if rel in allowed:
            continue
        with open(path, encoding="utf-8", errors="replace") as f:
            for number, line in enumerate(f, 1):
                if _PSRAM_CAPS_RE.search(line.split("//", 1)[0]):
                    errors.append("%s:%d: PSRAM capability outside src/core/psram.* (use psram::kCaps, "
                                  "psram::kHeapCaps or psram::try_allocate): %s" % (rel, number, line.strip()))
    return errors


# Calls that map flash (directly or through otadata reads and image verification) and so must not run on a task whose
# stack is in PSRAM (ESP-IDF asserts esp_task_stack_is_sane_cache_disabled() in the cache disable).  On a plain ESP32
# every flash read and write disables the cache too: LittleFS and NVS reach flash only through the esp_partition
# functions that src/core/flash_io wraps (check_flash_io), and direct flash driver calls are limited by
# check_flash_direct (op. 2026-12-04, Z-1014).
_FLASH_MAP_RE = re.compile(
    r"\b(esp_partition_mmap|spi_flash_mmap|spi_flash_mmap_pages|esp_mmu_map|bootloader_mmap|esp_image_verify"
    r"|esp_image_get_metadata|esp_ota_get_state_partition|esp_ota_get_partition_description|esp_ota_begin"
    r"|esp_ota_end|esp_ota_set_boot_partition|esp_ota_mark_app_valid_cancel_rollback"
    r"|esp_ota_mark_app_invalid_rollback_and_reboot|esp_ota_check_rollback_is_possible"
    r"|esp_ota_get_last_invalid_partition|esp_ota_erase_last_boot_app_partition|esp_core_dump_image_check"
    r"|esp_core_dump_image_get|esp_core_dump_get_summary|esp_core_dump_image_erase|nvs_flash_init)\s*\(")
# Directories and files whose code runs only on internal stacks: project_config.FLASH_MAP_ALLOWED.


def check_flash_map(root):
    """Calls of a flash-mapping function in the source trees (outside third-party code) outside FLASH_MAP_ALLOWED, and a
    board
    that puts the httpd stack in PSRAM while src/web/ is allowed, and allowed prefixes that are missing or have no such
    call; returns the error list."""
    allowed = project_config.FLASH_MAP_ALLOWED
    errors = check_allow_list(root, allowed, _FLASH_MAP_RE, "FLASH_MAP_ALLOWED", prefixes=True, code_only=True)
    for spec in sorted(glob.glob(os.path.join(root, project_config.BOARDS_DIR, "*", "board_spec.h"))):
        with open(spec, encoding="utf-8", errors="replace") as f:
            if re.search(r"\.httpd_psram\s*=\s*true", f.read()):
                errors.append("%s: httpd stack in PSRAM, but the web handlers map flash (src/web/ is on the "
                              "internal-stack allow-list)" % os.path.relpath(spec, root).replace(os.sep, "/"))
    for path, rel in source_files(root):
        if rel.startswith(tuple(allowed)):
            continue
        with open(path, encoding="utf-8", errors="replace") as f:
            for number, line in enumerate(f, 1):
                # Only code: a function named in a comment is no call.
                if _FLASH_MAP_RE.search(line.split("//", 1)[0]):
                    errors.append("%s:%d: flash-mapping call outside the internal-stack files (a PSRAM stack must "
                                  "not map flash): %s" % (rel, number, line.strip()))
    return errors


# A direct call of the flash driver (esp_flash_*, spi_flash_*) in a code line.  On a plain ESP32 each one disables the
# cache and asserts on a PSRAM stack; only the esp_partition functions are routed through the flash I/O task
# (src/core/flash_io), so direct calls stay in files whose code runs on internal stacks (op. 2026-12-04, Z-1014).
_FLASH_DIRECT_RE = re.compile(r"\b(?:esp_flash|spi_flash)_\w+\s*\(")
# Files of the shared tree allowed to call it (path in the tree), each with the context it runs in; the product's own
# files: project_config.FLASH_DIRECT_ALLOWED (path relative to the product root).
_FLASH_DIRECT_ALLOWED = {
    "src/core/supervisor/coredump.cpp": "core dump check at boot (setup) and erase from the httpd task",
    "src/web/api_system.cpp": "partition read of the httpd task (internal stack)",
    "src/web/api_memory.cpp": "flash size of the httpd task (internal stack)",
}
# The link flag that routes one esp_partition function through src/core/flash_io; the list is the build_flags of
# [platform_common] in the tree's platformio_common.ini.
_WRAP_RE = re.compile(r"-Wl,--wrap=(\w+)")


def shared_rel(root, tools, rel):
    """Path of the tree's file `rel` as the source scan of project `root` names it (below platform/ in a product)."""
    return rel if os.path.abspath(root) == os.path.abspath(tools) else _SHARED_PREFIX + rel


def check_flash_direct(root, tools):
    """Code lines of the firmware source trees (project_config.INCLUDE_ROOTS) that call the flash driver directly
    outside the tree's and the product's allow-lists, and stale entries; returns the error list."""
    allowed = {shared_rel(root, tools, rel): why for rel, why in _FLASH_DIRECT_ALLOWED.items()}
    allowed.update(project_config.FLASH_DIRECT_ALLOWED)
    errors = check_allow_list(root, allowed, _FLASH_DIRECT_RE, "FLASH_DIRECT_ALLOWED", code_only=True)
    for path, rel in source_files(root, project_config.INCLUDE_ROOTS):
        if rel in allowed:
            continue
        with open(path, encoding="utf-8", errors="replace") as f:
            for number, line in enumerate(f, 1):
                if _FLASH_DIRECT_RE.search(line.split("//", 1)[0]):
                    errors.append("%s:%d: direct flash driver call outside FLASH_DIRECT_ALLOWED (on a plain ESP32 it "
                                  "asserts on a PSRAM stack; use the esp_partition functions): %s"
                                  % (rel, number, line.strip()))
    return errors


def wrap_symbols(tools):
    """The functions the tree's [platform_common] build_flags wrap, in file order."""
    import configparser
    parser = configparser.ConfigParser(interpolation=None, strict=False)
    parser.read(os.path.join(tools, "platformio_common.ini"), encoding="utf-8")
    return _WRAP_RE.findall(parser.get("platform_common", "build_flags", fallback=""))


def check_flash_io(ini, tools):
    """Errors for every board env whose resolved build_flags lack a --wrap flag of the tree's [platform_common]
    build_flags (without them the flash calls of a PSRAM stack are not routed; docs/contract.md section 32), and for a
    tree without that list."""
    symbols = wrap_symbols(tools)
    if not symbols:
        return ["platformio_common.ini: [platform_common] build_flags hold no -Wl,--wrap= flag"]
    errors = []
    for env_name in sorted(ini.env_board_dir):
        got = set(_WRAP_RE.findall(ini.get("env:" + env_name, "build_flags")))
        missing = [sym for sym in symbols if sym not in got]
        if missing:
            errors.append("%s: build_flags lack -Wl,--wrap= for %s (add ${platform_common.build_flags})"
                          % (env_name, ", ".join(missing)))
    return errors


# A socket connect() call (POSIX or lwip_ name, also ::connect) in a code line.  With lwIP core locking connect()
# computes the initial sequence number in the calling task and asserts when its stack is in PSRAM (Z-878): the CLU,
# logcon, cluplug and cluio tasks have PSRAM stacks, so every active TCP open is posted to the net task
# (net::request_connect, op. 2026-10-29) and only its executor calls connect().  Member calls (client.connect() of a
# library) are not matched.
_TCP_CONNECT_RE = re.compile(r"(?<![\w.>:])(?:::)?(?:lwip_)?connect\s*\(")
# Files allowed to call it: project_config.TCP_CONNECT_ALLOWED.


def check_tcp_connect(root):
    """Code lines of the firmware source trees (project_config.INCLUDE_ROOTS) that call connect() outside
    TCP_CONNECT_ALLOWED, and stale TCP_CONNECT_ALLOWED entries; returns the error list (libraries hold no socket
    code)."""
    allowed = project_config.TCP_CONNECT_ALLOWED
    errors = check_allow_list(root, allowed, _TCP_CONNECT_RE, "TCP_CONNECT_ALLOWED", code_only=True)
    for path, rel in source_files(root, project_config.INCLUDE_ROOTS):
        if rel in allowed:
            continue
        with open(path, encoding="utf-8", errors="replace") as f:
            for number, line in enumerate(f, 1):
                if _TCP_CONNECT_RE.search(line.split("//", 1)[0]):
                    errors.append("%s:%d: connect() outside the net task (a PSRAM stack asserts in the lwIP ISN hook, "
                                  "post it with net::request_connect, Z-878): %s" % (rel, number, line.strip()))
    return errors


# A call of setCpuFrequencyMhz or esp_pm_configure in a code line.  setCpuFrequencyMhz writes the clock past the power
# management tables and the next mode switch restores the table clock (esp_pm/pm_impl.c:688-689, op. 2026-11-01), so
# every clock change goes through cpu_clock::set, the only caller of esp_pm_configure.
_CPU_CLOCK_RE = re.compile(r"\b(setCpuFrequencyMhz|esp_pm_configure)\s*\(")
# The one source file allowed to call esp_pm_configure, below a firmware tree of the shared code.
_CPU_CLOCK_FILE = "src/core/cpu_clock.cpp"


def check_cpu_clock(root):
    """Code lines of the firmware source trees (project_config.INCLUDE_ROOTS) that call setCpuFrequencyMhz anywhere or
    esp_pm_configure outside the CPU clock function; returns the error list."""
    errors = []
    for path, rel in source_files(root, project_config.INCLUDE_ROOTS):
        with open(path, encoding="utf-8", errors="replace") as f:
            for number, line in enumerate(f, 1):
                match = _CPU_CLOCK_RE.search(line.split("//", 1)[0])
                if not match or (match.group(1) == "esp_pm_configure"
                                 and rel in (_CPU_CLOCK_FILE, "platform/" + _CPU_CLOCK_FILE)):
                    continue
                errors.append("%s:%d: CPU clock change outside cpu_clock::set (docs/contract.md, section 14): %s"
                              % (rel, number, line.strip()))
    return errors


def board_dirs(root):
    """Names of the board directories of project_config.BOARDS_DIR that hold a board_spec.h, sorted."""
    return sorted(os.path.basename(os.path.dirname(p))
                  for p in glob.glob(os.path.join(root, project_config.BOARDS_DIR, "*", "board_spec.h")))


# Spec blocks every board spec initializes in full: project_config.SPEC_BLOCKS.
_SPEC_BLOCKS = project_config.SPEC_BLOCKS


def top_level_items(body):
    """Items of an initializer body split at the commas outside parentheses and braces (comments removed)."""
    body = re.sub(r"//[^\n]*", "", body)
    items, depth, current = [], 0, ""
    for ch in body:
        depth += 1 if ch in "({" else -1 if ch in ")}" else 0
        if ch == "," and depth == 0:
            items.append(current.strip())
            current = ""
        else:
            current += ch
    if current.strip():
        items.append(current.strip())
    return items


def block_error(root, board, struct, cls=None):
    """Error text when the `struct` block of the spec of `board` (of class `cls` for a per-class block) misses a
    field; None when complete."""
    name, header, designated = _SPEC_BLOCKS[struct]
    name = name + cls if name.endswith("_") else name
    fields = board_features.struct_fields(root, struct, header)
    found = board_features.initializer(root, board, name)
    if found is None or found[1] is None:
        return "%s/%s/board_spec.h: no %s initializer" % (project_config.BOARDS_DIR, board, name)
    number, body = found
    items = top_level_items(body)
    if designated:
        named = [m.group(1) for m in (re.match(r"\.(\w+)\s*=", i) for i in items) if m]
        if named != fields:
            return ("%s/%s/board_spec.h:%d: %s must name every %s field in order (%s), names %s"
                    % (project_config.BOARDS_DIR, board, number, name, struct, ", ".join(fields), ", ".join(named)))
    elif len(items) != len(fields):
        return ("%s/%s/board_spec.h:%d: %s has %d values, %s has %d fields"
                % (project_config.BOARDS_DIR, board, number, name, len(items), struct, len(fields)))
    return None


def check_spec_fields(root):
    """Errors of the board specs: a boolean block of a class (kFeatures_<class>, kModuleTypes_<class>), the kTfbus
    block or a _SPEC_BLOCKS block without every field of its struct."""
    errors = []
    for board in board_dirs(root):
        classes = board_features.class_names(root, board)
        for cls in classes:
            for struct in project_config.BOOL_BLOCKS:
                try:
                    board_features.parse_bools(root, board, struct, cls)
                except board_features.SpecError as exc:
                    errors.append(str(exc))
            errors += [e for e in (block_error(root, board, "Limits", cls),) if e]
        try:
            board_features.parse_tfbus_types(root, board)
        except board_features.SpecError as exc:
            errors.append(str(exc))
        errors += [e for e in (block_error(root, board, struct) for struct in _SPEC_BLOCKS if struct != "Limits") if e]
    return errors


# A macro name of a "build.<MACRO>" switch.
_MACRO_RE = re.compile(r"^[A-Z][A-Z0-9_]*$")


def check_entry_names(root):
    """Errors of features.py: a name of `requires` / `requires_off` that is neither a Features field nor a
    "module_types.<field>" of ModuleTypes, and a path or library in a `requires_off` entry that an entry requiring
    one of those names also lists (it would be built on both sides)."""
    known = set(board_features.feature_fields(root))
    for struct, prefix in project_config.CLASS_FLAG_PREFIXES.items():
        known.update(prefix + f for f in board_features.struct_fields(root, struct))
    if project_config.TFBUS_TYPES_PREFIX is not None:
        known.update(project_config.TFBUS_TYPES_PREFIX + f for f in board_features.tfbus_type_fields(root))
    if project_config.RTC_CHIP_PREFIX is not None:
        known.update(project_config.RTC_CHIP_PREFIX + e
                     for e in board_features.enumerators(root, project_config.RTC_CHIP_ENUM))
    known.update(features_base.BUILD_FLAG_PREFIX + m for m in features_base.build_flag_macros(project_config.FEATURES)
                 if _MACRO_RE.match(m))
    errors = []
    for key, entry in sorted(project_config.FEATURES.items()):
        errors += ["features.py %s: unknown name %s (Features field, module_types.<ModuleTypes field>, "
                   "tfbus_types.<TfbusSpec::module_types field>, rtc_chip.<RtcChip enumerator> or build.<MACRO>)"
                   % (key, n) for n in features_base.names(entry) if n not in known]
        off = set(entry.get("requires_off", []))
        items = set(entry["dirs"]) | set(entry["libs"]) | set(entry.get("libs_any", []))
        for other_key, other in sorted(project_config.FEATURES.items()):
            other_items = set(other["dirs"]) | set(other["libs"]) | set(other.get("libs_any", []))
            both = sorted(items & other_items) if off & set(other["requires"]) else []
            errors += ["features.py %s: %s also in %s, which requires what %s requires off"
                       % (key, item, other_key, key) for item in both]
            # A library is gated either by every entry listing it (libs) or by any (libs_any), never both.
            errors += ["features.py %s: %s in libs_any, also in libs of %s" % (key, lib, other_key)
                       for lib in sorted(set(entry.get("libs_any", [])) & set(other["libs"]))]
    return errors


def check_chip_drivers(root):
    """Errors of the per-chip driver rule (op. 2026-10-23: a board builds only the driver of its own chip): every
    RtcChip enumerator but None has exactly one features.py entry that requires "rtc" and "rtc_chip.<enumerator>" and
    lists the driver directory src/bsp/<chip>/ and the codec library core_rtc_<chip> (<chip> = the enumerator in lower
    case); no other entry lists that directory or library, so a board with another chip (or none) leaves them out."""
    errors = []
    if project_config.RTC_CHIP_PREFIX is None:
        return errors
    for chip in board_features.enumerators(root, project_config.RTC_CHIP_ENUM):
        if chip == "None":
            continue
        name = project_config.RTC_CHIP_PREFIX + chip
        driver, codec = "src/bsp/%s/" % chip.lower(), "core_rtc_%s" % chip.lower()
        own = [k for k, e in project_config.FEATURES.items() if name in e["requires"] and "rtc" in e["requires"]]
        if len(own) != 1:
            errors.append("features.py: RtcChip::%s needs one entry requiring rtc and %s, has %s"
                          % (chip, name, sorted(own) or "none"))
            continue
        entry = project_config.FEATURES[own[0]]
        errors += ["features.py %s: does not list %s" % (own[0], item) for item in (driver, codec)
                   if item not in entry["dirs"] and item not in entry["libs"]]
        errors += ["features.py %s: lists %s of RtcChip::%s, built on boards with another chip" % (k, item, chip)
                   for k, e in sorted(project_config.FEATURES.items()) if k != own[0]
                   for item in (driver, codec) if item in e["dirs"] or item in e["libs"]]
    return errors


# Files outside the board description allowed to name a board: project_config.BOARD_NAME_ALLOWED.


def board_name_regex(root):
    """Regex of a board name in code: a board directory as a word, a spec id at the start of a string literal, or a
    preprocessor condition on <BOARD_MACRO> / <VARIANT_MACRO>."""
    dirs = board_dirs(root)
    ids = []
    for board in dirs:
        found = board_features.initializer(root, board, "kBoard")
        m = re.match(r'\s*"([^"]+)"', found[1]) if found and found[1] else None
        if m:
            ids.append(m.group(1))
    parts = [r"\b(?:%s)\b" % "|".join(map(re.escape, dirs))] if dirs else []
    parts += [r'"%s' % re.escape(i) for i in ids]
    parts.append(r"^\s*#\s*(?:if|ifdef|ifndef|elif)\b.*\b(?:%s|%s)\b"
                 % (project_config.BOARD_MACRO, project_config.VARIANT_MACRO))
    return re.compile("|".join(parts))


def code_part(line):
    """The code of a source line: the part before a // comment; "" for a block comment line."""
    stripped = line.lstrip()
    if stripped.startswith(("*", "/*")):
        return ""
    return line.split("//", 1)[0]


def check_board_names(root):
    """Code lines of the source trees (outside third-party code, the board description and BOARD_NAME_ALLOWED) that name
    a board or branch on the board build flags (G8), and stale BOARD_NAME_ALLOWED entries; returns the error list."""
    regex = board_name_regex(root)
    allowed = project_config.BOARD_NAME_ALLOWED
    errors = check_allow_list(root, allowed, regex, "BOARD_NAME_ALLOWED", code_only=True)
    for path, rel in source_files(root):
        if rel.startswith(project_config.TARGET_DIRS) or rel in allowed:
            continue
        with open(path, encoding="utf-8", errors="replace") as f:
            for number, line in enumerate(f, 1):
                if regex.search(code_part(line)):
                    errors.append("%s:%d: board name or board flag branch outside the board description (G8): %s"
                                  % (rel, number, line.strip()))
    return errors


def check_images(root):
    """Errors of the symbol check: its self-test and every env with a build set in bin/<variant>/<env>/ (the set of
    `current`, else the highest version; platform/scripts/build/bin_layout.py)."""
    errors = check_symbols.self_test(root)
    built, _ = check_symbols.check_built(root)
    return errors + built


def library_dirs(root):
    """dict library name -> directory of every project library (<library tree>/<area>/<library>/ of every tree of
    project_config.LIB_ROOTS)."""
    return {os.path.basename(p): p for top in project_config.LIB_ROOTS
            for p in glob.glob(os.path.join(root, top, "*", "*")) if os.path.isdir(p)}


def check_table(root, libs):
    """Errors of the feature table: a non-planned path or library that does not exist."""
    errors = []
    for name, entry in project_config.FEATURES.items():
        for path in entry["dirs"]:
            if path not in entry["planned"] and not os.path.exists(os.path.join(root, path)):
                errors.append("features.py %s: %s does not exist (mark it planned?)" % (name, path))
        for lib in entry["libs"] + entry.get("libs_any", []):
            # lvgl is a lib_deps package, not a project library.
            if lib not in entry["planned"] and lib != "lvgl" and lib not in libs:
                errors.append("features.py %s: library %s does not exist (mark it planned?)" % (name, lib))
    return errors


def with_link_variants(boards):
    """`boards` plus, for each board with Wi-Fi, the same board without it (0.37.1): the shared tree serves boards with
    Ethernet only, so a file every board builds must compile without the Wi-Fi-gated code even when no env of this
    project lacks Wi-Fi (net.h included the Wi-Fi-only net_ap_map.h until 0.37.1)."""
    out = list(boards)
    for flags in boards:
        if flags.get("wifi", False):
            variant = dict(flags, wifi=False)
            if variant not in out:
                out.append(variant)
    return out


def env_flag_sets(root, ini):
    """The distinct flag sets of every board env (its board spec with the test env switches of its build flags)."""
    sets = {}
    for env_name, board in sorted(ini.env_board_dir.items()):
        flags = board_features.parse_flags(root, board, ini.flags(env_name))
        sets[tuple(sorted(flags.items()))] = flags
    return list(sets.values())


def gated_entries(root, ini):
    """Feature entries switched off in at least one env (only their sources are left out of a build)."""
    flag_sets = env_flag_sets(root, ini)
    return [e for e in project_config.FEATURES.values() if any(not features_base.active(e, f) for f in flag_sets)]


# The TF-Bus sniffer: its test env switch, the name ending of the envs that set it, its page directory.
_SNIFF_MACRO = project_config.SNIFF_MACRO
_SNIFF_SUFFIX = "-sniff"
_SNIFF_WEB = "web/%s/" % project_config.SNIFF_WEB_DIR


def sniff_page_errors(env_name, build_flags, sniff):
    """Errors of the page selection of embed_web.py (web_files.page_files) for one env, run on a sample tree: the
    sniffer page web/sniff/ is embedded exactly when the env builds the sniffer, the rest of the page always."""
    with tempfile.TemporaryDirectory() as tmp:
        for rel in ("index.html", "js/app.js", "sniff/index.html", ".hidden/x.js"):
            path = os.path.join(tmp, rel)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "w", encoding="utf-8") as f:
                f.write("x")
        got = web_files.page_files(tmp, {".html": "", ".js": ""}, build_flags or "")
    want = ["index.html", "js/app.js"] + (["sniff/index.html"] if sniff else [])
    if got != want:
        return ["%s: embed_web.py selects %s, expected %s" % (env_name, got, want)]
    return []


def feature_page_errors():
    """Errors of the feature gating of the page scripts (web_files.FEATURE_FILES), run on a sample tree: without the
    feature the script is left out and dropped from the SCRIPTS list of index.html, with it both stay."""
    errors = []
    with tempfile.TemporaryDirectory() as tmp:
        os.makedirs(os.path.join(tmp, "js"))
        for rel in ["index.html", "js/util.js"] + sorted(web_files.FEATURE_FILES):
            with open(os.path.join(tmp, rel), "w", encoding="utf-8") as f:
                f.write("x")
        on = {feature: True for feature in web_files.FEATURE_FILES.values()}
        off = {feature: False for feature in web_files.FEATURE_FILES.values()}
        want_on = sorted(["index.html", "js/util.js"] + list(web_files.FEATURE_FILES))
        for flags, want in ((on, want_on), (off, ["index.html", "js/util.js"]), (None, want_on)):
            got = web_files.page_files(tmp, {".html": "", ".js": ""}, "", flags)
            if got != want:
                errors.append("web_files.page_files with %s selects %s, expected %s" % (flags, got, want))
    text = "x\n      const SCRIPTS = [\n        'util', 'mqtt', 'modbus', 'boot'\n      ];\n"
    got = web_files.script_list(text, ["js/util.js", "js/boot.js", "js/modbus.js"])
    if "'util', 'modbus', 'boot'" not in got or "'mqtt'" in got:
        errors.append("web_files.script_list keeps an absent script: %r" % got)
    return errors


def board_has_de_pin(root, board):
    """True when the board spec of directory `board` gives a pin the role Rs485De (the sniffer's receive-only rests
    on driving it low)."""
    path = board_features.spec_path(root, board)
    if not os.path.isfile(path):
        return False
    with open(path, encoding="utf-8") as f:
        return re.search(r"\{\s*\d+\s*,\s*Role::Rs485De\b", f.read()) is not None


def sniff_env_errors(root, entry, env_name, board, build_flags):
    """Errors of one env for check_sniff_envs: the switch against the env name, the board's rs485 feature and DE pin
    of a sniff env, the agreement of web_files.py, the page selection, and no sniffer entry without the switch."""
    errors = []
    sniff = board_features.flag_value(build_flags, _SNIFF_MACRO) == "1"
    named = env_name.endswith(_SNIFF_SUFFIX)
    if sniff != named:
        errors.append("%s: -D%s=1 %s, the env name %s with %s" % (
            env_name, _SNIFF_MACRO, "set" if sniff else "not set", "ends" if named else "does not end",
            _SNIFF_SUFFIX))
    flags = board_features.parse_flags(root, board, build_flags)
    if sniff and not flags.get("rs485", False):
        errors.append("%s: the sniffer needs a board with the rs485 feature" % env_name)
    if sniff and not board_has_de_pin(root, board):
        errors.append("%s: the sniffer needs a board RS485 DE pin (role Rs485De in board_spec.h)" % env_name)
    if web_files.sniff_on(build_flags or "") != sniff:
        errors.append("%s: web_files.py and the env disagree on -D%s=1" % (env_name, _SNIFF_MACRO))
    errors += sniff_page_errors(env_name, build_flags, sniff)
    if not sniff and features_base.active(entry, flags):
        errors.append("%s: builds the TF-Bus sniffer without -D%s=1" % (env_name, _SNIFF_MACRO))
    return errors


def check_sniff_envs(root, ini):
    """Errors of the sniffer gating (operator 2026-10-23: never in another firmware): an env sets
    -D<SNIFF_MACRO>=1 exactly when its name ends with "-sniff"; such an env's board has the rs485 feature and a
    DE pin (role Rs485De); every other env leaves the sniffer's directories and library out (its features.py entry is
    off there); the page directory web/sniff/ exists and embed_web.py (web_files.py) embeds it exactly in the sniff
    envs, checked on a sample tree."""
    errors = []
    if _SNIFF_MACRO is None:
        return errors
    entry = project_config.FEATURES.get(project_config.SNIFF_ENTRY)
    if entry is None or entry["requires"] != [features_base.BUILD_FLAG_PREFIX + _SNIFF_MACRO]:
        return ["features.py: entry %s must require exactly build.%s" % (project_config.SNIFF_ENTRY, _SNIFF_MACRO)]
    for env_name, board in sorted(ini.env_board_dir.items()):
        errors += sniff_env_errors(root, entry, env_name, board, ini.flags(env_name))
    if not os.path.isdir(os.path.join(root, _SNIFF_WEB)):
        errors.append("%s missing" % _SNIFF_WEB)
    with open(os.path.join(project_paths.TOOLS_DIR, "embed_web.py"), encoding="utf-8") as f:
        if "page_files(" not in f.read():
            errors.append("embed_web.py does not select its files with web_files.page_files")
    return errors


def entry_conditions(entry):
    """Build conditions of a feature entry: "+name" for every `requires` name, "-name" for every `requires_off` one."""
    return frozenset(["+" + n for n in entry["requires"]] + ["-" + n for n in entry.get("requires_off", [])])


class AnyOf:
    """Build condition of a `libs_any` library (features.py): it holds when the conditions of at least one of the
    entries that list the library hold.  Hashable, so it sits in a condition set next to the "+name" / "-name"
    texts."""

    def __init__(self, alternatives):
        self.alts = tuple(sorted(alternatives, key=lambda c: sorted(map(str, c))))

    def __eq__(self, other):
        return isinstance(other, AnyOf) and self.alts == other.alts

    def __hash__(self):
        return hash(self.alts)

    def __str__(self):
        return "any(%s)" % " | ".join(" ".join(sorted(map(str, c))) for c in self.alts)


def gate_tables(libs, table):
    """(dir_conditions, lib_conditions, thin): the build conditions of every gated path (a directory ending with "/" or
    a file) and library of the feature table `table` (the union over every entry that lists it: it is built only when
    all of them are on; a `libs_any` library: an AnyOf of its entries), and the set of thin headers (an entry's
    `headers`: declarations that exist in every build)."""
    dirs, lib_cond, thin, any_alts = {}, {}, set(), {}
    for entry in table.values():
        cond = entry_conditions(entry)
        for d in entry["dirs"]:
            dirs[d] = dirs.get(d, frozenset()) | cond
        for lib in entry["libs"]:
            lib_cond[lib] = lib_cond.get(lib, frozenset()) | cond
        for lib in entry.get("libs_any", []):
            any_alts.setdefault(lib, []).append(cond)
        thin.update(entry.get("headers", []))
    # A `libs_any` library: built when one of its entries is on (check_features keeps it out of every `libs` list).
    for lib, alts in any_alts.items():
        lib_cond[lib] = frozenset([AnyOf(alts)])
    return dirs, {k: v for k, v in lib_cond.items() if k in libs or k == "lvgl"}, thin


def path_conditions(rel, dirs):
    """Build conditions of the project file `rel` from the gated paths that contain it."""
    cond = frozenset()
    for d, c in dirs.items():
        if rel == d or (d.endswith("/") and rel.startswith(d)):
            cond |= c
    return cond


def lib_header_index(root, libs):
    """dict include text -> [library] of every header (.h and .hpp, e.g. lua.hpp) of a project library, keyed by its
    path below the library's src/ and below the library directory itself (a library includes "../gen/x.h" as well as
    "x.h")."""
    index = {}
    for lib, path in libs.items():
        headers = (glob.glob(os.path.join(path, "**", "*.h"), recursive=True) +
                   glob.glob(os.path.join(path, "**", "*.hpp"), recursive=True))
        for h in headers:
            keys = {os.path.relpath(h, path).replace(os.sep, "/")}
            src = os.path.join(path, "src")
            if h.startswith(src + os.sep):
                keys.add(os.path.relpath(h, src).replace(os.sep, "/"))
            for key in keys:
                index.setdefault(key, []).append(lib)
    return index


def include_conditions(root, rel, inc, index, dirs, lib_cond, thin):
    """Build conditions of the header `inc` included by `rel` (None when it is no project header): a file next to
    `rel` or below a firmware source tree (its gated paths, none for a thin header), else a project library header (the
    weakest of its
    libraries) or lvgl.h."""
    here = os.path.dirname(rel)
    roots = [top + "/" + inc for top in project_config.INCLUDE_ROOTS]
    for cand in [os.path.normpath(os.path.join(here, inc)).replace(os.sep, "/")] + roots:
        if os.path.isfile(os.path.join(root, cand)):
            if cand.startswith(tuple(top + "/" for top in project_config.LIB_ROOTS)):
                break
            return frozenset() if cand in thin else path_conditions(cand, dirs)
    if inc == "lvgl.h":
        return lib_cond.get("lvgl", frozenset())
    owners = index.get(inc)
    if not owners:
        return None
    return min((lib_cond.get(lib, frozenset()) for lib in owners), key=len)


def file_conditions(rel, dirs, lib_cond, libs_of_file):
    """Build conditions of the source `rel`: its gated paths and, in a library tree, those of its library."""
    cond = path_conditions(rel, dirs)
    lib = libs_of_file(rel)
    return cond | lib_cond.get(lib, frozenset()) if lib else cond


def holds(cond, flags):
    """True when every build condition of `cond` holds for the board flags `flags` (dict name -> bool); an AnyOf holds
    when one of its alternatives does."""
    return all(any(holds(a, flags) for a in c.alts) if isinstance(c, AnyOf) else
               flags.get(c[1:], False) == (c[0] == "+") for c in cond)


def check_includes(root, libs, boards, table=None):
    """Errors: a source of the source trees (outside third-party code) includes a header that some board leaves out
    while it
    builds the including file - a gated library (no include path) or a file of a gated path (which may include gated
    library headers itself) - so that board would not compile.  Such a file may include only headers built on every
    board that builds it, and the thin headers (`headers` of an entry: declarations present in every build), which are
    themselves checked as always-built files.  `boards` is the list of board flag sets, `table` the feature table
    (project_config.FEATURES when None)."""
    dirs, lib_cond, thin = gate_tables(libs, project_config.FEATURES if table is None else table)
    index = lib_header_index(root, libs)
    lib_roots = {os.path.relpath(p, root).replace(os.sep, "/") + "/": lib for lib, p in libs.items()}

    def libs_of_file(rel):
        """Library that holds `rel` (None outside the library trees)."""
        return next((lib for prefix, lib in lib_roots.items() if rel.startswith(prefix)), None)

    errors = []
    for path, rel in source_files(root):
        own = frozenset() if rel in thin else file_conditions(rel, dirs, lib_cond, libs_of_file)
        built_on = [f for f in boards if holds(own, f)]
        with open(path, encoding="utf-8", errors="replace") as f:
            for inc in _INCLUDE_RE.findall(f.read()):
                cond = include_conditions(root, rel, inc, index, dirs, lib_cond, thin)
                if cond and any(not holds(cond, f) for f in built_on):
                    errors.append("%s: includes %s, built only with %s (feature gated)"
                                  % (rel, inc, " ".join(sorted(map(str, cond - own)))))
    for header in sorted(thin):
        if not os.path.isfile(os.path.join(root, header)):
            errors.append("features.py: thin header %s does not exist" % header)
    return errors


# Fixture of the include check self-test (platform/test/scripts/check_includes/): its feature table, the boards and the
# exact
# errors expected.  Feature "f" gates src/gated/ (thin header src/gated/thin.h) and library gatedlib; "f" and "g"
# share library anylib (libs_any); entry "o" holds src/off/, built only while "f" is off.
_INCLUDE_FIXTURE = "test/scripts/check_includes"
_INCLUDE_TABLE = {
    "f": {"requires": ["f"], "dirs": ["src/gated/"], "libs": ["gatedlib"], "libs_any": ["anylib"],
          "headers": ["src/gated/thin.h"], "planned": set()},
    "g": {"requires": ["g"], "dirs": ["src/g/"], "libs": [], "libs_any": ["anylib"], "planned": set()},
    "o": {"requires": [], "requires_off": ["f"], "dirs": ["src/off/"], "libs": [], "planned": set()},
}
_INCLUDE_BOARDS = [{"f": True, "g": False}, {"f": False, "g": False}, {"f": False, "g": True}]
_INCLUDE_EXPECTED = [
    "src/always.cpp: includes gated/x.h, built only with +f (feature gated)",
    "src/always.cpp: includes lib_gated.h, built only with +f (feature gated)",
    "src/always.cpp: includes lib_gated.hpp, built only with +f (feature gated)",
    "src/always.cpp: includes lib_any.h, built only with any(+f | +g) (feature gated)",
    "src/gated/thin.h: includes lib_gated.h, built only with +f (feature gated)",
    "src/off/only_off.cpp: includes lib_gated.h, built only with +f (feature gated)",
]
# lib_ignore of each fixture board (features_base.excluded on the fixture table): gatedlib where f is off, anylib only
# where
# neither f nor g is on.
_EXCLUDED_EXPECTED = [[], ["anylib", "gatedlib"], ["gatedlib"]]


def include_self_test(root):
    """Errors of the include check self-test (empty = passed): on the fixture tree the check reports exactly the
    expected includes (gated header and library from an always-built file, a gated library from a thin header and
    from a `requires_off` file, a `libs_any` library from an always-built file) and none of the allowed ones (thin
    header, ungated library, same-gate include, a `libs_any` library from a file of one of its entries); the
    lib_ignore lists of the fixture boards then hold the `libs_any` library only where none of its entries is on."""
    fixture = os.path.join(root, _INCLUDE_FIXTURE)
    got = check_includes(fixture, library_dirs(fixture), _INCLUDE_BOARDS, _INCLUDE_TABLE)
    if got != _INCLUDE_EXPECTED:
        return ["include check self-test: got %s, expected %s" % (got, _INCLUDE_EXPECTED)]
    excl = [features_base.excluded(b, _INCLUDE_TABLE)[1] for b in _INCLUDE_BOARDS]
    if excl != _EXCLUDED_EXPECTED:
        return ["include check self-test: lib_ignore %s, expected %s" % (excl, _EXCLUDED_EXPECTED)]
    return []


# Features whose headers --report-includes looks for (LVGL and UI, SmartPanel, assets).
_REPORT_FEATURES = ("display", "smartpanel", "assets")


def report_includes(root, libs):
    """Lines "file: header" of always-built sources that include a header of a _REPORT_FEATURES entry."""
    names = set()
    paths = set()
    dirs = []
    for key in _REPORT_FEATURES:
        entry = project_config.FEATURES[key]
        dirs += entry["dirs"]
        for lib in entry["libs"] + entry.get("libs_any", []):
            if lib == "lvgl":
                names.add("lvgl.h")
            elif lib in libs:
                names.update(os.path.basename(h)
                             for h in glob.glob(os.path.join(libs[lib], "**", "*.h"), recursive=True))
        for d in entry["dirs"]:
            if d.endswith("/"):
                for h in glob.glob(os.path.join(root, d, "**", "*.h"), recursive=True):
                    tree = next((t for t in project_config.INCLUDE_ROOTS if d.startswith(t + "/")), "")
                    paths.add(os.path.relpath(h, os.path.join(root, tree)).replace(os.sep, "/"))
    lines = []
    for path, rel in source_files(root, project_config.INCLUDE_ROOTS):
        if any(rel == d or rel.startswith(d) for d in dirs):
            continue
        with open(path, encoding="utf-8", errors="replace") as f:
            for inc in _INCLUDE_RE.findall(f.read()):
                if inc in paths or os.path.basename(inc) in names:
                    lines.append("%s: %s" % (rel, inc))
    return lines


# LCD timing constants of src/bsp/board.h come only from the board spec (Z-874, audit A1-12): a kLcd* constant
# assigned a number or a boolean literal there is a board fact outside src/bsp/boards/.
_LCD_LITERAL_RE = re.compile(r"\bconstexpr\s+[\w:]+\s+(kLcd\w*)\s*=\s*(?:[-+]?\d|true\b|false\b)")
_LCD_FIXTURE = "test/scripts/check_lcd"
# Fixture of the target test rule self-test: a chip test in src/ and the same test in the board description.
_TARGET_TEST_FIXTURE = "test/scripts/check_target_tests"


def check_lcd_literals(root, rel=project_config.BOARD_HEADER):
    """Errors for kLcd* constants with a literal value in `rel` (comments ignored)."""
    path = os.path.join(root, rel)
    if not os.path.isfile(path):
        return []
    errors = []
    with open(path, encoding="utf-8") as f:
        for n, line in enumerate(f, 1):
            m = _LCD_LITERAL_RE.search(code_part(line))
            if m:
                errors.append("%s:%d: %s is a literal; LCD timings come from the board spec (kDisplay)"
                              % (rel, n, m.group(1)))
    return errors


def lcd_self_test(root):
    """Errors of the LCD literal rule self-test (empty = passed): the bad fixture gives exactly its two literal
    constants, the good one none."""
    fx = os.path.join(root, _LCD_FIXTURE)
    bad = check_lcd_literals(fx, "board_bad.h")
    want = ["board_bad.h:3: kLcdPclkHz is a literal; LCD timings come from the board spec (kDisplay)",
            "board_bad.h:4: kLcdPclkActiveNeg is a literal; LCD timings come from the board spec (kDisplay)"]
    if bad != want or check_lcd_literals(fx, "board_good.h"):
        return ["LCD literal self-test: got %s" % (bad + check_lcd_literals(fx, "board_good.h"))]
    return []


def target_tests_self_test(root):
    """Errors of the target test rule self-test (empty = passed): in the fixture tree a chip test in src/ is reported
    with its line, and the same line in the board description (platform/lib/core/board_base/, lib/core/board_spec/,
    src/bsp/boards/) is not; the stale-entry errors of the real allow-list do not apply to the fixture."""
    got = [e for e in check_target_tests(os.path.join(root, _TARGET_TEST_FIXTURE)) if "allowed entry" not in e]
    want = ["src/bad.cpp:2: PSRAM or chip test outside the board description (G8): "
            "const bool s3 = spec.chip == board_model::Chip::Esp32S3;"]
    if got != want:
        return ["target test self-test: got %s" % got]
    return []


def main():
    """Runs every check from the current directory (or the include report); returns the exit code."""
    root = project_paths.PROJECT_DIR
    tools = project_paths.TOOLS_ROOT
    if "--report-includes" in sys.argv[1:]:
        for line in report_includes(root, library_dirs(root)):
            print(line)
        return 0
    try:
        ini = board_features.Ini(root)
        libs = library_dirs(root)
        errors = check_envs(root, ini)
        errors += board_features.check_all(root)
        errors += check_table(root, libs)
        entries = gated_entries(root, ini)
        errors += check_includes(root, libs, with_link_variants(env_flag_sets(root, ini)))
        errors += include_self_test(tools)
        errors += project_config.extra_target_errors(root)
        errors += check_target_tests(root)
        errors += check_env_literals(root, getattr(project_config, PRODUCT_ENV_ALLOWED, None))
        errors += check_psram_caps(root)
        errors += check_flash_map(root)
        errors += check_flash_direct(root, tools)
        errors += check_flash_io(ini, tools)
        errors += check_tcp_connect(root)
        errors += check_cpu_clock(root)
        errors += check_rx_only.errors(root, project_config.INCLUDE_ROOTS)
        errors += check_spec_fields(root)
        errors += check_entry_names(root)
        errors += check_chip_drivers(root)
        errors += check_sniff_envs(root, ini)
        # op. 2026-11-02: the startupPortal switch is never set by a tracked ini file (public images have it off).
        errors += features_base.startup_portal_errors(project_config.FEATURES,
                                                      {e: ini.flags(e) for e in ini.env_board_dir})
        errors += feature_page_errors()
        errors += check_board_names(root)
        errors += check_images(root)
        errors += check_lcd_literals(root)
        errors += lcd_self_test(tools)
        errors += target_tests_self_test(tools)
        errors += check_platform_clean.check(tools)
    except (board_features.SpecError, OSError) as exc:
        errors = [str(exc)]
        entries = []
    for error in errors:
        print("check_targets: %s" % error)
    if errors:
        return 1
    print("check_targets: OK – %d board env(s), %d feature entries, %d gated by some env"
          % (len(ini.env_board_dir), len(project_config.FEATURES), len(entries)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
