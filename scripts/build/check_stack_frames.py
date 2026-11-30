#!/usr/bin/env python3
# Stack frame check of a built image: every function of the checked namespaces must have a frame of at most the limit
# of its namespace (kLimits), decoded from the Xtensa `entry` instruction at the function's own address.  web:: runs
# on the httpd task (8 KB stack): inlined section builders once made handle_status() 6032 B and overflowed it (Z-540,
# 0.3.6).  config_store:: runs on the loopTask and on every task that reads settings, net:: on the 6 KB net task:
# Settings temporaries once made their frames 1-4 KB (Z-541, Z-544, 0.3.9).  Called by build_all.sh for every env;
# also usable by hand:
#
#   python3 platform/scripts/build/check_stack_frames.py bin/<lite|full|tfbus>/<env>/<version>/firmware.elf [...]
#
# The frame is read from the ELF bytes at the symbol address (symbol table address and size), not from a disassembly:
# objdump printed the start of some functions as data and the old parser took the next `entry` of another function
# (Z-922: 7696 B and 8920 B reported for 64 B and 128 B frames).  No chip-specific objdump is needed; c++filt only
# demangles names.  A function whose first instruction is not `entry` has no frame of its own ("no entry", e.g. a
# CALL0 helper) and is listed, not checked.
#
# Exit code 0 when every frame fits, 1 when one does not, 2 when the tools or the ELF are missing or unreadable.

import glob
import os
import shutil
import struct
import subprocess
import sys

# (demangled prefix, mangled namespace marker, largest frame in bytes).  web:: 2048: the deepest handler chain (handler
# + section + ArduinoJson + send) must stay well inside the 8 KB httpd stack.  config_store:: and net:: 1024: their
# callers have 4-6 KB stacks and the Wi-Fi/IDF chain below them needs about 4 KB (docs/stack-audit.md R1, R4).
# power_manager:: 1024: tick() runs on loopTask and request() on httpd, with a 1 KB Settings temporary in reach
# (audit A1-06, Z-874).
kLimits = (("web::", "N3web", 2048), ("config_store::", "N12config_store", 1024), ("net::", "N3net", 1024),
           ("power_manager::", "N13power_manager", 1024))

# ELF facts (System V gABI): 32-bit little-endian class/data, section types, symbol type FUNC.
kElfClass32 = 1
kElfDataLsb = 1
kEmXtensa = 94
kShtSymtab = 2
kShtNobits = 8
kSttFunc = 2
# Xtensa ISA: ENTRY is the 24-bit RRI12 form op0=6, n=3, m=0 (low byte 0x36), s = stack register in bits 8-11,
# imm12 in bits 12-23, frame = imm12 * 8 bytes.  There is no narrow (16-bit) ENTRY.
kEntryLowByte = 0x36
kEntryLen = 3


class FrameError(Exception):
    """The ELF or a function's bytes cannot be read."""


def decode_entry(code):
    """Returns the frame in bytes of the ENTRY instruction at the start of `code`, or None when it is not ENTRY."""
    if len(code) < kEntryLen or code[0] != kEntryLowByte:
        return None
    word = code[0] | (code[1] << 8) | (code[2] << 16)
    return (word >> 12) * 8


def _sections(data):
    """Returns [(type, addr, offset, size, link)] of every section header of the ELF image `data`."""
    if data[:4] != b"\x7fELF" or data[4] != kElfClass32 or data[5] != kElfDataLsb:
        raise FrameError("not a 32-bit little-endian ELF")
    if struct.unpack_from("<H", data, 18)[0] != kEmXtensa:
        raise FrameError("not an Xtensa ELF")
    shoff, = struct.unpack_from("<I", data, 32)
    shentsize, shnum = struct.unpack_from("<HH", data, 46)
    out = []
    for i in range(shnum):
        _, typ, _, addr, off, size, link = struct.unpack_from("<IIIIIII", data, shoff + i * shentsize)
        out.append((typ, addr, off, size, link))
    return out


def _cstr(data, off):
    """Returns the NUL-terminated string at `off` of `data`."""
    end = data.index(b"\0", off)
    return data[off:end].decode("utf-8", "replace")


