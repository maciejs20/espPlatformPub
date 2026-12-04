#!/usr/bin/env python3
# Tests of check_flash_direct and check_flash_io in check_targets.py: direct flash driver calls only in allowed files,
# and the --wrap link flags of the flash I/O task on every board env.
# Usage: PLATFORM_FIXTURE=1 python3 scripts/build/test_check_flash_io.py

import os
import sys
import tempfile
import unittest
from unittest import mock

os.environ["PLATFORM_FIXTURE"] = "1"
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_targets  # noqa: E402

_TOOLS = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
_SHARED_ALLOWED = {"src/core/supervisor/coredump.cpp": "boot"}


def write_tree(root, files):
    """Writes `files` (path: text) below `root`."""
    for rel, text in files.items():
        path = os.path.join(root, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)


class CheckFlashDirect(unittest.TestCase):
    """The direct-call rule on a temporary product tree (the shared tree below platform/)."""

    def run_on(self, files, product_allowed=None):
        """Writes `files` into a temporary product and returns the file:line part of each error (or the error)."""
        with tempfile.TemporaryDirectory() as root:
            write_tree(root, files)
            with mock.patch.object(check_targets.project_config, "INCLUDE_ROOTS", ("src", "platform/src")), \
                    mock.patch.object(check_targets.project_config, "FLASH_DIRECT_ALLOWED", product_allowed or {},
                                      create=True), \
                    mock.patch.object(check_targets, "_FLASH_DIRECT_ALLOWED", _SHARED_ALLOWED):
                return [":".join(e.split(":")[:2]) for e in check_targets.check_flash_direct(root, _TOOLS)]

    def test_direct_call_outside_allowed_is_error(self):
        """esp_flash_read and spi_flash_mmap in a product file are errors."""
        self.assertEqual(self.run_on({"platform/src/core/supervisor/coredump.cpp": "esp_flash_read(0);\n",
                                      "src/clu/a.cpp": "x = esp_flash_read(0);\nspi_flash_mmap(1);\n"}),
                         ["src/clu/a.cpp:1", "src/clu/a.cpp:2"])

    def test_allowed_files_pass(self):
        """The tree's file below platform/ and the product's listed file pass."""
        self.assertEqual(self.run_on({"platform/src/core/supervisor/coredump.cpp": "esp_flash_read(0);\n",
                                      "src/core/b.cpp": "esp_flash_get_physical_size(0, &n);\n"},
                                     {"src/core/b.cpp": "setup"}), [])

    def test_stale_entry_is_error(self):
        """A listed file without a call is reported."""
        errors = self.run_on({"platform/src/core/supervisor/coredump.cpp": "esp_flash_read(0);\n",
                              "src/core/b.cpp": "int x;\n"}, {"src/core/b.cpp": "setup"})
        self.assertEqual(errors, ["FLASH_DIRECT_ALLOWED: allowed entry src/core/b.cpp has no matching line any more "
                                  "(remove it)"])

    def test_comment_and_partition_call_pass(self):
        """A comment naming the driver and an esp_partition call are no direct calls."""
        self.assertEqual(self.run_on({"platform/src/core/supervisor/coredump.cpp": "esp_flash_read(0);\n",
                                      "src/a.cpp": "// esp_flash_read(x)\nesp_partition_read(p, 0, b, 4);\n"}), [])


class FakeIni:
    """The part of board_features.Ini that check_flash_io reads."""

    def __init__(self, flags):
        """`flags`: env name -> resolved build_flags."""
        self.env_board_dir = {name: "b" for name in flags}
        self.flags_of = flags

    def get(self, section, option):
        """The build_flags of the env of `section`."""
        return self.flags_of[section[4:]]


class CheckFlashIo(unittest.TestCase):
    """The wrap-flag rule against the tree's platformio_common.ini."""

    def test_tree_lists_the_five_functions(self):
        """The tree wraps exactly the five esp_partition flash functions."""
        self.assertEqual(check_targets.wrap_symbols(_TOOLS),
                         ["esp_partition_read", "esp_partition_read_raw", "esp_partition_write",
                          "esp_partition_write_raw", "esp_partition_erase_range"])

    def test_env_with_all_flags_passes(self):
        """An env with every flag passes."""
        flags = " ".join("-Wl,--wrap=%s" % s for s in check_targets.wrap_symbols(_TOOLS))
        self.assertEqual(check_targets.check_flash_io(FakeIni({"a": flags}), _TOOLS), [])

    def test_env_missing_a_flag_is_error(self):
        """An env without one flag, and one without any, are named with what they lack."""
        symbols = check_targets.wrap_symbols(_TOOLS)
        partial = " ".join("-Wl,--wrap=%s" % s for s in symbols[1:])
        errors = check_targets.check_flash_io(FakeIni({"a": partial, "b": "-Wall"}), _TOOLS)
        self.assertEqual(errors, ["a: build_flags lack -Wl,--wrap= for esp_partition_read (add "
                                  "${platform_common.build_flags})",
                                  "b: build_flags lack -Wl,--wrap= for %s (add ${platform_common.build_flags})"
                                  % ", ".join(symbols)])

    def test_tree_without_list_is_error(self):
        """A tree whose platformio_common.ini has no wrap flag is an error."""
        with tempfile.TemporaryDirectory() as tools:
            write_tree(tools, {"platformio_common.ini": "[platform_common]\nlib_archive = yes\n"})
            self.assertEqual(len(check_targets.check_flash_io(FakeIni({"a": ""}), tools)), 1)


if __name__ == "__main__":
    unittest.main()
