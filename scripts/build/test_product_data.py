#!/usr/bin/env python3
# Unit tests of the optional product data of the scripts (docs/contract.md, "Product data of the scripts"): the
# check_symbols self-test with no fixture directory or no rules, NON_BOARD_ENVS of board_features.  Stdlib unittest; run
# in the product's or the fixture's configuration.
# Run: python3 scripts/build/test_product_data.py
"""Tests of the optional product data of the scripts."""

import os
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import board_features  # noqa: E402
import check_symbols  # noqa: E402
import project_config  # noqa: E402


class SymbolSelfTestTests(unittest.TestCase):
    """check_symbols.self_test of a product without its fixtures."""

    def test_no_fixture_dir_passes(self):
        """No fixture directory: nothing to run, no file read."""
        with mock.patch.object(project_config, "SYMBOL_FIXTURE_DIR", None):
            self.assertEqual(check_symbols.self_test("/nonexistent"), [])

    def test_empty_rules_pass(self):
        """A fixture directory named but no rules: nothing to run."""
        with mock.patch.object(project_config, "SYMBOL_RULES", ()):
            self.assertEqual(check_symbols.self_test("/nonexistent"), [])

    def test_named_dir_with_rules_needs_its_files(self):
        """Rules and a directory named: the fixtures are read, so a missing one is an error of the call."""
        with mock.patch.object(project_config, "SYMBOL_FIXTURE_DIR", "missing"), \
                mock.patch.object(project_config, "SYMBOL_RULES", (("flag", "x", None),)):
            with self.assertRaises(OSError):
                check_symbols.self_test("/nonexistent")


class NonBoardEnvTests(unittest.TestCase):
    """board_features.Ini.envs with the product's list of envs without a board."""

    def setUp(self):
        """Project with one board env, the two host envs and one tool env."""
        self.tmp = tempfile.TemporaryDirectory()
        with open(os.path.join(self.tmp.name, "platformio.ini"), "w", encoding="utf-8") as f:
            f.write("[env:native]\n[env:native_cov]\n[env:board-a]\n[env:tool]\n")

    def tearDown(self):
        """Removes the project."""
        self.tmp.cleanup()

    def test_without_the_list_only_host_envs_are_left_out(self):
        """No NON_BOARD_ENVS in the product's data: the tool env counts as a board env."""
        with mock.patch.object(project_config, "NON_BOARD_ENVS", (), create=True):
            del project_config.NON_BOARD_ENVS
            self.assertEqual(board_features.Ini(self.tmp.name).envs(), ["board-a", "tool"])
            project_config.NON_BOARD_ENVS = ()

    def test_listed_env_is_left_out(self):
        """A listed env is skipped, the board env stays."""
        with mock.patch.object(project_config, "NON_BOARD_ENVS", ("tool",), create=True):
            self.assertEqual(board_features.Ini(self.tmp.name).envs(), ["board-a"])

    def test_check_all_skips_a_listed_env(self):
        """check_all reports the tool env without the list (no board macro) and not with it."""
        with mock.patch.object(project_config, "NON_BOARD_ENVS", ("board-a", "tool"), create=True):
            self.assertEqual(board_features.check_all(self.tmp.name), [])
        with mock.patch.object(project_config, "NON_BOARD_ENVS", ("board-a",), create=True):
            self.assertEqual(board_features.check_all(self.tmp.name),
                             ["tool: no -D%s in build_src_flags" % project_config.BOARD_MACRO])


if __name__ == "__main__":
    unittest.main()
