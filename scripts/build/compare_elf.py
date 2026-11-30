#!/usr/bin/env python3
# Compares two firmware ELFs and prints only what differs: proof that a change which should not alter the image did
# not (Z-927). Build tool, run by hand or from a stage check; no PlatformIO needed, only the toolchain binutils.
#
# Compared: sizes of the allocated sections; symbols with sizes (name, type, size, never the address); a hash per
# function of its disassembly with addresses masked; the .init_array order mapped to symbols; the layout of the symbols
# in the .rtc* sections; the embedded web hash (web::gen::kAssetsHash, read through web::assets_hash()).
# Not compared: debug sections, data bytes (so FW_VERSION_STR, FW_BUILD_TIME_STR and FW_GIT_REV_STR are ignored, but a
# longer FW_GIT_REV_STR, e.g. "-dirty", still moves section sizes), and literal pools: they lie outside the function
# symbols, so a changed constant loaded with l32r is not seen by the function hash.
# Noise (Z-927): the workspace_dir path enters .flash.rodata through __FILE__ in LVGL, so a baseline compare needs a
# workspace_dir of equal length. Once the layout moves, "code" lists false positives (literals inside a function symbol
# decode as instructions) and call relaxation and COMDAT choice change symbol sizes; judge those lines one by one.
#
# Usage:
#   compare_elf.py [--baseline-version V] [--baseline-root DIR] [--new-version V] <env | old.elf new.elf> ...
#   compare_elf.py --parse <log>
# An env compares bin/*/<env>/<baseline version>/firmware.elf under the baseline root (default <project>/bin) with the
# highest other version (or --new-version) under <project>/bin. ELF paths come in pairs: old, then new.
# Toolchain: $PLATFORMIO_CORE_DIR or ~/.platformio, packages/toolchain-xtensa-esp-elf, then toolchain-xtensa-<chip>,
# then PATH.
# Log: /tmp/panel-compare-elf.log (every difference; the screen shows the first kMaxLines of each comparison).
# Exit codes: 0 no difference; 1 differences; 2 usage error, missing ELF, unreadable ELF or missing tool.
"""Compares two firmware ELFs, printing only the differences."""

import argparse
import collections
import difflib
import glob
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bin_layout  # noqa: E402
import project_paths  # noqa: E402

ROOT = project_paths.PROJECT_DIR
LOG_FILE = "/tmp/panel-compare-elf.log"
# Image every espPlatform extraction stage is measured against: built at b7b36629 (op. 2026-10-31, Z-927).
DEFAULT_BASELINE = "0.5.62"
# A real difference can list thousands of functions; the first lines tell the kind, the rest is in the log.
kMaxLines = 60
SHF_ALLOC = 0x2
# App code starts here on the ESP32-S3 flash map; the ESP32 maps it at 0x400D0000.
S3_FLASH_TEXT_MIN = 0x42000000
ASSETS_HASH_FUNC = "_ZN3web11assets_hashEv"
ASSETS_HASH_MAX = 64

_INSN = re.compile(r"^\s*([0-9a-f]+):\t([0-9a-f ]*)\t(.*)$")
_TARGET = re.compile(r"\b[0-9a-f]+ <([^>+]+)(\+0x[0-9a-f]+)?>")
_L32R_TARGET = re.compile(r"\bl32r\s+\S+\s+([0-9a-f]+)\b")

Section = collections.namedtuple("Section", "name addr size type flags offset")
Symbol = collections.namedtuple("Symbol", "addr size type name")
Image = collections.namedtuple("Image", "sections symbols functions init_array rtc assets_hash")


class CompareError(Exception):
    """An input or tool problem: the comparison cannot be made (exit code 2)."""


def read_sections(data):
    """Returns the section list of an ELF32 little-endian image; raises CompareError when it is not one."""
    if len(data) < 52 or data[:6] != b"\x7fELF\x01\x01":
        raise CompareError("not an ELF32 little-endian file")
    shoff = struct.unpack_from("<I", data, 32)[0]
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", data, 46)
    if shentsize < 40 or shnum == 0 or shstrndx >= shnum or shoff + shentsize * shnum > len(data):
        raise CompareError("damaged section table")
    raw = [struct.unpack_from("<10I", data, shoff + i * shentsize) for i in range(shnum)]
    strtab = raw[shstrndx][4]
    sections = []
    for name, stype, flags, addr, offset, size, *_ in raw:
        end = data.index(b"\0", strtab + name)
        sections.append(Section(data[strtab + name:end].decode("ascii", "replace"), addr, size, stype, flags, offset))
    return sections


