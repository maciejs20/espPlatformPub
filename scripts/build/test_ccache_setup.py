# Unit tests of platform/scripts/build/ccache_setup.py (stdlib unittest): which ccache binary is used (CCACHE_DISABLE,
# PATH,
# the ~/.local/bin fallback, none), the cache environment, the wrapped SCons command and the hit/miss parse of
# `ccache --print-stats`.
# Run: python3 platform/scripts/build/test_ccache_setup.py
"""Tests of ccache_setup."""

import os
import stat
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ccache_setup  # noqa: E402


def _no_path(_name):
    """which() stand-in: nothing on PATH."""
    return None


def _on_path(_name):
    """which() stand-in: ccache found on PATH."""
    return "/usr/bin/ccache"


class FindTests(unittest.TestCase):
    """Choice of the ccache binary."""

    def setUp(self):
        """Fresh temp dir for a fake ~/.local/bin/ccache."""
        self.tmp = tempfile.TemporaryDirectory()
        self.local = os.path.join(self.tmp.name, "ccache")

    def tearDown(self):
        """Removes the temp dir."""
        self.tmp.cleanup()

    def _make_local(self, mode):
        """Creates the fake local binary with permission bits `mode`."""
        with open(self.local, "w", encoding="utf-8") as f:
            f.write("#!/bin/sh\n")
        os.chmod(self.local, mode)

    def test_path_first(self):
        """ccache on PATH wins over an installed local binary."""
        self._make_local(stat.S_IRWXU)
        self.assertEqual(ccache_setup.find_ccache({}, _on_path, self.local), "/usr/bin/ccache")

    def test_local_fallback(self):
        """Without PATH ccache the executable ~/.local/bin/ccache is used."""
        self._make_local(stat.S_IRWXU)
        self.assertEqual(ccache_setup.find_ccache({}, _no_path, self.local), self.local)

    def test_local_not_executable(self):
        """A local file without the execute bit is not used."""
        self._make_local(stat.S_IRUSR | stat.S_IWUSR)
        self.assertIsNone(ccache_setup.find_ccache({}, _no_path, self.local))

    def test_missing(self):
        """No binary anywhere: None (the build runs unchanged)."""
        self.assertIsNone(ccache_setup.find_ccache({}, _no_path, self.local))

    def test_disable_set(self):
        """CCACHE_DISABLE=1 switches the wrapper off even with ccache on PATH."""
        self.assertIsNone(ccache_setup.find_ccache({"CCACHE_DISABLE": "1"}, _on_path, self.local))

    def test_disable_empty(self):
        """An empty CCACHE_DISABLE does not switch it off."""
        self.assertEqual(ccache_setup.find_ccache({"CCACHE_DISABLE": ""}, _on_path, self.local), "/usr/bin/ccache")


class EnvTests(unittest.TestCase):
    """Cache settings passed to every ccache call."""

    def test_cache_env(self):
        """Exact variables: dir, size, no cwd in the hash, compiler checked by content."""
        self.assertEqual(ccache_setup.cache_env(), {
            "CCACHE_DIR": os.path.expanduser("~/pio-build/ccache"),
            "CCACHE_MAXSIZE": "5G",
            "CCACHE_NOHASHDIR": "1",
            "CCACHE_COMPILERCHECK": "content",
        })


class WrapTests(unittest.TestCase):
    """Prefix of the SCons compile command."""

    def test_wrapped(self):
        """The quoted ccache path goes before the unchanged command."""
        cmd = "${TEMPFILE('$CC -o $TARGET -c $CFLAGS $SOURCES','$CCCOMSTR')}"
        self.assertEqual(ccache_setup.wrapped(cmd, "/home/u/.local/bin/ccache"),
                         '"/home/u/.local/bin/ccache" ' + cmd)

    def test_empty_command(self):
        """An empty or missing command stays as it is."""
        self.assertEqual(ccache_setup.wrapped("", "/usr/bin/ccache"), "")
        self.assertIsNone(ccache_setup.wrapped(None, "/usr/bin/ccache"))


class StatsTests(unittest.TestCase):
    """Parse of `ccache --print-stats`."""

    def test_sum(self):
        """Hits = direct + preprocessed, misses = cache_miss; other counters ignored."""
        text = ("stats_updated_timestamp\t1761750000\ndirect_cache_hit\t120\npreprocessed_cache_hit\t3\n"
                "cache_miss\t45\ncalled_for_link\t9\n")
        self.assertEqual(ccache_setup.parse_stats(text), (123, 45))

    def test_empty(self):
        """Empty output: zeros."""
        self.assertEqual(ccache_setup.parse_stats(""), (0, 0))

    def test_malformed(self):
        """Lines without a tab or with a non-integer value are ignored."""
        self.assertEqual(ccache_setup.parse_stats("cache_miss 7\ndirect_cache_hit\tx\ncache_miss\t2\n"), (0, 2))


if __name__ == "__main__":
    unittest.main()
