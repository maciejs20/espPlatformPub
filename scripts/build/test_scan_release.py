#!/usr/bin/env python3
# Tests of scan_release.py (release image scanner) on release sets written to a temp directory with made-up values.
# Run: python3 scripts/build/test_scan_release.py

import contextlib
import gzip
import io
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import scan_release  # noqa: E402


# Deny-list with a neutral word (test/scripts/release_names/denylist.txt).
_FIXTURE_DENYLIST = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))),
                                 "test", "scripts", "release_names", "denylist.txt")


def write(path, data):
    """Writes bytes or text `data` to `path`, creating its directory."""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data if isinstance(data, bytes) else data.encode("utf-8"))


class PureTest(unittest.TestCase):
    """One requirement per test: the pure matching functions."""

    # The default deny-list is a file name beside the repository, no absolute path (op. 2026-11-05, 0.16.0).
    def test_default_denylist_beside_repository(self):
        self.assertEqual(scan_release.DEFAULT_DENYLIST_FILE, "esp-release-denylist.txt")
        self.assertEqual(scan_release.default_denylist("/a/b/prod"), "/a/b/esp-release-denylist.txt")

    def test_printable_strings_min_length(self):
        self.assertEqual(scan_release.printable_strings(b"\x00abc\x00abcd\x01xyz12\xff"), [(5, "abcd"), (10, "xyz12")])

    def test_denylist_comments_and_blanks(self):
        self.assertEqual(scan_release.read_denylist("# head\n  alpha \n\n#x\n"), ["alpha"])

    def test_denylist_hash_inside_value_kept(self):
        self.assertEqual(scan_release.read_denylist("pa#ss\n"), ["pa#ss"])

    def test_denylist_indented_hash_is_comment(self):
        self.assertEqual(scan_release.read_denylist("  # x\n"), [])

    def test_denylist_no_inline_comment(self):
        self.assertEqual(scan_release.read_denylist("beta # tail\n"), ["beta # tail"])

    def test_secrets_values(self):
        text = '#define WIFI_SSID "TestNet"\n#define EMPTY ""\n  # define PASS "s3cret!"\n#define NUM 5\n'
        self.assertEqual(scan_release.secrets_values(text), ["TestNet", "s3cret!"])

    def test_mask(self):
        self.assertEqual(scan_release.mask("TestNet"), "Te***")

    def test_listed_value_case_insensitive_every_place(self):
        got = scan_release.string_findings([(16, "xx testnet TESTNET")], ["TestNet"], [])
        self.assertEqual(got, [(19, "listed value", "TestNet"), (27, "listed value", "TestNet")])

    def test_token_whole_only(self):
        tokens = [("user name", scan_release.token_regex("bob"))]
        got = scan_release.string_findings([(0, "bobby bob /home/Bob/x")], [], tokens)
        self.assertEqual(got, [(6, "user name", "bob"), (16, "user name", "Bob")])

    def test_generic_patterns_in_strings(self):
        self.assertEqual(scan_release.string_findings([(100, "mqtt nas.lan")], [], []),
                         [(105, "home host", "nas.lan")])

    def test_allow_comments_and_blanks(self):
        self.assertEqual(scan_release.read_allow("# why\nold_key\n\n x\n"), ["old_key", " x"])

    def test_allowed_span_longest_suffix(self):
        self.assertEqual(scan_release.allowed_span("ab_testnet_sn", ["testnet_sn", "net_sn"]), 3)
        self.assertEqual(scan_release.allowed_span("testnet_sn_x", ["testnet_sn"]), 12)

    def test_listed_value_inside_allowed_literal_skipped(self):
        got = scan_release.string_findings([(0, "\x7fqtestnet_sn")], ["TestNet"], [], ["testnet_sn"])
        self.assertEqual(got, [])

    def test_listed_value_outside_allowed_literal_found(self):
        got = scan_release.string_findings([(0, "testnet testnet_sn")], ["TestNet"], [], ["testnet_sn"])
        self.assertEqual(got, [(0, "listed value", "TestNet")])

    def test_allowed_literal_not_at_end_found(self):
        got = scan_release.string_findings([(0, "testnet_sn more")], ["TestNet"], [], ["testnet_sn"])
        self.assertEqual(got, [(0, "listed value", "TestNet")])

    def test_allowed_literal_is_case_sensitive(self):
        got = scan_release.string_findings([(0, "TESTNET_SN")], ["TestNet"], [], ["testnet_sn"])
        self.assertEqual(got, [(0, "listed value", "TestNet")])

    def test_finding_line_masks(self):
        self.assertEqual(scan_release.finding_line("d/firmware.bin", (31, "listed value", "TestNet")),
                         "FAIL d/firmware.bin: listed value 'Te***' at 0x1f")


