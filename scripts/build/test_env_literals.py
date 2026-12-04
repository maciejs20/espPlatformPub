#!/usr/bin/env python3
# Tests of env_literals.py (patterns of the operator's environment) and of the source rule of check_targets.py that
# uses it.  Addresses are joined from parts so the tree's own address rule (check_platform_clean.py) stays green.
# Run: python3 scripts/build/test_env_literals.py

import os
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import env_literals  # noqa: E402
import check_targets  # noqa: E402


def ip(*parts):
    """Dotted address text of the int `parts`."""
    return ".".join(str(p) for p in parts)


class PrivateAddressTest(unittest.TestCase):
    """One requirement per test: the RFC 1918 ranges at and around their boundaries."""

    def hits(self, text):
        """Addresses found in `text`."""
        return [v for _, v in env_literals.private_ips(text)]

    def test_ten_range(self):
        self.assertEqual(self.hits("a %s b %s" % (ip(10, 1, 2, 3), ip(11, 1, 2, 3))), [ip(10, 1, 2, 3)])

    def test_172_boundaries(self):
        text = " ".join(ip(172, b, 0, 1) for b in (15, 16, 31, 32))
        self.assertEqual(self.hits(text), [ip(172, 16, 0, 1), ip(172, 31, 0, 1)])

    def test_192_168_ap_subnet_allowed(self):
        text = " ".join(ip(192, 168, c, 7) for c in (3, 4, 5))
        self.assertEqual(self.hits(text), [ip(192, 168, 3, 7), ip(192, 168, 5, 7)])

    def test_range_text_with_prefix_allowed(self):
        self.assertEqual(self.hits(ip(10, 0, 0, 0) + "/8"), [])

    def test_bare_network_address_hit(self):
        self.assertEqual(self.hits(ip(10, 0, 0, 0)), [ip(10, 0, 0, 0)])

    def test_mask_not_hit(self):
        self.assertEqual(self.hits(ip(255, 255, 0, 0)), [])

    def test_documentation_range_not_hit(self):
        self.assertEqual(self.hits(ip(192, 0, 2, 10)), [])

    def test_octet_above_255_not_hit(self):
        self.assertEqual(self.hits(ip(10, 300, 0, 1)), [])

    def test_longer_dotted_number_not_hit(self):
        self.assertEqual(self.hits(ip(1, 10, 1, 2, 3)), [])

    def test_offset_reported(self):
        self.assertEqual(env_literals.private_ips("ab " + ip(10, 0, 0, 1)), [(3, ip(10, 0, 0, 1))])


class HomeHostTest(unittest.TestCase):
    """One requirement per test: home network host names and what is not one."""

    def test_lan_suffix(self):
        self.assertTrue(env_literals.is_home_host("broker.lan"))

    def test_lan_label(self):
        self.assertTrue(env_literals.is_home_host("box.lan.example.com"))

    def test_local_suffix_any_case(self):
        self.assertTrue(env_literals.is_home_host("Printer.LOCAL"))

    def test_trailing_dot(self):
        self.assertTrue(env_literals.is_home_host("box.local."))

    def test_service_name_allowed(self):
        self.assertFalse(env_literals.is_home_host("_startup-portal._tcp.local"))

    def test_bare_suffix_not_host(self):
        self.assertFalse(env_literals.is_home_host(".local"))

    def test_member_access_not_host(self):
        self.assertFalse(env_literals.is_home_host("s.local"))

    def test_other_domain_not_host(self):
        self.assertFalse(env_literals.is_home_host("host.example.com"))

    def test_lan_as_first_label_not_host(self):
        self.assertFalse(env_literals.is_home_host("lan.example.com"))

    def test_hosts_in_text(self):
        self.assertEqual(env_literals.home_hosts('x = "nas.lan"; fmt "%s.local"'), [(5, "nas.lan")])


class FindingsTest(unittest.TestCase):
    """One requirement per test: the secrets include and the combined result."""

    def test_include_quotes_and_brackets(self):
        text = '#include "app/secrets.h"\n# include <app/secrets.h>\n#include "app/other.h"\n'
        self.assertEqual(env_literals.secrets_includes(text), [0, 25])

    def test_findings_sorted_with_kinds(self):
        text = "nas.lan " + ip(10, 0, 0, 2) + ' #include "app/secrets.h"'
        self.assertEqual(env_literals.findings(text), [(0, "home host", "nas.lan"), (8, "private address",
                                                                                   ip(10, 0, 0, 2)),
                                                       (17, "secrets include", "app/secrets.h")])


