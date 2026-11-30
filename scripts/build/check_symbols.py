# Symbol check of a built image: the code a board spec switches off must not be linked into its firmware.
#
#   python3 platform/scripts/build/check_symbols.py                   every env of the ini files with a build output
#   python3 platform/scripts/build/check_symbols.py --env <env> ... [--version V]   these envs (a missing build output
# is an
#                                                            error), the set of version V instead of the default
#   python3 platform/scripts/build/check_symbols.py --self-test       the parsers and rules on
# project_config.SYMBOL_FIXTURE_DIR
#
# Python stdlib; the project directory comes from project_paths.py.  The build output of an env is the set
# bin/<variant>/<env>/<version>/
# (platform/scripts/build/bin_layout.py: --version, else the `current` link, else the highest version present):
# firmware.map (GNU ld map) or, without a map, firmware.elf read with the toolchain `nm` (copy_bins.py copies the ELF).
# The rules are product data (project_config.SYMBOL_RULES), the spec flags come from the board spec of the env
# (board_features.parse_flags, G8).  platform/scripts/build/check_targets.py (run by verify.sh) calls
# check_built() and self_test(), so the check runs whenever a build output exists and is skipped otherwise; the
# operator runs it with --env after a build.  Prints every problem and exits 1; exits 0 with a summary.

import glob
import os
import re
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bin_layout  # noqa: E402
import board_features  # noqa: E402
import project_config  # noqa: E402
import project_paths  # noqa: E402

# Most offending symbols listed per env and rule (the count is always given).
_LIST_MAX = 8
# Start of the part of a GNU ld map that lists what was linked (the discarded sections come before it).
_MAP_LINKED = "Linker script and memory map"
# A symbol definition line of the map: address and name alone ("  0x400d1234   lua_pushnil").
_MAP_SYMBOL_RE = re.compile(r"^\s+0x[0-9a-fA-F]+\s+([A-Za-z_][\w.$]*)\s*$")
# An input section line of the map (" .text.lua_pushnil" with -ffunction-sections): the name after the kind.
_MAP_SECTION_RE = re.compile(r"^ \.(?:text|literal|rodata|data|bss|sdata|sbss|iram1|dram1|flash\.text|flash\.rodata)"
                             r"\.([A-Za-z_][\w$]*)")
# Toolchain nm of the ESP32 targets (PlatformIO package), tried before `nm` of PATH.
_PIO_CORE = os.environ.get("PLATFORMIO_CORE_DIR", os.path.expanduser("~/.platformio"))
_NM_GLOB = os.path.join(_PIO_CORE, "packages", "toolchain-xtensa-esp*", "bin", "xtensa-*-elf-nm")
# Fixtures of the self-test: a map and an nm listing, each holding Lua and LVGL symbols, and the expected names.


def map_symbols(text):
    """Names linked according to GNU ld map `text`: symbol definitions and input section names after
    "Linker script and memory map" (discarded sections and archive references before it are not linked)."""
    start = text.find(_MAP_LINKED)
    if start < 0:
        return set()
    names = set()
    for line in text[start:].split("\n"):
        m = _MAP_SYMBOL_RE.match(line) or _MAP_SECTION_RE.match(line)
        if m:
            names.add(m.group(1))
    return names


def nm_symbols(text):
    """Names of the defined symbols of `nm --defined-only` output `text` ("<address> <type> <name>")."""
    names = set()
    for line in text.split("\n"):
        parts = line.split()
        if len(parts) == 3:
            names.add(parts[2])
    return names


def find_nm():
    """Path of an nm that reads the firmware ELF (toolchain first, then PATH); None when there is none."""
    for path in sorted(glob.glob(_NM_GLOB)):
        if os.access(path, os.X_OK):
            return path
    return shutil.which("nm")


def image_symbols(out_dir):
    """(names, source) of the build output in `out_dir`: the map when present, else the ELF through nm.
    (None, reason) when there is no output or no nm for the ELF."""
    map_path = os.path.join(out_dir, "firmware.map")
    if os.path.isfile(map_path):
        with open(map_path, encoding="utf-8", errors="replace") as f:
            return map_symbols(f.read()), map_path
    elf_path = os.path.join(out_dir, "firmware.elf")
    if not os.path.isfile(elf_path):
        return None, "no firmware.map or firmware.elf in %s" % out_dir
    nm = find_nm()
    if nm is None:
        return None, "no nm to read %s" % elf_path
    # Bounded run: nm of a 40 MB ELF takes well under a second.
    result = subprocess.run([nm, "--defined-only", elf_path], capture_output=True, text=True, timeout=120,
                            check=False)
    if result.returncode != 0:
        return None, "%s failed on %s: %s" % (nm, elf_path, result.stderr.strip())
    return nm_symbols(result.stdout), elf_path


