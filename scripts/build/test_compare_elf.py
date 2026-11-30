# Unit tests of platform/scripts/build/compare_elf.py (stdlib unittest): ELF section reading, address masking, the
# per-function
# hash, each comparison category, tool discovery and the exit codes end to end. EndToEndTests use a tiny generated ELF
# and a fake toolchain (shell scripts in a temporary PLATFORMIO_CORE_DIR) that replays nm and objdump text and
# copies through objcopy.
# Run: python3 platform/scripts/build/test_compare_elf.py
"""Tests of compare_elf."""

import collections
import contextlib
import io
import os
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import compare_elf as ce  # noqa: E402


def make_elf(sections):
    """Returns ELF32 bytes holding `sections`: (name, addr, type, flags, content bytes)."""
    names = b"\0"
    name_offsets = []
    for sec in sections:
        name_offsets.append(len(names))
        names += sec[0].encode() + b"\0"
    shstr_name = len(names)
    names += b".shstrtab\0"
    body = b""
    offsets = []
    for sec in sections:
        offsets.append(52 + len(body))
        body += sec[4]
    strtab_off = 52 + len(body)
    body += names
    shoff = 52 + len(body)
    table = struct.pack("<10I", *[0] * 10)
    for sec, name, off in zip(sections, name_offsets, offsets):
        table += struct.pack("<10I", name, sec[2], sec[3], sec[1], off, len(sec[4]), 0, 0, 1, 0)
    table += struct.pack("<10I", shstr_name, 3, 0, 0, strtab_off, len(names), 0, 0, 1, 0)
    header = b"\x7fELF\x01\x01\x01" + b"\0" * 9 + struct.pack("<HHIIIIIHHHHHH", 2, 94, 1, 0, 0, shoff, 0, 52, 0, 0, 40,
                                                               len(sections) + 2, len(sections) + 1)
    return header + body + table


ALLOC = ce.SHF_ALLOC


def image(**fields):
    """Returns an empty Image with the given fields replaced."""
    base = ce.Image({}, collections.Counter(), {}, [], [], None)
    return base._replace(**fields)


class ReadSectionsTests(unittest.TestCase):
    """ELF container reading."""

    def test_reads_name_addr_size(self):
        """A section comes back with its exact name, address, size and flags."""
        secs = ce.read_sections(make_elf([(".flash.text", 0x42000020, 1, ALLOC, b"abcd")]))
        self.assertEqual([(s.name, s.addr, s.size, s.flags) for s in secs[1:2]],
                         [(".flash.text", 0x42000020, 4, ALLOC)])

    def test_rejects_not_elf_and_empty(self):
        """Empty and non-ELF input raise CompareError."""
        for data in (b"", b"x" * 100):
            with self.assertRaises(ce.CompareError):
                ce.read_sections(data)

    def test_rejects_cut_table(self):
        """A section table past the end of the file raises CompareError."""
        with self.assertRaises(ce.CompareError):
            ce.read_sections(make_elf([(".a", 0, 1, ALLOC, b"")])[:60])

    def test_read_at_bounds(self):
        """read_at gives bytes up to the section end, None past it, None for a NOBITS section."""
        data = make_elf([(".a", 0x100, 1, ALLOC, b"abcd"), (".b", 0x200, 8, ALLOC, b"")])
        secs = ce.read_sections(data)
        self.assertEqual(ce.read_at(data, secs, 0x102, 2), b"cd")
        self.assertIsNone(ce.read_at(data, secs, 0x102, 3))
        self.assertIsNone(ce.read_at(data, secs, 0x200, 1))

    def test_chip_from_flash_text(self):
        """The flash map address selects the chip, exactly at the boundary too."""
        make = lambda a: [ce.Section(".flash.text", a, 4, 1, ALLOC, 0)]  # noqa: E731
        self.assertEqual(ce.chip_of(make(ce.S3_FLASH_TEXT_MIN)), "esp32s3")
        self.assertEqual(ce.chip_of(make(ce.S3_FLASH_TEXT_MIN - 1)), "esp32")
        with self.assertRaises(ce.CompareError):
            ce.chip_of([])