class SourceRuleTest(unittest.TestCase):
    """One requirement per test: the environment rule of check_targets.py."""

    def test_line_error_format(self):
        self.assertEqual(check_targets.env_literal_line_errors("src/a.cpp", "ok\n// see nas.lan\n", frozenset()),
                         ["src/a.cpp:2: home host of the operator's environment (op. 2026-11-02): nas.lan"])

    def test_allowed_entry_of_shared_file_inside_product(self):
        allowed = frozenset(["lib/x.h:nas.lan"])
        self.assertEqual(check_targets.env_literal_line_errors("platform/lib/x.h", "nas.lan", allowed), [])

    def test_allowed_entry_other_file_still_hit(self):
        allowed = frozenset(["lib/x.h:nas.lan"])
        self.assertEqual(len(check_targets.env_literal_line_errors("lib/y.h", "nas.lan", allowed)), 1)

    def test_tree_scan_sources_and_pages(self):
        files = {"src/a.cpp": "int a;\n", "web/js/p.js": "// " + ip(192, 168, 1, 9) + "\n",
                 "lib/vendor/v/v.h": "// nas.lan\n", "web/x.txt": "nas.lan\n"}
        with tempfile.TemporaryDirectory() as root:
            for rel, text in files.items():
                path = os.path.join(root, rel)
                os.makedirs(os.path.dirname(path), exist_ok=True)
                with open(path, "w", encoding="utf-8") as f:
                    f.write(text)
            got = check_targets.check_env_literals(root)
        self.assertEqual(got, ["web/js/p.js:1: private address of the operator's environment (op. 2026-11-02): "
                               + ip(192, 168, 1, 9)])

    def _tree(self, root, files):
        """Writes `files` (relative path: text) below `root`."""
        for rel, text in files.items():
            path = os.path.join(root, rel)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "w", encoding="utf-8") as f:
                f.write(text)

    def test_tree_scan_svg_and_json_pages(self):
        """Every text type embed_web.py packs is scanned, also .svg and .json (R10-13)."""
        files = {"web/img/a.svg": "<svg><!-- nas.lan --></svg>\n", "web/m.json": '{"h": "nas.lan"}\n',
                 "web/x.ico": "nas.lan\n"}
        with tempfile.TemporaryDirectory() as root:
            self._tree(root, files)
            got = check_targets.check_env_literals(root)
        self.assertEqual(got, ["web/img/a.svg:1: home host of the operator's environment (op. 2026-11-02): nas.lan",
                               "web/m.json:1: home host of the operator's environment (op. 2026-11-02): nas.lan"])


class PathAndIdTest(unittest.TestCase):
    """One requirement per test: absolute paths, NAS metadata and internal IDs (public build, 0.34.0)."""

    def test_abs_paths_hit(self):
        text = "a /mnt/devel/x b /home/user1/y c /mnt/nas"
        self.assertEqual([v for _, v in env_literals.abs_paths(text)], ["/mnt/devel", "/home/user1", "/mnt/nas"])

    def test_abs_paths_non_hit(self):
        self.assertEqual(env_literals.abs_paths("/mnt /home /homes/x /usr/local mnt/devel"), [])

    def test_nas_metadata(self):
        self.assertEqual(env_literals.nas_metadata("docs/@eaDir/a.md eaDir"), [5])

    def test_findings_kinds(self):
        got = [(k, v) for _, k, v in env_literals.findings("/mnt/devel @eaDir")]
        self.assertEqual(got, [("absolute path", "/mnt/devel"), ("nas metadata", "@eaDir")])

    def test_internal_ids_hit(self):
        text = "Z-747 (L-205) D-27, F-11; W-10 R-24 CR-12 NL-99 NW-100"
        self.assertEqual([v for _, v in env_literals.internal_ids(text)],
                         ["Z-747", "L-205", "D-27", "F-11", "W-10", "R-24", "CR-12", "NL-99", "NW-100"])

    def test_internal_ids_boundaries(self):
        text = "Z-7 XZ-747 a-Z-12 1Z-12 X-12 z-12 UTF-8 ISO-8859"
        self.assertEqual([v for _, v in env_literals.internal_ids(text)], [])

    def test_internal_ids_not_in_findings(self):
        self.assertEqual(env_literals.findings("Z-747"), [])