class RunTest(unittest.TestCase):
    """One requirement per test: the command line on temporary release sets."""

    def setUp(self):
        """Fresh temp tree with a deny-list, a product dir and one clean set."""
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name
        self.deny = os.path.join(self.root, "deny.txt")
        write(self.deny, "# test values\nTestNet\n")
        self.product = os.path.join(self.root, "prod")
        os.makedirs(self.product)
        self.env = {scan_release.DENYLIST_ENV: self.deny}
        self.set_dir = os.path.join(self.root, "bin", "full", "env1", "1.0.0")
        write(os.path.join(self.set_dir, "firmware.bin"), b"\x00clean image\x00")

    def tearDown(self):
        """Removes the temp tree and the log of the run."""
        self.tmp.cleanup()
        with contextlib.suppress(FileNotFoundError):
            os.remove("/tmp/prod-scan-release.log")

    def run_main(self, argv):
        """(exit code, output) of scan_release.main with the test environment."""
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = scan_release.main(argv, self.env, self.product)
        return code, out.getvalue()

    def test_clean_set_exit_0(self):
        self.assertEqual(self.run_main([self.set_dir])[0], 0)

    def test_listed_value_in_assets_exit_1(self):
        write(os.path.join(self.set_dir, "assets.bin"), b"\x00\x00ssid=testnet\x00")
        code, out = self.run_main([self.set_dir])
        self.assertEqual(code, 1)
        self.assertIn("FAIL %s: listed value 'Te***' at 0x7\n" % os.path.join(self.set_dir, "assets.bin"), out)
        self.assertNotIn("TestNet", out)

    def test_listed_value_in_gzip_member_found(self):
        """An operator value inside a gzip member of the image is found and named by the member offset (R10-13)."""
        packed = gzip.compress(b"<p>ssid=TestNet and " + b".".join([b"10", b"1", b"2", b"3"]) + b"</p>")
        write(os.path.join(self.set_dir, "firmware.bin"), b"\x00" * 4 + packed + b"\x1f\x8b\x08broken")
        code, out = self.run_main([self.set_dir])
        where = "%s[gzip at 0x4]" % os.path.join(self.set_dir, "firmware.bin")
        self.assertEqual(code, 1)
        self.assertIn("FAIL %s: listed value 'Te***'" % where, out)
        self.assertIn("FAIL %s: private address" % where, out)

    def test_secrets_header_value_found(self):
        write(os.path.join(self.product, "src", "app", "secrets.h"), '#define ADMIN_PASS "Hidden#9x"\n')
        write(os.path.join(self.set_dir, "firmware.bin"), b"\x01Hidden#9x\x00")
        code, out = self.run_main([self.set_dir])
        self.assertEqual((code, out.count("FAIL ")), (1, 1))

    def test_elf_skipped_by_default(self):
        write(os.path.join(self.set_dir, "firmware.elf"), b"\x01testnet\x00")
        self.assertEqual(self.run_main([self.set_dir])[0], 0)

    def test_elf_scanned_with_option(self):
        write(os.path.join(self.set_dir, "firmware.elf"), b"\x01testnet\x00")
        code, out = self.run_main(["--elf", self.set_dir])
        self.assertEqual(code, 1)
        self.assertIn("FAIL %s: listed value 'Te***' at 0x1\n" % os.path.join(self.set_dir, "firmware.elf"), out)

    def test_elf_option_with_all(self):
        env_dir = os.path.dirname(self.set_dir)
        os.symlink("1.0.0", os.path.join(env_dir, "current"))
        write(os.path.join(self.set_dir, "firmware.elf"), b"\x01testnet\x00")
        self.assertEqual(self.run_main(["--elf", "--all", os.path.join(self.root, "bin")])[0], 1)

    def test_product_allow_file_used(self):
        write(os.path.join(self.product, "release_scan_allow.txt"), "# migration\ntestnet_sn\n")
        write(os.path.join(self.set_dir, "firmware.bin"), b"\x00testnet_sn\x00testnet\x00")
        code, out = self.run_main([self.set_dir])
        self.assertEqual((code, out.count("FAIL ")), (1, 1))
        self.assertIn("listed value 'Te***' at 0xc", out)

    def test_allow_word_drops_listed_value(self):
        # --allow-word removes a deny-list value equal to the word, case-insensitive, as make_public.py does.
        write(os.path.join(self.set_dir, "firmware.bin"), b"\x00see TestNet page\x00")
        self.assertEqual(self.run_main([self.set_dir])[0], 1)
        self.assertEqual(self.run_main(["--allow-word", "testnet", self.set_dir]), (0, "SCANNED 1 set(s) scanned, "
                         "0 finding(s)\nlog: /tmp/prod-scan-release.log\n"))

    def test_allow_word_keeps_other_values(self):
        # A word allows only the value it equals; a longer or other value is still found.
        write(self.deny, "TestNet\nTestNetX\n")
        write(os.path.join(self.set_dir, "firmware.bin"), b"\x00TestNetX\x00")
        code, out = self.run_main(["--allow-word", "TestNet", self.set_dir])
        self.assertEqual((code, out.count("FAIL ")), (1, 1))

    def test_allow_word_repeatable_and_any_order(self):
        write(self.deny, "TestNet\nOtherVal\n")
        write(os.path.join(self.set_dir, "firmware.bin"), b"\x00TestNet OtherVal\x00")
        argv = ["--allow-word", "testnet", "--public", "--allow-word", "otherval", self.set_dir]
        self.assertEqual(self.run_main(argv)[0], 0)

    def test_allow_word_does_not_allow_machine_token(self):
        # The word applies to the deny-list only; the build machine tokens stay checked.
        user = scan_release.getpass.getuser()
        write(os.path.join(self.set_dir, "firmware.bin"), b"\x00x " + user.encode() + b" y\x00")
        code, out = self.run_main(["--allow-word", user, self.set_dir])
        self.assertEqual(code, 1)
        self.assertIn("user name", out)

    def test_allow_word_without_word_exit_2(self):
        self.assertEqual(self.run_main(["--allow-word"])[0], 2)

    def test_missing_denylist_exit_2(self):
        os.remove(self.deny)
        code, out = self.run_main([self.set_dir])
        self.assertEqual(code, 2)
        self.assertIn("missing: create it", out)

    def test_denylist_not_named_and_none_beside_exit_2(self):
        self.env = {}
        code, out = self.run_main([self.set_dir])
        self.assertEqual(code, 2)
        self.assertIn("%s missing" % os.path.join(self.root, "esp-release-denylist.txt"), out)

    def test_denylist_beside_repository_used(self):
        self.env = {}
        write(os.path.join(self.root, "esp-release-denylist.txt"), "examplenet\n")
        write(os.path.join(self.set_dir, "firmware.bin"), b"\x00examplenet\x00")
        code, out = self.run_main([self.set_dir])
        self.assertEqual((code, out.count("FAIL ")), (1, 1))

    def test_denylist_option_overrides_environment(self):
        write(os.path.join(self.set_dir, "firmware.bin"), b"\x00examplenet\x00")
        code, out = self.run_main(["--denylist", _FIXTURE_DENYLIST, self.set_dir])
        self.assertEqual((code, out.count("FAIL ")), (1, 1))
        self.assertEqual(self.run_main([self.set_dir])[0], 0)

    def test_denylist_option_without_file_exit_2(self):
        self.assertEqual(self.run_main(["--denylist"])[0], 2)

    def test_missing_dir_exit_2(self):
        self.assertEqual(self.run_main([os.path.join(self.root, "nope")])[0], 2)

    def test_no_argument_exit_2(self):
        self.assertEqual(self.run_main([])[0], 2)

    def test_unknown_option_exit_2(self):
        self.assertEqual(self.run_main(["--bogus"])[0], 2)

    def test_all_takes_current_sets(self):
        env_dir = os.path.dirname(self.set_dir)
        os.symlink("1.0.0", os.path.join(env_dir, "current"))
        write(os.path.join(env_dir, "0.9.0", "firmware.bin"), b"\x00testnet\x00")
        code, out = self.run_main(["--all", os.path.join(self.root, "bin")])
        self.assertEqual(code, 0)
        self.assertIn("SCANNED 1 set(s) scanned, 0 finding(s)", out)

    def test_all_takes_current_sets_of_placed_envs(self):
        """--all also takes the `current` set of an env placed by custom_bin_path (<variant>/<board>/<revision>/)."""
        env_dir = os.path.dirname(self.set_dir)
        os.symlink("1.0.0", os.path.join(env_dir, "current"))
        placed = os.path.join(self.root, "bin", "full", "board", "rev-b")
        write(os.path.join(placed, "2.0.0", "firmware.bin"), b"\x00clean\x00")
        os.symlink("2.0.0", os.path.join(placed, "current"))
        code, out = self.run_main(["--all", os.path.join(self.root, "bin")])
        self.assertEqual(code, 0)
        self.assertIn("SCANNED 2 set(s) scanned, 0 finding(s)", out)

    def test_tree_scans_every_file(self):
        """--tree scans text and binary files of every depth as one set; symlinks are skipped (0.34.0)."""
        tree = os.path.join(self.root, "tree")
        write(os.path.join(tree, "a.js"), "const ok = 1;\n")
        write(os.path.join(tree, "lib", "b.bin"), b"\x00ssid=testnet\x00")
        write(os.path.join(tree, "c.md"), "see " + ".".join(["192", "168", "1", "9"]) + "\n")
        os.symlink(os.path.join(self.set_dir, "firmware.bin"), os.path.join(tree, "link"))
        code, out = self.run_main(["--tree", tree])
        self.assertEqual((code, out.count("FAIL ")), (1, 2))
        self.assertIn("FAIL %s: listed value 'Te***' at 0x6\n" % os.path.join(tree, "lib", "b.bin"), out)
        self.assertIn("SCANNED 3 file(s) scanned, 2 finding(s)", out)

    def test_tree_without_dir_exit_2(self):
        self.assertEqual(self.run_main(["--tree"])[0], 2)
        self.assertEqual(self.run_main(["--tree", os.path.join(self.root, "nope")])[0], 2)

    def test_tree_absolute_path_and_nas_metadata(self):
        tree = os.path.join(self.root, "tree")
        write(os.path.join(tree, "x.txt"), "/mnt/devel/a @eaDir\n")
        code, out = self.run_main(["--tree", tree])
        self.assertEqual(code, 1)
        self.assertIn("absolute path '/m***'", out)
        self.assertIn("nas metadata '@e***'", out)

    def test_public_markers_in_firmware(self):
        write(os.path.join(self.set_dir, "firmware.bin"), b"\x00POST /api/register\x00_startup-portal._tcp\x00")
        self.assertEqual(self.run_main([self.set_dir])[0], 0)
        code, out = self.run_main(["--public", self.set_dir])
        self.assertEqual((code, out.count("startupPortal marker")), (1, 2))

    def test_public_zte_markers_in_firmware(self):
        """The zteBridge order topics fail a public image only (Z-983); a generic topic passes."""
        write(os.path.join(self.set_dir, "firmware.bin"), b"\x00/notify/result\x00/sms/send\x00/sms/sent\x00")
        self.assertEqual(self.run_main([self.set_dir])[0], 0)
        code, out = self.run_main(["--public", self.set_dir])
        self.assertEqual((code, out.count("FAIL "), out.count("zteBridge marker")), (1, 2, 2))
        self.assertIn("FAIL %s: zteBridge marker '/s***' at 0x10\n" % os.path.join(self.set_dir, "firmware.bin"), out)
        write(os.path.join(self.set_dir, "firmware.bin"), b"\x00/notify\x00/notify/result\x00")
        self.assertEqual(self.run_main(["--public", self.set_dir])[0], 0)

    def test_public_internal_id_only_in_firmware_direct_strings(self):
        """Internal IDs fail only in the direct strings of firmware.bin, not in gzip members or assets.bin."""
        packed = gzip.compress(b"<!-- Z-747 -->")
        write(os.path.join(self.set_dir, "firmware.bin"), b"\x00link lost (Z-747)\x00" + packed)
        write(os.path.join(self.set_dir, "assets.bin"), b"\x00note L-205 /api/register\x00")
        self.assertEqual(self.run_main([self.set_dir])[0], 0)
        code, out = self.run_main(["--public", self.set_dir])
        self.assertEqual((code, out.count("FAIL ")), (1, 1))
        self.assertIn("FAIL %s: internal id 'Z-***' at 0xc\n" % os.path.join(self.set_dir, "firmware.bin"), out)

    def test_public_tree_markers_without_ids(self):
        tree = os.path.join(self.root, "tree")
        write(os.path.join(tree, "agent.cjs"), "fetch('/api/register') // Z-12\n")
        code, out = self.run_main(["--denylist", self.deny, "--public", "--tree", tree])
        self.assertEqual((code, out.count("FAIL ")), (1, 1))
        self.assertIn("startupPortal marker '/a***'", out)

    def test_public_allow_file_still_works(self):
        write(os.path.join(self.product, "release_scan_allow.txt"), "testnet_sn\n")
        write(os.path.join(self.set_dir, "firmware.bin"), b"\x00testnet_sn\x00")
        self.assertEqual(self.run_main(["--public", "--elf", self.set_dir])[0], 0)

    def test_parse_resummarises_log(self):
        write(os.path.join(self.set_dir, "firmware.bin"), b"\x00testnet\x00")
        self.run_main([self.set_dir])
        code, out = self.run_main(["--parse", "/tmp/prod-scan-release.log"])
        self.assertEqual(code, 1)
        self.assertTrue(out.endswith("1 finding(s)\n"))