def violations(flags, names):
    """Error texts of `names` against the rules of a board with `flags` (dict name -> bool): one per broken rule
    with the count and the first offending names."""
    errors = []
    for flag, what, regex in project_config.SYMBOL_RULES:
        if flags.get(flag, False):
            continue
        hits = sorted(n for n in names if regex.search(n))
        if hits:
            errors.append("%d %s symbol(s) linked without the %s feature: %s%s"
                          % (len(hits), what, flag, ", ".join(hits[:_LIST_MAX]), ", ..." if len(hits) > _LIST_MAX
                             else ""))
    return errors


def env_flags(root, ini, env_name):
    """Spec flags of env `env_name` (board of its -D<BOARD_MACRO>, test env switches of its flags); raises
    board_features.SpecError."""
    build_flags = ini.flags(env_name)
    board = board_features.flag_value(build_flags, project_config.BOARD_MACRO)
    if board is None:
        raise board_features.SpecError("%s: no -D%s in build_src_flags" % (env_name, project_config.BOARD_MACRO))
    return board_features.parse_flags(root, board, build_flags)


def set_dir(root, env_name, version=None):
    """(directory, None) of the build set of env `env_name` (bin_layout.resolve_set: version, current, highest);
    (None, reason) when the env has no such set."""
    try:
        return bin_layout.resolve_set(root, env_name, version), None
    except bin_layout.LayoutError as exc:
        return None, str(exc)


def check_env(root, ini, env_name, required, version=None):
    """(errors, checked) of one env: its build output (set of `version`, else the default) against its spec.
    Without an output the env is skipped (an error when `required`)."""
    out_dir, source = set_dir(root, env_name, version)
    names = None
    if out_dir is not None:
        names, source = image_symbols(out_dir)
    if names is None:
        return (["%s: %s" % (env_name, source)] if required else []), False
    try:
        flags = env_flags(root, ini, env_name)
    except (board_features.SpecError, OSError) as exc:
        return ["%s: %s" % (env_name, exc)], False
    rel = os.path.relpath(source, root)
    return ["%s (%s): %s" % (env_name, rel, e) for e in violations(flags, names)], True


def check_built(root, envs=None, version=None):
    """(errors, checked count) of `envs` (every env of the ini files when None; those without a build output are
    skipped then), each with its set of `version` (default set when None)."""
    ini = board_features.Ini(root)
    errors, checked = [], 0
    for env_name in (envs if envs is not None else ini.envs()):
        env_errors, done = check_env(root, ini, env_name, envs is not None, version)
        errors += env_errors
        checked += 1 if done else 0
    return errors, checked


def _read_fixture(root, name):
    """Text of fixture file `name` of the self-test."""
    with open(os.path.join(root, project_config.SYMBOL_FIXTURE_DIR, name), encoding="utf-8") as f:
        return f.read()


def self_test(root):
    """Errors of the self-test (empty = passed), with the fixtures below `root`: the map and nm parsers give the
    expected names of the fixtures and the product's rules flag exactly the symbols of its cases
    (project_config.SYMBOL_RULE_CASES: flags, expected errors).  A product without a fixture directory
    (SYMBOL_FIXTURE_DIR None) or without rules has nothing to run: passed."""
    errors = []
    if not project_config.SYMBOL_FIXTURE_DIR or not project_config.SYMBOL_RULES:
        return errors
    expected = set(_read_fixture(root, "expected.txt").split())
    for parser, name in ((map_symbols, "firmware.map"), (nm_symbols, "firmware.nm")):
        got = parser(_read_fixture(root, name))
        if got != expected:
            errors.append("self-test %s: parsed %s, expected %s" % (name, sorted(got), sorted(expected)))
    names = map_symbols(_read_fixture(root, "firmware.map"))
    for flags, want in project_config.SYMBOL_RULE_CASES:
        got = violations(flags, names)
        if got != want:
            errors.append("self-test rules %s: got %s, expected %s" % (flags, got, want))
    return errors


def main(argv):
    """Command line (see the file header); returns the exit code."""
    root = project_paths.PROJECT_DIR
    if argv == ["--self-test"]:
        errors = self_test(root)
        for error in errors:
            print("check_symbols: %s" % error)
        print("check_symbols: self-test %s" % ("FAILED" if errors else "OK"))
        return 1 if errors else 0
    envs, version = None, None
    # --version V (last two arguments) picks the set of that version in every named env.
    if len(argv) >= 2 and argv[-2] == "--version":
        version, argv = argv[-1], argv[:-2]
    if argv or version:
        if not argv or argv[0] != "--env" or len(argv) < 2:
            sys.stderr.write("usage: check_symbols.py [--env <env> ... [--version V]] | --self-test\n")
            return 2
        envs = argv[1:]
    try:
        errors, checked = check_built(root, envs, version)
    except (board_features.SpecError, OSError) as exc:
        errors, checked = [str(exc)], 0
    for error in errors:
        print("check_symbols: %s" % error)
    if errors:
        return 1
    print("check_symbols: OK – %d env(s) with a build output checked" % checked)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