class MaskingTests(unittest.TestCase):
    """Addresses go, code stays."""

    def test_call_keeps_name_only(self):
        """A direct call keeps the target name without its address."""
        self.assertEqual(ce.normalize_insn("call8\t42000100 <foo>", "bar"), "call8\t<foo>")

    def test_branch_inside_keeps_offset(self):
        """A branch inside the function keeps the offset, its address goes."""
        self.assertEqual(ce.normalize_insn("beqz.n\ta3, 40374b96 <bar+0x12>", "bar"), "beqz.n\ta3, <+0x12>")

    def test_foreign_offset_masked(self):
        """An offset from another symbol is layout dependent and is masked."""
        self.assertEqual(ce.normalize_insn("j\t40374b96 <other+0x12>", "bar"), "j\t<*>")

    def test_l32r_target_masked(self):
        """An l32r loses its literal address, the symbol and the loaded value."""
        self.assertEqual(ce.normalize_insn("l32r\ta2, 40371c98 <x+0x3> (3c22b348 <y+0x2>)", "bar"), "l32r\ta2, *")

    def test_immediates_kept(self):
        """An instruction without an address operand is unchanged."""
        self.assertEqual(ce.normalize_insn("movi.n\ta12, 35", "bar"), "movi.n\ta12, 35")


def listing(base, names=("foo", "foo")):
    """Returns objdump lines of a function at `base` calling a function at a base-dependent address."""
    return ("%x:\t3c2c\tmovi.n\ta2, 1\n%x:\t3c2c\tcall8\t%x <%s>\n%x:\t3c2c\tret.n\n"
            % (base, base + 2, base + 0x40, names[0], base + 5))


class FunctionHashTests(unittest.TestCase):
    """Function hash with addresses masked."""

    def test_moved_function_same_hash(self):
        """The same code at another address gives the same hash."""
        one = ce.function_hashes(listing(0x100), [ce.Symbol(0x100, 8, "t", "f")])
        two = ce.function_hashes(listing(0x900), [ce.Symbol(0x900, 8, "t", "f")])
        self.assertEqual(one, two)

    def test_changed_code_other_hash(self):
        """Another immediate gives another hash."""
        syms = [ce.Symbol(0x100, 8, "t", "f")]
        one = ce.function_hashes(listing(0x100), syms)
        two = ce.function_hashes(listing(0x100).replace("a2, 1", "a2, 2"), syms)
        self.assertNotEqual(one, two)

    def test_code_after_end_not_counted(self):
        """Instructions past the symbol size belong to no function."""
        syms = [ce.Symbol(0x100, 2, "t", "f")]
        short = "100:\t3c2c\tmovi.n\ta2, 1\n"
        self.assertEqual(ce.function_hashes(short + "102:\t3c2c\tret.n\n", syms), ce.function_hashes(short, syms))

    def test_raw_word_counts(self):
        """A line objdump printed as a raw word still enters the hash."""
        syms = [ce.Symbol(0x100, 4, "t", "f")]
        self.assertNotEqual(ce.function_hashes("100:\t21004136 \t\n", syms),
                            ce.function_hashes("100:\t21004137 \t\n", syms))

    def test_same_name_twice_kept(self):
        """Two local functions with one name give two sorted hashes."""
        syms = [ce.Symbol(0x100, 2, "t", "f"), ce.Symbol(0x200, 2, "t", "f")]
        text = "100:\t3c\tmovi.n\ta2, 1\n200:\t3c\tmovi.n\ta2, 2\n"
        self.assertEqual(len(ce.function_hashes(text, syms)["f"]), 2)


