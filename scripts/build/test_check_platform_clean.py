#!/usr/bin/env python3
# Tests of check_platform_clean.py on small trees in a temp directory.
# Run: python3 scripts/build/test_check_platform_clean.py

import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_platform_clean as clean  # noqa: E402

# Names file with neutral words (test/scripts/release_names/names.txt).
_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
_NAMES = os.path.join(_ROOT, "test", "scripts", "release_names", "names.txt")

_BASE = ("template <typename F>\nconcept PlatformFeatures = requires(const F &f) {\n"
         + "".join("  { f.%s } -> x;\n" % n for n in clean.PLATFORM_FEATURES) + "};\n")


class CleanTest(unittest.TestCase):
    """One requirement per test; every tree starts with only a valid board_base.h."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name
        self.write("lib/core/board_base/src/board_base.h", _BASE)

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, rel, text):
        """Writes file `rel` of the tree."""
        path = os.path.join(self.root, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)

    def test_clean_tree_has_no_error(self):
        self.assertEqual(clean.check(self.root, _NAMES), [])

    def test_real_tree_is_clean(self):
        """The real tree, with the operator's names file when ESP_PLATFORM_NAMES names one (else without names)."""
        self.assertEqual(clean.check(_ROOT), [])

    def test_without_names_file_name_rule_skipped(self):
        self.write("src/a.cpp", "// acmecorp\n")
        self.assertEqual(clean.check(self.root, ""), [])

    def test_missing_names_file_reported(self):
        missing = os.path.join(self.root, "none.txt")
        self.assertEqual(clean.check(self.root, missing),
                         ["names file %s missing (ESP_PLATFORM_NAMES or --names)" % missing])

    def test_names_from_environment(self):
        self.write("src/a.cpp", "// acmecorp\n")
        old = os.environ.get(clean.NAMES_ENV)
        os.environ[clean.NAMES_ENV] = _NAMES
        try:
            self.assertEqual(clean.check(self.root), ["src/a.cpp: 1 line(s) with a product name, 0 allowed"])
        finally:
            if old is None:
                del os.environ[clean.NAMES_ENV]
            else:
                os.environ[clean.NAMES_ENV] = old

    def test_names_file_beside_repository_used(self):
        tree = os.path.join(self.root, "repo")
        os.makedirs(tree)
        with open(os.path.join(self.root, clean.DEFAULT_NAMES_FILE), "w", encoding="utf-8") as f:
            f.write("acmecorp\n")
        self.assertEqual(clean.default_names_path(tree), os.path.join(self.root, clean.DEFAULT_NAMES_FILE))
        old = os.environ.pop(clean.NAMES_ENV, None)
        try:
            self.assertEqual(clean.names_path_for(tree), os.path.join(self.root, clean.DEFAULT_NAMES_FILE))
        finally:
            if old is not None:
                os.environ[clean.NAMES_ENV] = old

    def test_names_file_beside_product_when_tree_is_submodule(self):
        product = os.path.join(self.root, "prod")
        os.makedirs(os.path.join(product, "platform"))
        open(os.path.join(product, "platformio.ini"), "w").close()
        self.assertEqual(clean.repo_dir(os.path.join(product, "platform")), product)
        self.assertEqual(clean.default_names_path(os.path.join(product, "platform")), "")
        with open(os.path.join(self.root, clean.DEFAULT_NAMES_FILE), "w", encoding="utf-8") as f:
            f.write("acmecorp\n")
        self.assertEqual(clean.default_names_path(os.path.join(product, "platform")),
                         os.path.join(self.root, clean.DEFAULT_NAMES_FILE))

    def test_no_names_file_anywhere_gives_empty_path(self):
        tree = os.path.join(self.root, "repo")
        os.makedirs(tree)
        old = os.environ.pop(clean.NAMES_ENV, None)
        try:
            self.assertEqual(clean.names_path_for(tree), "")
        finally:
            if old is not None:
                os.environ[clean.NAMES_ENV] = old

    def test_read_names_format(self):
        pattern = clean.read_names("# comment\n\n  acme  \n=Gizmo\n=GIZ_\n")
        self.assertEqual([bool(pattern.search(t)) for t in ("ACME", "Gizmo", "gizmo", "Gizmos", "GIZ_X", "XGIZ_")],
                         [True, True, False, False, True, False])

    def test_read_names_empty(self):
        self.assertIsNone(clean.read_names("# only a comment\n\n"))

    def test_agent_tooling_refused(self):
        self.write("src/a.cpp", "// see CLAUDE.md\n")
        self.assertEqual(clean.check(self.root, _NAMES), ["src/a.cpp: 1 line(s) with a product name, 0 allowed"])

    def test_upward_include_refused(self):
        self.write("src/a/a.cpp", '#include "ui/ui.h"\n')
        self.assertEqual(clean.check(self.root, _NAMES), ["src/a/a.cpp: upward include: ui/ui.h"])

    def test_include_climbing_out_refused(self):
        self.write("src/a/a.cpp", '#include "../../x/y.h"\n')
        self.assertEqual(clean.check(self.root, _NAMES), ["src/a/a.cpp: include climbs out: ../../x/y.h"])

    def test_product_header_and_tree_header_allowed(self):
        self.write("src/a/a.h", "\n")
        self.write("src/a/a.cpp", '#include "a/a.h"\n#include "app/app_config.h"\n#include "board_base.h"\n')
        self.assertEqual(clean.check(self.root, _NAMES), [])

    def test_product_name_refused(self):
        self.write("src/a.cpp", "// starts the Acmecorp task\n")
        self.assertEqual(clean.check(self.root, _NAMES), ["src/a.cpp: 1 line(s) with a product name, 0 allowed"])

    def test_listed_name_refused_in_any_case_and_any_path(self):
        for rel in ("lib/diag/x/src/a.cpp", "src/diag/rx/a.cpp", "test/native/diag/test_x/t.cpp", "README.txt"):
            self.write(rel, "// a ACMECORP module, acmecorp.example\n")
        self.assertEqual(clean.check(self.root, _NAMES), [
            "README.txt: 1 line(s) with a product name, 0 allowed",
            "lib/diag/x/src/a.cpp: 1 line(s) with a product name, 0 allowed",
            "src/diag/rx/a.cpp: 1 line(s) with a product name, 0 allowed",
            "test/native/diag/test_x/t.cpp: 1 line(s) with a product name, 0 allowed"])

    def test_technical_names_allowed_in_any_path(self):
        line = "// the CLU polls a TF-Bus SmartPanel, a 1-Wire hub, OM, Modbus, Lua, LVGL, telnet, TFTP, a GATE\n"
        for rel in ("src/net/a.cpp", "lib/core/x/src/a.h", "lib/diag/x/src/a.cpp", "scripts/build/x.py"):
            self.write(rel, line)
        self.assertEqual(clean.check(self.root, _NAMES), [])

    def test_consumer_product_names_refused(self):
        self.write("src/a.cpp", "// myWidgetBridge\n// the Gizmo Bridge service\n// GIZMO_BOARD\n")
        self.assertEqual(clean.check(self.root, _NAMES), ["src/a.cpp: 3 line(s) with a product name, 0 allowed"])

    def test_owner_name_refused(self):
        self.write("src/net/a.cpp", "// monitor.lan.example-owner.com\n")
        self.assertEqual(clean.check(self.root, _NAMES), ["src/net/a.cpp: 1 line(s) with a product name, 0 allowed"])

    def test_private_address_refused_and_documentation_address_allowed(self):
        self.write("src/net/a.cpp", "// 10.77.12.104\n// 192.0.2.10 198.51.100.7 203.0.113.250\n")
        self.assertEqual(clean.check(self.root, _NAMES), ["src/net/a.cpp:1: address 10.77.12.104"])

    def test_worktree_git_file_not_scanned(self):
        self.write(".git", "gitdir: /x/acmecorp/.git/worktrees/tfbus\n")
        self.assertEqual(clean.check(self.root, _NAMES), [])

    def test_cased_product_name_refused_and_plain_word_allowed(self):
        self.write("src/a.cpp", "// the gizmo page\n// Gizmo only\n")
        self.assertEqual(clean.check(self.root, _NAMES), ["src/a.cpp: 1 line(s) with a product name, 0 allowed"])

    def test_baseline_allows_its_count(self):
        self.write("src/a.cpp", "// Acmecorp\n")
        self.write(clean._BASELINE, "1 src/a.cpp\n")
        self.assertEqual(clean.check(self.root, _NAMES), [])

    def test_baseline_refuses_more(self):
        self.write("src/a.cpp", "// Acmecorp\n// Acmecorp\n")
        self.write(clean._BASELINE, "1 src/a.cpp\n")
        self.assertEqual(clean.check(self.root, _NAMES), ["src/a.cpp: 2 line(s) with a product name, 1 allowed"])

    def test_baseline_must_follow_a_fall(self):
        self.write("src/a.cpp", "// plain\n")
        self.write(clean._BASELINE, "1 src/a.cpp\n")
        self.assertEqual(clean.check(self.root, _NAMES),
                         ["src/a.cpp: 0 line(s) with a product name, baseline still says 1: lower it"])

    def test_eighth_board_field_refused(self):
        self.write("src/a.cpp", "if constexpr (board::kFeatures.display) {}\n")
        self.assertEqual(clean.check(self.root, _NAMES),
                         ["src/a.cpp: board field display is not one of the seven of PlatformFeatures"])

    def test_board_field_in_comment_allowed(self):
        self.write("src/a.cpp", "// board::kFeatures.display\n/* kFeatures.other */\n")
        self.assertEqual(clean.check(self.root, _NAMES), [])

    def test_concept_with_eighth_field_refused(self):
        self.write("lib/core/board_base/src/board_base.h", _BASE.replace("};\n", "  { f.display } -> x;\n};\n"))
        got = clean.check(self.root, _NAMES)
        self.assertEqual(len(got), 1)
        self.assertIn("PlatformFeatures holds", got[0])

    def test_address_refused_and_fixed_ones_allowed(self):
        self.write("docs/a.md", "see 10.0.0.1 or 127.0.0.1\n")
        self.assertEqual(clean.check(self.root, _NAMES), ["docs/a.md:1: address 10.0.0.1"])

    def test_address_in_a_native_test_allowed(self):
        self.write("test/native/net/a.cpp", "// 10.0.0.1\n")
        self.assertEqual(clean.check(self.root, _NAMES), [])

    def test_build_output_at_the_root_not_scanned(self):
        self.write("build/coverage/a.html", "Acmecorp\n")
        self.assertEqual(clean.check(self.root, _NAMES), [])

    def test_scripts_build_is_scanned(self):
        self.write("scripts/build/a.py", "# Acmecorp\n")
        self.assertEqual(clean.check(self.root, _NAMES),
                         ["scripts/build/a.py: 1 line(s) with a product name, 0 allowed"])

    def test_fixture_not_scanned(self):
        self.write("fixture/src/a.cpp", "// Acmecorp 10.0.0.1\n")
        self.assertEqual(clean.check(self.root, _NAMES), [])


if __name__ == "__main__":
    unittest.main()
