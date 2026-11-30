#!/usr/bin/env python3
# Tests of check_targets.with_link_variants() (every board with Wi-Fi is also checked without it, 0.37.1) and of the
# include check on the real tree with that board set.
# Run: PLATFORM_FIXTURE=1 python3 scripts/build/test_link_variants.py

import os
import sys
import unittest

os.environ.setdefault("PLATFORM_FIXTURE", "1")
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_targets  # noqa: E402


class LinkVariantsTest(unittest.TestCase):
    """One requirement per test."""

    def test_wifi_board_gains_variant_without_wifi(self):
        self.assertEqual(check_targets.with_link_variants([{"wifi": True, "ethernet": False}]),
                         [{"wifi": True, "ethernet": False}, {"wifi": False, "ethernet": False}])

    def test_board_without_wifi_unchanged(self):
        self.assertEqual(check_targets.with_link_variants([{"wifi": False, "ethernet": True}]),
                         [{"wifi": False, "ethernet": True}])

    def test_variant_equal_to_existing_board_not_repeated(self):
        boards = [{"wifi": True}, {"wifi": False}]
        self.assertEqual(check_targets.with_link_variants(boards), [{"wifi": True}, {"wifi": False}])

    def test_net_header_builds_without_wifi(self):
        root = check_targets.project_paths.PROJECT_DIR
        libs = check_targets.library_dirs(root)
        boards = check_targets.with_link_variants([{"wifi": True}])
        errors = [e for e in check_targets.check_includes(root, libs, boards) if e.startswith("src/net/net.h")]
        self.assertEqual(errors, [])


if __name__ == "__main__":
    unittest.main()