class PatternExceptionTest(unittest.TestCase):
    """One requirement per test: the product's pattern exceptions (RELEASE_PATTERN_ALLOWED, since 0.57.0)."""

    def setUp(self):
        """Fresh temp tree with a deny-list, a product dir and one set holding a private address and a home host."""
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name
        self.deny = os.path.join(self.root, "deny.txt")
        write(self.deny, "TestNet\n")
        self.product = os.path.join(self.root, "prod")
        os.makedirs(self.product)
        self.env = {scan_release.DENYLIST_ENV: self.deny}
        self.set_dir = os.path.join(self.root, "bin", "full", "env1", "1.0.0")
        self.addr = ".".join(["10", "1", "2", "3"])
        write(os.path.join(self.set_dir, "firmware.bin"), ("\x00mqtt://%s\x00nas.lan\x00" % self.addr).encode())

    def tearDown(self):
        """Removes the temp tree and the log of the run."""
        self.tmp.cleanup()
        with contextlib.suppress(FileNotFoundError):
            os.remove("/tmp/prod-scan-release.log")

    def run_main(self, argv, table):
        """(exit code, output) of scan_release.main with the pattern exception `table`."""
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = scan_release.main(argv, self.env, self.product, table)
        return code, out.getvalue()

    def test_allowed_value_passes_unlisted_fails(self):
        table = {"private address:" + self.addr: "broker default of a private build"}
        code, out = self.run_main([self.set_dir], table)
        self.assertEqual((code, out.count("FAIL ")), (1, 1))
        self.assertIn("FAIL %s: home host 'na***' at 0x11\n" % os.path.join(self.set_dir, "firmware.bin"), out)

    def test_all_listed_exit_0(self):
        table = {"private address:" + self.addr: "broker", "home host:nas.lan": "host"}
        self.assertEqual(self.run_main([self.set_dir], table), (0, "SCANNED 1 set(s) scanned, 0 finding(s)\n"
                                                                   "log: /tmp/prod-scan-release.log\n"))

    def test_kind_must_match(self):
        code, out = self.run_main([self.set_dir], {"home host:" + self.addr: "x", "home host:nas.lan": "y"})
        self.assertEqual(code, 1)
        self.assertIn("private address '10***'", out)

    def test_stale_entry_fails(self):
        table = {"private address:" + self.addr: "broker", "home host:nas.lan": "host",
                 "home host:old.lan": "removed host"}
        code, out = self.run_main([self.set_dir], table)
        self.assertEqual((code, out.count("FAIL ")), (1, 1))
        self.assertIn("FAIL RELEASE_PATTERN_ALLOWED: stale exception home host 'ol***' (no finding in the scanned "
                      "files)\n", out)
        self.assertIn("SCANNED 1 set(s) scanned, 1 finding(s)", out)

    def test_not_used_with_public(self):
        table = {"private address:" + self.addr: "broker", "home host:nas.lan": "host"}
        code, out = self.run_main(["--public", self.set_dir], table)
        self.assertEqual((code, out.count("FAIL "), out.count("stale")), (1, 2, 0))

    def test_listed_value_not_exempted(self):
        write(os.path.join(self.set_dir, "firmware.bin"), b"\x00testnet\x00")
        code, out = self.run_main([self.set_dir], {"private address:testnet": "wrong use"})
        self.assertEqual(code, 1)
        self.assertIn("listed value 'Te***'", out)

    def test_absolute_path_not_exemptable(self):
        code, out = self.run_main([self.set_dir], {"absolute path:/mnt/devel": "not allowed"})
        self.assertEqual(code, 2)
        self.assertIn("RELEASE_PATTERN_ALLOWED: entry absolute path:/mnt/devel is not", out)

    def test_missing_why_exit_2(self):
        code, out = self.run_main([self.set_dir], {"home host:nas.lan": " "})
        self.assertEqual(code, 2)
        self.assertIn("RELEASE_PATTERN_ALLOWED: entry home host:nas.lan has no why text\n", out)

    def test_not_a_dict_exit_2(self):
        self.assertEqual(self.run_main([self.set_dir], ["home host:nas.lan"])[0], 2)

    def test_gzip_member_exempted(self):
        packed = gzip.compress(b"<p>nas.lan</p>")
        write(os.path.join(self.set_dir, "firmware.bin"), b"\x00clean\x00" + packed)
        self.assertEqual(self.run_main([self.set_dir], {"home host:nas.lan": "page"})[0], 0)

    def test_tree_stale_entry_fails(self):
        tree = os.path.join(self.root, "tree")
        write(os.path.join(tree, "a.txt"), "nothing\n")
        code, out = self.run_main(["--tree", tree], {"home host:nas.lan": "host"})
        self.assertEqual((code, out.count("stale exception")), (1, 1))


if __name__ == "__main__":
    unittest.main()