def read_at(data, sections, addr, size):
    """Returns `size` file bytes at memory address `addr`, or None when no section with file content holds them."""
    for sec in sections:
        if sec.type not in (0, 8) and sec.flags & SHF_ALLOC and sec.addr <= addr and addr + size <= sec.addr + sec.size:
            start = sec.offset + addr - sec.addr
            return data[start:start + size]
    return None


def chip_of(sections):
    """Returns the toolchain chip name from where .flash.text is mapped; raises CompareError without that section."""
    for sec in sections:
        if sec.name == ".flash.text":
            return "esp32s3" if sec.addr >= S3_FLASH_TEXT_MIN else "esp32"
    raise CompareError("no .flash.text section")


def find_tool(chip, tool, core=None):
    """Returns the path of xtensa-<chip>-elf-<tool>, the package the build uses first; raises CompareError if none."""
    core = core or os.environ.get("PLATFORMIO_CORE_DIR") or os.path.expanduser("~/.platformio")
    name = "xtensa-%s-elf-%s" % (chip, tool)
    for package in ("toolchain-xtensa-esp-elf", "toolchain-xtensa-%s" % chip):
        found = glob.glob(os.path.join(core, "packages", package, "bin", name))
        if found:
            return found[0]
    path = shutil.which(name)
    if path:
        return path
    raise CompareError("%s not found under %s/packages or in PATH" % (name, core))


def run_tool(args):
    """Runs a toolchain command and returns its stdout; raises CompareError when it fails."""
    try:
        return subprocess.run(args, check=True, capture_output=True, text=True, errors="replace").stdout
    except (OSError, subprocess.CalledProcessError) as exc:
        raise CompareError("%s failed: %s" % (args[0], exc)) from exc


def disassemble(chip, path):
    """Returns objdump -d text of `path`. The .xt.* property tables are dropped from a temporary copy first: with them
    objdump prints whole object files as raw words (measured on 0.5.62: 220000 of 769000 lines on the ESP32-S3)."""
    with tempfile.TemporaryDirectory() as tmp:
        copy = os.path.join(tmp, "stripped.elf")
        run_tool([find_tool(chip, "objcopy"), "-R", ".xt.prop", "-R", ".xt.lit", "-R", ".xt.insn", path, copy])
        return run_tool([find_tool(chip, "objdump"), "-d", copy])


def parse_nm(text):
    """Parses `nm -S` output into Symbols; a symbol without a size gets size 0."""
    symbols = []
    for line in text.splitlines():
        cols = line.split()
        if len(cols) == 4:
            symbols.append(Symbol(int(cols[0], 16), int(cols[1], 16), cols[2], cols[3]))
        elif len(cols) == 3:
            symbols.append(Symbol(int(cols[0], 16), 0, cols[1], cols[2]))
    return symbols


def normalize_insn(text, func):
    """Returns one instruction text with its addresses masked, so that moved code in function `func` still compares
    equal: a direct call keeps the target name, a branch inside `func` keeps its offset, an l32r loses its target
    and loaded value."""
    if text.startswith("l32r"):
        return text.split(",")[0] + ", *"

    def mask(match):
        """Maps one `addr <sym+off>` operand to its address-free form."""
        base, offset = match.group(1), match.group(2)
        if offset is None:
            return "<%s>" % base
        return "<+%s>" % offset[1:] if base == func else "<*>"

    return _TARGET.sub(mask, text)


def function_hashes(disasm, symbols):
    """Returns {function name: sorted hashes} from objdump -d text; several local functions may share a name."""
    funcs = {s.addr: s for s in sorted(symbols, key=lambda s: s.name) if s.type in "tTwW" and s.size > 0}
    bodies = collections.defaultdict(list)
    current, end = None, 0
    for line in disasm.splitlines():
        match = _INSN.match(line)
        if not match:
            continue
        addr = int(match.group(1), 16)
        if addr in funcs:
            current, end = funcs[addr], addr + funcs[addr].size
        elif addr >= end:
            current = None
        if current is not None:
            bodies[current].append(normalize_insn(match.group(3) or match.group(2).strip(), current.name))
    hashes = collections.defaultdict(list)
    for sym, body in bodies.items():
        hashes[sym.name].append(hashlib.blake2b("\n".join(body).encode(), digest_size=8).hexdigest())
    return {name: sorted(values) for name, values in hashes.items()}


