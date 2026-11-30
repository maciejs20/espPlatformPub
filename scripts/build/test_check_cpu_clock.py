#!/usr/bin/env python3
# Tests of check_cpu_clock in check_targets.py: who may change the CPU clock.
# Usage: PLATFORM_FIXTURE=1 python3 scripts/build/test_check_cpu_clock.py

import os
import sys
import tempfile
import unittest
from unittest import mock

os.environ["PLATFORM_FIXTURE"] = "1"
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_targets  # noqa: E402


class CheckCpuClock(unittest.TestCase):
    """The rule on a temporary tree with both firmware trees of a product."""

    def run_on(self, files):
        """Writes `files` (path: text) into a temporary tree and returns the file:line part of each error."""
        with tempfile.TemporaryDirectory() as root:
            for rel, text in files.items():
                path = os.path.join(root, rel)
                os.makedirs(os.path.dirname(path), exist_ok=True)
                with open(path, "w", encoding="utf-8") as f:
                    f.write(text)
            with mock.patch.object(check_targets.project_config, "INCLUDE_ROOTS", ("src", "platform/src")):
                return [":".join(e.split(":")[:2]) for e in check_targets.check_cpu_clock(root)]

    def test_set_cpu_frequency_forbidden_everywhere(self):
        """setCpuFrequencyMhz is an error in both trees and in the clock file."""
        call = "setCpuFrequencyMhz(80);\n"
        self.assertEqual(self.run_on({"src/a.cpp": call, "platform/src/core/cpu_clock.cpp": call}),
                         ["src/a.cpp:1", "platform/src/core/cpu_clock.cpp:1"])

    def test_pm_configure_only_in_clock_file(self):
        """esp_pm_configure is allowed in the clock file of either tree, an error elsewhere."""
        call = "esp_pm_configure(&c);\n"
        self.assertEqual(self.run_on({"src/core/cpu_clock.cpp": call, "platform/src/core/cpu_clock.cpp": call,
                                      "src/power/p.cpp": call}), ["src/power/p.cpp:1"])

    def test_comment_and_read_are_not_calls(self):
        """A comment and getCpuFrequencyMhz pass."""
        self.assertEqual(self.run_on({"src/a.cpp": "// setCpuFrequencyMhz(80)\nx = getCpuFrequencyMhz();\n"}), [])


if __name__ == "__main__":
    unittest.main()
