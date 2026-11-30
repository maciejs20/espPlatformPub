#!/usr/bin/env python3
# Unit tests of the page size script scripts/build/web_size.py (stdlib unittest) on a temp tree.
# Run: PLATFORM_FIXTURE=1 python3 scripts/build/test_web_size.py
"""Tests of the web page size script."""

import contextlib
import gzip
import io
import os
import shutil
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import web_files  # noqa: E402
import web_size  # noqa: E402
from web_strip import strip_file  # noqa: E402

PARTITIONS = ("# Name, Type, SubType, Offset, Size, Flags\n"
              "nvs,      data, nvs,  0x9000,  0x5000,\n"
              "app0,     app,  ota_0, 0x10000, 0x2000,\n"
              "app1,     app,  ota_1, 0x12000, 0x1000,\n")


def write(root, rel, text):
    """Writes `text` to `rel` below `root`; returns the full path."""
    path = os.path.join(root, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)
    return path


class WebSizeTests(unittest.TestCase):
    """Page sizes, partition limit and the command line."""

    def setUp(self):
        """A fresh temp tree with two page directories."""
        self.root = tempfile.mkdtemp()
        self.a = os.path.join(self.root, "a")
        self.b = os.path.join(self.root, "b")
        write(self.a, "index.html", "<!-- note -->\n<p>x</p>\n")
        write(self.a, "style.css", "/* c */\nbody { margin: 0; }\n")
        write(self.b, "js/app.js", "// c\n'use strict';\n")

    def tearDown(self):
        """Removes the temp tree."""
        shutil.rmtree(self.root)

    def test_page_sizes_match_strip_and_gzip(self):
        """Counts and byte sums equal stripping and gzip level 9 of each file of both directories."""
        count, raw_b, stripped_b, gz_b = web_size.page_sizes([self.a, self.b])
        files = {"index.html": self.a, "style.css": self.a, "js/app.js": self.b}
        raws = {}
        for rel, d in files.items():
            with open(os.path.join(d, rel), "rb") as f:
                raws[rel] = f.read()
        _h, embedded = web_files.page_set(dict(sorted(raws.items())))
        stripped = {n: strip_file(n, r) for n, r in embedded.items()}
        self.assertEqual(count, 3)
        self.assertEqual(raw_b, sum(len(r) for r in embedded.values()))
        self.assertEqual(stripped_b, sum(len(s) for s in stripped.values()))
        self.assertEqual(gz_b, sum(len(gzip.compress(s, compresslevel=9, mtime=0)) for s in stripped.values()))

    def test_page_sizes_duplicate_path_raises(self):
        """A path in both directories is refused like embed_web.py does."""
        write(self.b, "index.html", "<p>y</p>\n")
        with self.assertRaises(ValueError):
            web_size.page_sizes([self.a, self.b])

    def test_app_partition_smallest(self):
        """The smallest app partition is the limit; data partitions are ignored."""
        self.assertEqual(web_size.app_partition_size(write(self.root, "p.csv", PARTITIONS)), 0x1000)

    def test_app_partition_none(self):
        """A table without an app partition gives None."""
        self.assertIsNone(web_size.app_partition_size(write(self.root, "p.csv", "nvs, data, nvs, 0x9000, 0x5000,\n")))

    def run_main(self, argv):
        """(exit code, stdout lines) of web_size.main(`argv`) on the fixture product's page."""
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = web_size.main(argv)
        return code, out.getvalue().splitlines()

    def test_main_page_only(self):
        """Without an image four summary lines and exit 0."""
        code, lines = self.run_main([])
        self.assertEqual(code, 0)
        self.assertEqual([line.split(":")[0] for line in lines], ["page files", "raw", "stripped", "gzip"])

    def image(self, size):
        """Path of a temp image of `size` bytes."""
        return write(self.root, "fw.bin", "x" * size)

    def test_main_free_and_projected(self):
        """Free = partition - image; projected = free + baseline - gzip; image at the limit still fits."""
        csv = write(self.root, "p.csv", PARTITIONS)
        code, lines = self.run_main(["--image", self.image(0x1000), "--partitions", csv, "--baseline", "100"])
        gz_b = int(lines[3].split()[1])
        self.assertEqual(code, 0)
        self.assertEqual(lines[4:], ["app partition: 4096 B", "free: 0 B", "projected free: %d B" % (100 - gz_b)])

    def test_main_image_too_big(self):
        """One byte above the partition: exit 1."""
        csv = write(self.root, "p.csv", PARTITIONS)
        code, lines = self.run_main(["--image", self.image(0x1001), "--partitions", csv])
        self.assertEqual((code, lines[-1]), (1, "free: -1 B"))

    def test_main_missing_file(self):
        """A missing image is a usage error (2)."""
        csv = write(self.root, "p.csv", PARTITIONS)
        code, lines = self.run_main(["--image", os.path.join(self.root, "none.bin"), "--partitions", csv])
        self.assertEqual(code, 2)
        self.assertTrue(lines[-1].startswith("FAIL missing file: "))

    def test_main_no_app_partition(self):
        """A table without an app partition: exit 2."""
        csv = write(self.root, "p.csv", "nvs, data, nvs, 0x9000, 0x5000,\n")
        code, lines = self.run_main(["--image", self.image(1), "--partitions", csv])
        self.assertEqual(code, 2)
        self.assertTrue(lines[-1].startswith("FAIL no app partition"))

    def test_usage_errors(self):
        """Image without table, and baseline without image, exit 2."""
        for argv in (["--image", "x"], ["--baseline", "1"]):
            with self.assertRaises(SystemExit) as cm, contextlib.redirect_stderr(io.StringIO()):
                web_size.parse_args(argv)
            self.assertEqual(cm.exception.code, 2)


if __name__ == "__main__":
    unittest.main()
