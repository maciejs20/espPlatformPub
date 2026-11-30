#!/usr/bin/env python3
# Tests of check_stack_frames.py: ENTRY decoding and reading each frame at its own symbol address (Z-922).
# Usage: python3 scripts/build/test_check_stack_frames.py

import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_stack_frames as csf  # noqa: E402

# Real byte patterns from product images (2026-11-06): read_cal_file$constprop$0 starts `36 01 01 0c` (entry a1, 128) on
# kc868a8-n4; fill_onewire_cal_status is 34 B with entry a1, 64; a large frame entry a1, 6032 (Z-540 size).
kReadCal = b"\x36\x01\x01\x0c" + b"\x00" * 12
kFillCal = b"\x36\x81\x00" + b"\x00" * 31
kHuge = bytes((0x36, ((6032 // 8) & 0xF) << 4 | 1, (6032 // 8) >> 4)) + b"\x00" * 5
kNoEntry = b"\x0d\xf0" + b"\x00" * 6  # ret.n: a CALL0 helper without its own frame


def make_elf(funcs, base=0x400D0000, bogus_shndx=False):
    """Returns a minimal Xtensa ELF32 LE image with one .text section holding `funcs` [(name, bytes)] back to back,
    a FUNC symbol per function; `bogus_shndx` points the first symbol at a NOBITS section."""
    text = b"".join(b for _, b in funcs)
    strtab = b"\0"
    syms = [b"\0" * 16]
    addr = base
    for i, (name, body) in enumerate(funcs):
        shndx = 4 if bogus_shndx and i == 0 else 1
        syms.append(struct.pack("<IIIBBH", len(strtab), addr, len(body), 0x12, 0, shndx))
        strtab += name.encode() + b"\0"
        addr += len(body)
    symtab = b"".join(syms)
    off_text = 52
    off_sym = off_text + len(text)
    off_str = off_sym + len(symtab)
    shoff = off_str + len(strtab)
    hdr = b"\x7fELF" + bytes((1, 1, 1)) + b"\0" * 9
    hdr += struct.pack("<HHIIIIIHHHHHH", 2, 94, 1, base, 0, shoff, 0, 52, 0, 0, 40, 5, 0)
    shdrs = [struct.pack("<10I", *([0] * 10)),
             struct.pack("<10I", 0, 1, 6, base, off_text, len(text), 0, 0, 4, 0),
             struct.pack("<10I", 0, 2, 0, 0, off_sym, len(symtab), 3, 1, 4, 16),
             struct.pack("<10I", 0, 3, 0, 0, off_str, len(strtab), 0, 0, 1, 0),
             struct.pack("<10I", 0, 8, 3, 0x3FFB0000, shoff, 0x1000, 0, 0, 4, 0)]
    return hdr + text + symtab + strtab + b"".join(shdrs)


class DecodeEntry(unittest.TestCase):
    """The ENTRY instruction is decoded from its three bytes."""

    def test_read_cal_file_bytes(self):
        """36 01 01 is entry a1, 128."""
        self.assertEqual(csf.decode_entry(kReadCal), 128)

    def test_fill_onewire_bytes(self):
        """36 81 00 is entry a1, 64."""
        self.assertEqual(csf.decode_entry(kFillCal), 64)

    def test_large_frame(self):
        """A 6032 B frame is decoded, not hidden."""
        self.assertEqual(csf.decode_entry(kHuge), 6032)

    def test_not_entry(self):
        """Other code, short input and empty input are no ENTRY."""
        self.assertIsNone(csf.decode_entry(kNoEntry))
        self.assertIsNone(csf.decode_entry(b"\x36\x01"))
        self.assertIsNone(csf.decode_entry(b""))


class FramesFromElf(unittest.TestCase):
    """Frames come from each symbol's own bytes, never from a neighbour."""

    def test_each_function_own_frame(self):
        """A function without entry followed by a large one does not take the large frame."""
        funcs = [("_ZN3web5helperEv", kNoEntry), ("_ZN3web12_GLOBAL__N_113read_cal_fileEv$constprop$0", kReadCal),
                 ("_ZN3web23fill_onewire_cal_statusEv", kFillCal), ("_ZN5other4hugeEv", kHuge)]
        code = csf.function_code(make_elf(funcs))
        names = ["web::helper()", code[1][0], "web::fill_onewire_cal_status()", "other::huge()"]
        frames, no_entry = csf.checked_frames(code, names)
        self.assertEqual(frames, [(128, 2048, code[1][0]), (64, 2048, "web::fill_onewire_cal_status()")])
        self.assertEqual(no_entry, ["web::helper()"])

    def test_large_frame_reported(self):
        """A checked function over its limit is reported and fails."""
        code = csf.function_code(make_elf([("_ZN3net1fEv", kHuge)]))
        frames, _ = csf.checked_frames(code, ["net::f()"])
        self.assertEqual(frames, [(6032, 1024, "net::f()")])
        self.assertEqual(csf.report("x.elf", frames, []), 1)

    def test_unreadable_bytes_fail(self):
        """A symbol whose bytes are not in the file raises FrameError."""
        with self.assertRaises(csf.FrameError):
            csf.function_code(make_elf([("_ZN3web1fEv", kReadCal)], bogus_shndx=True))

    def test_not_xtensa_fails(self):
        """A non-ELF or another machine raises FrameError."""
        with self.assertRaises(csf.FrameError):
            csf.function_code(b"\0" * 64)
        elf = bytearray(make_elf([("f", kReadCal)]))
        elf[18] = 3
        with self.assertRaises(csf.FrameError):
            csf.function_code(bytes(elf))


if __name__ == "__main__":
    unittest.main()