class DiffTests(unittest.TestCase):
    """One category each; equal images give nothing."""

    def test_equal_images_no_lines(self):
        """Equal images give no difference line."""
        self.assertEqual(ce.diff_images(image(), image()), [])

    def test_section_size(self):
        """A section size change and an absent section are printed exactly."""
        self.assertEqual(ce.diff_images(image(sections={".a": 1, ".b": 2}), image(sections={".a": 3})),
                         ["section .a: 1 -> 3", "section .b: 2 -> absent"])

    def test_symbol_size(self):
        """A symbol with another size is a removal and an addition; the address plays no part."""
        old = collections.Counter({("x", "t", 4): 1})
        new = collections.Counter({("x", "t", 8): 1})
        self.assertEqual(ce.diff_images(image(symbols=old), image(symbols=new)), ["symbol - x t 4", "symbol + x t 8"])

    def test_function_only_when_in_both(self):
        """Changed code is listed; a function in one image only is left to the symbol category."""
        self.assertEqual(ce.diff_images(image(functions={"a": ["1"], "b": ["2"]}), image(functions={"a": ["9"]})),
                         ["code a"])

    def test_init_array_order(self):
        """Swapped constructors show as a difference."""
        lines = ce.diff_images(image(init_array=["a", "b"]), image(init_array=["b", "a"]))
        self.assertEqual(lines, ["init_array + b", "init_array - b"])

    def test_rtc_layout(self):
        """A moved RTC symbol shows with old and new position."""
        self.assertEqual(ce.diff_images(image(rtc=["s+0x0 4 a"]), image(rtc=["s+0x4 4 a"])),
                         ["rtc - s+0x0 4 a", "rtc + s+0x4 4 a"])

    def test_web_hash(self):
        """Another web hash is printed with both values."""
        self.assertEqual(ce.diff_images(image(assets_hash="a"), image(assets_hash="b")), ["web hash: a -> b"])


class SymbolDataTests(unittest.TestCase):
    """Data read from the ELF through symbols."""

    def test_parse_nm_with_and_without_size(self):
        """Both nm -S line shapes parse; other lines are skipped."""
        self.assertEqual(ce.parse_nm("00000010 00000004 T f\n00000020 A g\n         U h\n"),
                         [ce.Symbol(0x10, 4, "T", "f"), ce.Symbol(0x20, 0, "A", "g")])

    def test_init_array_names(self):
        """Entries map to function names in order; an unknown address gives ?."""
        data = make_elf([(".r", 0x100, 1, ALLOC, struct.pack("<3I", 0x20, 0x10, 0x30))])
        syms = [ce.Symbol(0x100, 0, "A", "__init_array_start"), ce.Symbol(0x10c, 0, "A", "__init_array_end"),
                ce.Symbol(0x10, 4, "t", "first"), ce.Symbol(0x20, 4, "t", "second")]
        self.assertEqual(ce.init_array_names(data, ce.read_sections(data), syms), ["second", "first", "?"])

    def test_init_array_missing(self):
        """Without the marker symbols the list is empty."""
        self.assertEqual(ce.init_array_names(b"", [], []), [])

    def test_rtc_layout_bounds(self):
        """Only sized symbols inside .rtc* sections appear; the end address is outside."""
        secs = [ce.Section(".rtc_noinit", 0x100, 0x10, 8, ALLOC, 0), ce.Section(".data", 0x200, 4, 1, ALLOC, 0)]
        syms = [ce.Symbol(0x10f, 1, "b", "last"), ce.Symbol(0x110, 1, "b", "out"), ce.Symbol(0x100, 0, "A", "mark"),
                ce.Symbol(0x200, 4, "d", "other"), ce.Symbol(0x100, 4, "b", "first")]
        self.assertEqual(ce.rtc_layout(secs, syms), [".rtc_noinit+0x0 4 first", ".rtc_noinit+0xf 1 last"])

    def test_assets_hash_through_l32r(self):
        """The hash is read from the literal the function loads."""
        data = make_elf([(".r", 0x100, 1, ALLOC, struct.pack("<I", 0x104) + b"abc123\0" + b"\0" * 70)])
        syms = [ce.Symbol(0x900, 8, "T", ce.ASSETS_HASH_FUNC)]
        disasm = "900:\t3c\tentry\ta1, 32\n903:\t3c\tl32r\ta2, 100 <x>\n"
        self.assertEqual(ce.assets_hash(data, ce.read_sections(data), syms, disasm), "abc123")

    def test_assets_hash_absent(self):
        """Without the function, or without an l32r in it, the result is None."""
        syms = [ce.Symbol(0x900, 8, "T", ce.ASSETS_HASH_FUNC)]
        self.assertIsNone(ce.assets_hash(b"", [], [], ""))
        self.assertIsNone(ce.assets_hash(b"", [], syms, "900:\t3c\tret.n\n"))

    def test_assets_hash_ignores_code_outside(self):
        """An l32r outside the function, also earlier in the listing, is not taken."""
        syms = [ce.Symbol(0x900, 8, "T", ce.ASSETS_HASH_FUNC)]
        self.assertIsNone(ce.assets_hash(b"", [], syms, "a00:\t3c\tl32r\ta2, 100 <x>\n908:\t3c\tl32r\ta2, 100 <x>\n"))