def init_array_names(data, sections, symbols):
    """Returns the .init_array entries in order, as symbol names ("?" for an address without a function symbol)."""
    by_name = {s.name: s.addr for s in symbols}
    start, end = by_name.get("__init_array_start"), by_name.get("__init_array_end")
    if start is None or end is None:
        return []
    raw = read_at(data, sections, start, end - start)
    if raw is None:
        return []
    by_addr = {s.addr: s.name for s in sorted(symbols, key=lambda s: s.name, reverse=True) if s.type in "tTwW"}
    return [by_addr.get(ptr, "?") for ptr, in struct.iter_unpack("<I", raw[:len(raw) & ~3])]


def rtc_layout(sections, symbols):
    """Returns "section+offset size name" for each sized symbol in a .rtc* section, in layout order."""
    rows = []
    for sec in sections:
        if sec.name.startswith(".rtc") and sec.flags & SHF_ALLOC:
            for sym in symbols:
                if sym.size > 0 and sec.addr <= sym.addr < sec.addr + sec.size:
                    rows.append((sec.name, sym.addr - sec.addr, sym.size, sym.name))
    return ["%s+%#x %d %s" % row for row in sorted(rows)]


def assets_hash(data, sections, symbols, disasm):
    """Returns the web hash string: the first l32r of web::assets_hash() loads its pointer. None when not found."""
    func = next((s for s in symbols if s.name == ASSETS_HASH_FUNC), None)
    if func is None:
        return None
    for line in disasm.splitlines():
        match = _INSN.match(line)
        if match and func.addr <= int(match.group(1), 16) < func.addr + func.size:
            target = _L32R_TARGET.search(match.group(3))
            if target:
                word = read_at(data, sections, int(target.group(1), 16), 4)
                text = read_at(data, sections, struct.unpack("<I", word)[0], ASSETS_HASH_MAX) if word else None
                return text.split(b"\0")[0].decode("ascii", "replace") if text else None
    return None


def load_image(path):
    """Reads one ELF with the toolchain; returns (chip, Image). Raises CompareError on any problem."""
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError as exc:
        raise CompareError("%s: %s" % (path, exc)) from exc
    try:
        sections = read_sections(data)
        chip = chip_of(sections)
    except CompareError as exc:
        raise CompareError("%s: %s" % (path, exc)) from exc
    symbols = parse_nm(run_tool([find_tool(chip, "nm"), "-S", path]))
    disasm = disassemble(chip, path)
    sizes = {s.name: s.size for s in sections if s.flags & SHF_ALLOC}
    counts = collections.Counter((s.name, s.type, s.size) for s in symbols if s.size > 0)
    return chip, Image(sizes, counts, function_hashes(disasm, symbols), init_array_names(data, sections, symbols),
                       rtc_layout(sections, symbols), assets_hash(data, sections, symbols, disasm))


def diff_sections(old, new):
    """Returns the difference lines of two {section: size} maps."""
    out = []
    for name in sorted(set(old) | set(new)):
        if old.get(name) != new.get(name):
            out.append("section %s: %s -> %s" % (name, old.get(name, "absent"), new.get(name, "absent")))
    return out


def diff_symbols(old, new):
    """Returns the difference lines of two Counters of (name, type, size)."""
    removed, added = old - new, new - old
    out = ["symbol - %s %s %d" % (n, t, s) for (n, t, s) in sorted(removed.elements())]
    return out + ["symbol + %s %s %d" % (n, t, s) for (n, t, s) in sorted(added.elements())]


def diff_functions(old, new):
    """Returns one line per function present in both images whose masked code differs (a missing one is a symbol)."""
    return ["code %s" % name for name in sorted(set(old) & set(new)) if old[name] != new[name]]


def diff_lists(label, old, new):
    """Returns +/- lines of two ordered lists, so that a reordering shows as one entry removed and added."""
    out = []
    for line in difflib.ndiff(old, new):
        if line[:2] in ("- ", "+ "):
            out.append("%s %s" % (label, line))
    return out


def diff_images(old, new):
    """Returns every difference line between two Images; empty when they compare equal."""
    out = diff_sections(old.sections, new.sections) + diff_symbols(old.symbols, new.symbols)
    out += diff_functions(old.functions, new.functions)
    out += diff_lists("init_array", old.init_array, new.init_array) + diff_lists("rtc", old.rtc, new.rtc)
    if old.assets_hash != new.assets_hash:
        out.append("web hash: %s -> %s" % (old.assets_hash, new.assets_hash))
    return out


