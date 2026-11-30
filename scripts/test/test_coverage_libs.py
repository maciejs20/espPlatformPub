# Tests of platform/scripts/test/coverage_libs.py (per-library table and coverage ratchet, X-01) and of the option
# parsing of coverage.sh. Run from the project root: python3 platform/scripts/test/test_coverage_libs.py
"""Tests of coverage_libs."""

import contextlib
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import coverage_libs  # noqa: E402


def line(count, branches=()):
    """One gcovr line record with `count` hits and branch hit counts `branches`."""
    return {"count": count, "branches": [{"count": b} for b in branches]}


# lib/a/x: 4 lines, 3 hit (75 %), 2 branches, 1 hit (50 %); lib/b/y: 2 lines, 2 hit, no branches (100 %);
# a non-code line and a file outside lib/<area>/<lib>/ are ignored.
kReport = {"files": [
    {"file": "lib/a/x/src/x.cpp", "lines": [line(1, (1, 0)), line(0), line(2), line(1),
                                           {"count": 0, "gcovr/noncode": True}]},
    {"file": "lib/b/y/src/y.cpp", "lines": [line(1), line(5)]},
    {"file": "top.cpp", "lines": [line(0)]},
]}


def run(argv):
    """Runs coverage_libs.main(argv); returns (exit code, stdout, stderr)."""
    out, err = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        rc = coverage_libs.main(argv)
    return rc, out.getvalue(), err.getvalue()