class ProductExceptionTest(unittest.TestCase):
    """One requirement per test: the product's exceptions of the environment rule (ENV_LITERAL_ALLOWED, 0.57.0)."""

    def setUp(self):
        """Fresh product tree with a secrets include and a broker address in its own files and a shared-tree copy."""
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name
        self.addr = ip(10, 1, 2, 3)
        self.files = {"src/app/defaults.h": '#include "app/secrets.h"\n',
                      "src/app/secrets.h": 'const char *kHost = "%s";\n' % self.addr}
        for rel, text in self.files.items():
            path = os.path.join(self.root, rel)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "w", encoding="utf-8") as f:
                f.write(text)
        self.table = {"src/app/defaults.h:app/secrets.h": "broker defaults of a private build",
                      "src/app/secrets.h:" + self.addr: "broker address of a private build"}

    def tearDown(self):
        """Removes the temp tree."""
        self.tmp.cleanup()

    def test_allowed_entries_pass(self):
        self.assertEqual(check_targets.check_env_literals(self.root, self.table), [])

    def test_unlisted_finding_fails(self):
        del self.table["src/app/secrets.h:" + self.addr]
        self.assertEqual(check_targets.check_env_literals(self.root, self.table),
                         ["src/app/secrets.h:1: private address of the operator's environment (op. 2026-11-02): "
                          + self.addr])

    def test_without_table_both_fail(self):
        self.assertEqual(len(check_targets.check_env_literals(self.root)), 2)

    def test_stale_entry_fails(self):
        self.table["src/app/defaults.h:nas.lan"] = "host no longer named"
        self.assertEqual(check_targets.check_env_literals(self.root, self.table),
                         ["ENV_LITERAL_ALLOWED: allowed entry src/app/defaults.h:nas.lan has no matching finding any "
                          "more (remove it)"])

    def test_missing_file_entry_is_stale(self):
        self.table["src/app/gone.h:nas.lan"] = "file removed"
        self.assertEqual(check_targets.check_env_literals(self.root, self.table),
                         ["ENV_LITERAL_ALLOWED: allowed entry src/app/gone.h:nas.lan has no matching finding any "
                          "more (remove it)"])

    def test_absent_gitignored_file_not_stale(self):
        """A fresh clone has no gitignored secrets.h: its entry is not stale there."""
        subprocess.run(["git", "init", "-q", self.root], check=True, timeout=30)
        with open(os.path.join(self.root, ".gitignore"), "w", encoding="utf-8") as f:
            f.write("src/app/secrets.h\n")
        os.remove(os.path.join(self.root, "src/app/secrets.h"))
        self.assertEqual(check_targets.check_env_literals(self.root, self.table), [])

    def test_missing_why_fails(self):
        self.table["src/app/secrets.h:" + self.addr] = ""
        self.assertEqual(check_targets.check_env_literals(self.root, self.table),
                         ["ENV_LITERAL_ALLOWED: entry src/app/secrets.h:%s has no why text" % self.addr])

    def test_shared_tree_entry_refused(self):
        self.table["platform/lib/x.h:nas.lan"] = "belongs to the shared tree"
        self.assertEqual(check_targets.check_env_literals(self.root, self.table),
                         ["ENV_LITERAL_ALLOWED: entry platform/lib/x.h:nas.lan names a file of the shared tree; the "
                          "product lists only its own files"])

    def test_malformed_key_and_type_refused(self):
        self.assertEqual(check_targets.product_env_allowed_errors({"nas.lan": "x"}),
                         ["ENV_LITERAL_ALLOWED: entry nas.lan is not \"path:literal\""])
        self.assertEqual(check_targets.product_env_allowed_errors(["a:b"]),
                         ["ENV_LITERAL_ALLOWED: a dict \"path:literal\" -> why is expected"])

    def test_product_entry_never_matches_shared_file(self):
        """A product entry "lib/x.h:..." does not exempt platform/lib/x.h of the shared tree."""
        product = frozenset(["lib/x.h:nas.lan"])
        self.assertEqual(len(check_targets.env_literal_line_errors("platform/lib/x.h", "nas.lan", frozenset(),
                                                                   product)), 1)
        self.assertEqual(check_targets.env_literal_line_errors("lib/x.h", "nas.lan", frozenset(), product), [])


if __name__ == "__main__":
    unittest.main()