FAKE_TOOL = """#!/bin/sh
for last; do :; done
cat "$last.%s"
"""
FAKE_OBJCOPY = """#!/bin/sh
for last; do src="$prev"; prev="$last"; done
cp "$src.dis" "$last.dis"
"""
OBJ = "42000000:\t3c\tmovi.n\ta2, 1\n"
NM = "42000000 00000002 T f\n"


class EndToEndTests(unittest.TestCase):
    """main() with a fake toolchain: output and exit codes."""

    def setUp(self):
        """Creates the fake PlatformIO core with nm and objdump, and two equal ELFs."""
        self.tmp = tempfile.TemporaryDirectory()
        tools = os.path.join(self.tmp.name, "packages", "toolchain-xtensa-esp-elf", "bin")
        os.makedirs(tools)
        for tool, ext in (("nm", "nm"), ("objdump", "dis")):
            path = os.path.join(tools, "xtensa-esp32s3-elf-" + tool)
            with open(path, "w", encoding="utf-8") as f:
                f.write(FAKE_TOOL % ext)
            os.chmod(path, 0o755)
        path = os.path.join(tools, "xtensa-esp32s3-elf-objcopy")
        with open(path, "w", encoding="utf-8") as f:
            f.write(FAKE_OBJCOPY)
        os.chmod(path, 0o755)
        self.saved = os.environ.get("PLATFORMIO_CORE_DIR")
        os.environ["PLATFORMIO_CORE_DIR"] = self.tmp.name
        self.saved_log = ce.LOG_FILE
        ce.LOG_FILE = os.path.join(self.tmp.name, "log")
        self.old = self.elf("old.elf", 4, OBJ)
        self.new = self.elf("new.elf", 4, OBJ)

    def tearDown(self):
        """Restores the environment and removes the temporary files."""
        ce.LOG_FILE = self.saved_log
        if self.saved is None:
            del os.environ["PLATFORMIO_CORE_DIR"]
        else:
            os.environ["PLATFORMIO_CORE_DIR"] = self.saved
        self.tmp.cleanup()

    def elf(self, name, size, disasm):
        """Writes an ELF with a .flash.text of `size` bytes plus its replay files; returns the path."""
        path = os.path.join(self.tmp.name, name)
        with open(path, "wb") as f:
            f.write(make_elf([(".flash.text", 0x42000000, 1, ALLOC | 4, b"\0" * size)]))
        with open(path + ".nm", "w", encoding="utf-8") as f:
            f.write(NM)
        with open(path + ".dis", "w", encoding="utf-8") as f:
            f.write(disasm)
        return path

    def run_main(self, *args):
        """Runs main; returns (exit code, stdout, stderr)."""
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = ce.main(list(args))
        return code, out.getvalue(), err.getvalue()

    def test_equal_exit_0(self):
        """Equal ELFs: exit 0, only the OK and total lines."""
        code, out, _ = self.run_main(self.old, self.new)
        self.assertEqual(code, 0)
        self.assertEqual(out, "OK %s vs %s\nTOTAL 1 compared, 0 differ\n" % (self.old, self.new))

    def test_difference_exit_1(self):
        """A size and a code change: exit 1, exact lines."""
        new = self.elf("big.elf", 8, OBJ.replace("a2, 1", "a2, 2"))
        code, out, _ = self.run_main(self.old, new)
        self.assertEqual(code, 1)
        self.assertEqual(out, "section .flash.text: 4 -> 8\ncode f\nFAIL %s vs %s: 2 differences\n"
                              "TOTAL 1 compared, 1 differ\n" % (self.old, new))

    def test_output_capped_log_complete(self):
        """Above kMaxLines the screen is cut with a pointer; the log has every line; --parse gives the summary."""
        saved = ce.kMaxLines
        ce.kMaxLines = 1
        self.addCleanup(setattr, ce, "kMaxLines", saved)
        new = self.elf("big.elf", 8, OBJ.replace("a2, 1", "a2, 2"))
        code, out, _ = self.run_main(self.old, new)
        self.assertEqual(code, 1)
        self.assertIn("section .flash.text: 4 -> 8\n... 1 more in %s\n" % ce.LOG_FILE, out)
        with open(ce.LOG_FILE, encoding="utf-8") as f:
            self.assertIn("code f\n", f.read())
        code, out, _ = self.run_main("--parse", ce.LOG_FILE)
        self.assertEqual(code, 1)
        self.assertEqual(out, "FAIL %s vs %s: 2 differences\nTOTAL 1 compared, 1 differ\n" % (self.old, new))

    def test_usage_errors_exit_2(self):
        """No argument, an unpaired ELF, a missing ELF, an unknown env: exit 2."""
        self.assertEqual(self.run_main()[0], 2)
        self.assertEqual(self.run_main(self.old)[0], 2)
        self.assertEqual(self.run_main(self.old, os.path.join(self.tmp.name, "none.elf"))[0], 2)
        self.assertEqual(self.run_main("no-such-env", "--baseline-root", self.tmp.name)[0], 2)

    def test_missing_tool_exit_2(self):
        """An empty PlatformIO core and no tool in PATH: exit 2."""
        os.environ["PLATFORMIO_CORE_DIR"] = os.path.join(self.tmp.name, "empty")
        saved_path = os.environ["PATH"]
        os.environ["PATH"] = ""
        self.addCleanup(os.environ.__setitem__, "PATH", saved_path)
        self.assertEqual(self.run_main(self.old, self.new)[0], 2)

    def test_env_uses_baseline_and_highest_version(self):
        """An env takes the baseline version from the root and the highest other version from the project bin."""
        root = os.path.join(self.tmp.name, "proj")
        saved = ce.ROOT
        ce.ROOT = root
        self.addCleanup(setattr, ce, "ROOT", saved)
        paths = {}
        for version in ("0.5.62", "0.5.9", "0.5.70"):
            folder = os.path.join(root, "bin", "full", "e", version)
            os.makedirs(folder)
            paths[version] = os.path.join(folder, "firmware.elf")
            with open(paths[version], "wb"):
                pass
        self.assertEqual(ce.env_elves("e", os.path.join(root, "bin"), "0.5.62", None),
                         (paths["0.5.62"], paths["0.5.70"]))
        self.assertEqual(ce.env_elves("e", os.path.join(root, "bin"), "0.5.62", "0.5.9"),
                         (paths["0.5.62"], paths["0.5.9"]))

    def test_env_with_custom_bin_path(self):
        """An env placed by custom_bin_path finds a baseline under its env name (built before the option) and the new
        set under the path."""
        root = os.path.join(self.tmp.name, "proj")
        os.makedirs(root)
        with open(os.path.join(root, "platformio.ini"), "w", encoding="utf-8") as f:
            f.write("[env:e]\ncustom_bin_path = b/rev-b\n")
        saved = ce.ROOT
        ce.ROOT = root
        self.addCleanup(setattr, ce, "ROOT", saved)
        paths = {}
        for folder, version in ((("e",), "0.5.62"), (("b", "rev-b"), "0.5.70")):
            target = os.path.join(root, "bin", "full", *folder, version)
            os.makedirs(target)
            paths[version] = os.path.join(target, "firmware.elf")
            with open(paths[version], "wb"):
                pass
        self.assertEqual(ce.env_elves("e", os.path.join(root, "bin"), "0.5.62", None),
                         (paths["0.5.62"], paths["0.5.70"]))


if __name__ == "__main__":
    unittest.main()