class CoverageLibsTest(unittest.TestCase):
    """Table, ratchet and update."""

    def setUp(self):
        """Fresh temporary dir with the report."""
        self.tmp = tempfile.TemporaryDirectory()
        self.report = os.path.join(self.tmp.name, "coverage.json")
        self.base = os.path.join(self.tmp.name, "baseline.json")
        with open(self.report, "w", encoding="utf-8") as f:
            json.dump(kReport, f)

    def tearDown(self):
        """Removes the temporary dir."""
        self.tmp.cleanup()

    def write_base(self, doc):
        """Stores `doc` as the baseline file."""
        with open(self.base, "w", encoding="utf-8") as f:
            json.dump(doc, f)

    def test_table(self):
        """Whole table: ascending by line %, TOTAL 5/6 lines and 1/2 branches."""
        rc, out, _ = run(["--json", self.report])
        self.assertEqual(0, rc)
        self.assertEqual("library                             line% branch%  lines\n"
                         "a/x                                  75.0    50.0      4\n"
                         "b/y                                 100.0   100.0      2\n"
                         "TOTAL                                83.3    50.0      6\n", out)

    def test_ratchet_equal_passes(self):
        """Values equal to the baseline pass."""
        self.write_base({"a/x": {"line": 75.0, "branch": 50.0}, "b/y": {"line": 100.0, "branch": 100.0}})
        rc, out, _ = run(["--json", self.report, "--ratchet", "--baseline", self.base])
        self.assertEqual(0, rc)
        self.assertTrue(out.endswith("coverage ratchet PASS: 2 libraries, 0 drops\n"), out)

    def test_ratchet_drop_fails(self):
        """A branch value 0.1 below the baseline fails with its line; the line value at the baseline does not."""
        self.write_base({"a/x": {"line": 75.0, "branch": 50.1}, "b/y": {"line": 100.0, "branch": 100.0}})
        rc, out, _ = run(["--json", self.report, "--ratchet", "--baseline", self.base])
        self.assertEqual(1, rc)
        self.assertIn("FAIL ratchet a/x branch 50.0 < 50.1\n", out)
        self.assertTrue(out.endswith("coverage ratchet FAIL: 2 libraries, 1 drops\n"), out)

    def test_ratchet_new_and_missing_warn(self):
        """A library new to the baseline and one missing from the report only warn."""
        self.write_base({"a/x": {"line": 70.0, "branch": 40.0}, "c/z": {"line": 90.0, "branch": 90.0}})
        rc, out, _ = run(["--json", self.report, "--ratchet", "--baseline", self.base])
        self.assertEqual(0, rc)
        self.assertIn("WARN ratchet b/y: not in the baseline (coverage.sh --ratchet-update stores it)\n", out)
        self.assertIn("WARN ratchet c/z: in the baseline, not in the report\n", out)

    def test_ratchet_without_baseline_file(self):
        """A missing baseline file is a usage error (2)."""
        rc, _, err = run(["--json", self.report, "--ratchet", "--baseline", self.base])
        self.assertEqual(2, rc)
        self.assertIn("not found", err)

    def test_ratchet_damaged_baseline(self):
        """Malformed JSON and a wrong shape are refused with 2."""
        with open(self.base, "w", encoding="utf-8") as f:
            f.write("{bad")
        self.assertEqual(2, run(["--json", self.report, "--ratchet", "--baseline", self.base])[0])
        self.write_base({"a/x": 75})
        self.assertEqual(2, run(["--json", self.report, "--ratchet", "--baseline", self.base])[0])

    def test_unreadable_report(self):
        """A missing report is refused with 2."""
        self.assertEqual(2, run(["--json", os.path.join(self.tmp.name, "none.json")])[0])

    def test_update_creates_then_only_raises(self):
        """--update writes the current values; a later update keeps higher stored values and missing libraries."""
        self.assertEqual(0, run(["--json", self.report, "--update", "--baseline", self.base])[0])
        with open(self.base, encoding="utf-8") as f:
            self.assertEqual({"a/x": {"branch": 50.0, "line": 75.0}, "b/y": {"branch": 100.0, "line": 100.0}},
                             json.load(f))
        self.write_base({"a/x": {"line": 80.0, "branch": 10.0}, "c/z": {"line": 1.0, "branch": 2.0}})
        self.assertEqual(0, run(["--json", self.report, "--update", "--baseline", self.base])[0])
        with open(self.base, encoding="utf-8") as f:
            self.assertEqual({"a/x": {"branch": 50.0, "line": 80.0}, "b/y": {"branch": 100.0, "line": 100.0},
                              "c/z": {"branch": 2.0, "line": 1.0}}, json.load(f))
        self.assertFalse(os.path.exists(self.base + ".tmp"))

    def test_default_baseline_from_config(self):
        """Without --baseline the path is COVERAGE_BASELINE of project_config, under the project root."""
        import project_paths  # noqa: E402
        import project_config  # noqa: E402
        self.assertEqual(os.path.join(project_paths.PROJECT_DIR, project_config.COVERAGE_BASELINE),
                         coverage_libs.default_baseline())


class CoverageShOptionsTest(unittest.TestCase):
    """coverage.sh refuses wrong options before any work."""

    def run_sh(self, *args):
        """Exit code and stderr of coverage.sh with `args`, run in an empty temporary directory."""
        with tempfile.TemporaryDirectory() as tmp:
            r = subprocess.run(["bash", os.path.join(HERE, "coverage.sh"), *args], cwd=tmp,
                               capture_output=True, text=True, check=False)
        return r.returncode, r.stderr

    def test_unknown_option(self):
        """An unknown option prints the usage and exits 2."""
        rc, err = self.run_sh("--bogus")
        self.assertEqual(2, rc)
        self.assertTrue(err.startswith("usage: platform/scripts/test/coverage.sh"), err)

    def test_both_ratchet_modes(self):
        """--ratchet and --ratchet-update together are refused."""
        self.assertEqual(2, self.run_sh("--ratchet", "--ratchet-update")[0])

    def test_valid_options_reach_the_directory_check(self):
        """Valid options pass parsing and stop at the missing platformio.ini (exit 2, its own message)."""
        rc, err = self.run_sh("--diff", "abc", "--ratchet")
        self.assertEqual(2, rc)
        self.assertIn("no platformio.ini", err)


if __name__ == "__main__":
    unittest.main()