def env_elves(env, baseline_root, baseline, new_version):
    """Returns (old ELF, new ELF) of an env per the header rule; raises CompareError when one is missing."""
    # A baseline built before the env got custom_bin_path lies under the env name, a newer one under that path.
    try:
        paths = sorted({env, bin_layout.env_path(ROOT, env)})
    except bin_layout.LayoutError as exc:
        raise CompareError(str(exc)) from None
    old = [p for d in paths for p in glob.glob(os.path.join(baseline_root, "*", d, baseline, "firmware.elf"))]
    if not old:
        raise CompareError("%s: no baseline %s under %s" % (env, baseline, baseline_root))
    found = [p for d in paths for p in glob.glob(os.path.join(ROOT, "bin", "*", d, new_version or "*", "firmware.elf"))]
    versions = {os.path.basename(os.path.dirname(p)): p for p in found if not os.path.samefile(p, old[0])}
    versions = {v: p for v, p in versions.items() if bin_layout.is_version(v)}
    if not versions:
        raise CompareError("%s: no new image under %s/bin" % (env, ROOT))
    return old[0], versions[max(versions, key=bin_layout.version_key)]


def targets(args):
    """Turns the positional arguments into (label, old ELF, new ELF); raises CompareError on an odd ELF count."""
    elves = [a for a in args.target if a.endswith(".elf")]
    if len(elves) % 2:
        raise CompareError("ELF paths come in pairs: old new")
    pairs = [("%s vs %s" % pair, *pair) for pair in zip(elves[::2], elves[1::2])]
    for env in (a for a in args.target if not a.endswith(".elf")):
        pairs.append((env, *env_elves(env, args.baseline_root, args.baseline_version, args.new_version)))
    return pairs


def compare_pair(old_path, new_path):
    """Returns the difference lines of two ELF files; raises CompareError when their chips differ."""
    old_chip, old = load_image(old_path)
    new_chip, new = load_image(new_path)
    if old_chip != new_chip:
        raise CompareError("%s against %s images" % (old_chip, new_chip))
    return diff_images(old, new)


def parse_log(path):
    """Prints the summary lines of an existing log; returns the exit code recorded by its totals line."""
    try:
        with open(path, encoding="utf-8") as f:
            lines = f.read().splitlines()
    except OSError as exc:
        raise CompareError("%s: %s" % (path, exc)) from exc
    summary = [line for line in lines if line.startswith(("OK ", "FAIL ", "TOTAL "))]
    print("\n".join(summary))
    return 1 if any(line.startswith("FAIL ") for line in summary) else 0


def report(pairs, log):
    """Compares each pair, writes all to `log`, prints differences up to kMaxLines; returns the exit code."""
    failed = 0
    for label, old, new in pairs:
        lines = compare_pair(old, new)
        result = "FAIL %s: %d differences" % (label, len(lines)) if lines else "OK %s" % label
        log.write("\n".join(lines + [result]) + "\n")
        print("\n".join(lines[:kMaxLines] + (["... %d more in %s" % (len(lines) - kMaxLines, LOG_FILE)]
                                              if len(lines) > kMaxLines else []) + [result]))
        failed += bool(lines)
    total = "TOTAL %d compared, %d differ" % (len(pairs), failed)
    log.write(total + "\n")
    print(total)
    return 1 if failed else 0


def main(argv=None):
    """Command line entry; returns the exit code from the header."""
    parser = argparse.ArgumentParser(description="Prints the differences between two firmware ELFs.")
    parser.add_argument("target", nargs="*", help="env name, or a pair of ELF paths: old new")
    parser.add_argument("--baseline-version", default=DEFAULT_BASELINE)
    parser.add_argument("--baseline-root", default=os.path.join(ROOT, "bin"))
    parser.add_argument("--new-version")
    parser.add_argument("--parse", metavar="LOG")
    args = parser.parse_args(argv)
    if bool(args.parse) == bool(args.target):
        parser.print_usage(sys.stderr)
        return 2
    try:
        if args.parse:
            return parse_log(args.parse)
        pairs = targets(args)
        with open(LOG_FILE, "w", encoding="utf-8") as log:
            return report(pairs, log)
    except (CompareError, OSError) as exc:
        print("error: %s" % exc, file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