def function_code(data):
    """Returns [(mangled name, bytes)] of every sized FUNC symbol of the ELF image `data`; raises FrameError when a
    function's bytes are not in the file."""
    secs = _sections(data)
    symtab = [s for s in secs if s[0] == kShtSymtab]
    if not symtab:
        raise FrameError("no symbol table")
    _, _, off, size, link = symtab[0]
    stroff = secs[link][2]
    out = []
    for pos in range(off, off + size, 16):
        name_off, value, sym_size, info, _, shndx = struct.unpack_from("<IIIBBH", data, pos)
        if info & 0xF != kSttFunc or sym_size == 0 or shndx == 0 or shndx >= len(secs):
            continue
        typ, addr, soff, ssize, _ = secs[shndx]
        name = _cstr(data, stroff + name_off)
        if typ == kShtNobits or not addr <= value or value + sym_size > addr + ssize:
            raise FrameError(f"bytes of {name} at 0x{value:x} not in the file")
        start = soff + value - addr
        out.append((name, data[start:start + sym_size]))
    return out


def demangle(names):
    """Returns the demangled form of every name (same order), via the toolchain or host c++filt."""
    core = os.environ.get("PLATFORMIO_CORE_DIR", os.path.expanduser("~/.platformio"))
    found = sorted(glob.glob(os.path.join(core, "packages/toolchain-xtensa-esp*/bin/xtensa-esp*-elf-c++filt")))
    tool = found[0] if found else shutil.which("c++filt")
    if tool is None:
        raise FrameError("no c++filt")
    res = subprocess.run([tool], input="\n".join(names) + "\n", capture_output=True, text=True, check=True)
    out = res.stdout.splitlines()
    if len(out) != len(names):
        raise FrameError("c++filt output does not match its input")
    return out


def limit_of(name):
    """Returns the frame limit of the checked namespace `name` belongs to, or None when it is not checked."""
    for prefix, mangled, limit in kLimits:
        # An anonymous-namespace member is "web::(anonymous ..." when demangled, "_GLOBAL__N_" + marker otherwise.
        if name.startswith(prefix) or ("_GLOBAL__N_" in name and mangled in name):
            return limit
    return None


def checked_frames(code, names):
    """Returns ([(frame bytes, limit, name)], [name without entry]) of the checked functions; `code` holds
    (mangled, bytes) pairs, `names` their demangled names."""
    frames, no_entry = [], []
    for (_, body), name in zip(code, names):
        limit = limit_of(name)
        if limit is None:
            continue
        frame = decode_entry(body)
        if frame is None:
            no_entry.append(name)
        else:
            frames.append((frame, limit, name))
    return frames, no_entry


def report(elf, frames, no_entry):
    """Prints the result of one ELF; returns 1 when a frame is over its limit, else 0."""
    over = [f for f in frames if f[0] > f[1]]
    for size, limit, name in sorted(over, reverse=True):
        print(f"FRAME {size} B > {limit} B: {name} ({elf})")
    if over:
        return 1
    parts = []
    for prefix, _, _ in kLimits:
        largest = max(((s, n) for s, _, n in frames if n.startswith(prefix)), default=(0, "-"))
        parts.append(f"{prefix} {largest[0]} B")
    tail = f", {len(no_entry)} without entry" if no_entry else ""
    print(f"frames ok: largest {', '.join(parts)}{tail} in {elf}")
    return 0


def main(argv):
    """Checks every ELF named in argv; prints the offending functions."""
    if len(argv) < 2:
        print("check_stack_frames: no ELF given", file=sys.stderr)
        return 2
    status = 0
    for elf in argv[1:]:
        try:
            with open(elf, "rb") as f:
                data = f.read()
            code = function_code(data)
            frames, no_entry = checked_frames(code, demangle([n for n, _ in code]))
        except (OSError, FrameError, struct.error, ValueError, subprocess.CalledProcessError) as e:
            print(f"check_stack_frames: {elf}: {e}", file=sys.stderr)
            return 2
        status |= report(elf, frames, no_entry)
    return status


if __name__ == "__main__":
    sys.exit(main(sys.argv))
