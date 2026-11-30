# Unit tests of platform/scripts/build/prefix_map.py (stdlib unittest): flags per directory, skipped empty and repeated
# paths, nested dirs ordered so the longer one wins.
# Run: python3 platform/scripts/build/test_prefix_map.py
"""Tests of prefix_map."""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import prefix_map  # noqa: E402


class PrefixFlagsTests(unittest.TestCase):
    """Flags built from (path, neutral) pairs."""

    def test_one_dir_gives_file_and_macro_map(self):
        """One directory gives exactly the file and macro map."""
        self.assertEqual(prefix_map.prefix_flags([("/a/proj", ".")]),
                         ["-ffile-prefix-map=/a/proj=.", "-fmacro-prefix-map=/a/proj=."])

    def test_empty_and_repeated_paths_skipped(self):
        """An empty path and a repeat (also with a trailing slash) add nothing."""
        self.assertEqual(prefix_map.prefix_flags([("", "x"), ("/c", "pio"), ("/c/", "pio")]),
                         ["-ffile-prefix-map=/c=pio", "-fmacro-prefix-map=/c=pio"])

    def test_nested_dir_comes_last(self):
        """A nested dir follows its parent, so GCC (last match wins) maps it by its own entry."""
        flags = prefix_map.prefix_flags([("/h/u/proj/.pio", "build"), ("/h/u/proj", ".")])
        self.assertEqual(flags, ["-ffile-prefix-map=/h/u/proj=.", "-fmacro-prefix-map=/h/u/proj=.",
                                 "-ffile-prefix-map=/h/u/proj/.pio=build", "-fmacro-prefix-map=/h/u/proj/.pio=build"])

    def test_no_dirs(self):
        """No directories, no flags."""
        self.assertEqual(prefix_map.prefix_flags([]), [])


if __name__ == "__main__":
    unittest.main()
