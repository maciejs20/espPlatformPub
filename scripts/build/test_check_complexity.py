# Tests of platform/scripts/build/check_complexity.py (lizard gate of C++ and page JavaScript, X-12).
# Run from the project root: python3 platform/scripts/build/test_check_complexity.py
"""Tests of check_complexity."""

import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import check_complexity  # noqa: E402


def js_function(name, branches):
    """JavaScript source of one function `name` with `branches` if statements (CCN = branches + 1)."""
    body = "".join("  if (x === %d) { y += %d; }\n" % (i, i) for i in range(branches))
    return "function %s(x) {\n  let y = 0;\n%s  return y;\n}\n" % (name, body)


class JsRootsTest(unittest.TestCase):
    """Which page script directories are measured."""

    def setUp(self):
        """Fresh temporary project with web/js and a platform/web without js/."""
        self.tmp = tempfile.TemporaryDirectory()
        os.makedirs(os.path.join(self.tmp.name, "web", "js", "sub"))
        os.makedirs(os.path.join(self.tmp.name, "platform", "web"))

    def tearDown(self):
        """Removes the temporary project."""
        self.tmp.cleanup()

    def test_only_existing_js_dirs(self):
        """A web dir without js/ is left out; order follows WEB_DIRS."""
        self.assertEqual(["web/js"], check_complexity.js_roots(self.tmp.name, ("platform/web", "web")))

    def test_both_dirs_in_order(self):
        """Both js dirs, shared page first."""
        os.makedirs(os.path.join(self.tmp.name, "platform", "web", "js"))
        self.assertEqual(["platform/web/js", "web/js"],
                         check_complexity.js_roots(self.tmp.name, ("platform/web", "web")))

    def test_no_web_dirs(self):
        """No WEB_DIRS: no page roots."""
        self.assertEqual([], check_complexity.js_roots(self.tmp.name, ()))


@unittest.skipIf(check_complexity.find_lizard() is None, "lizard not installed")
class MeasureJsTest(unittest.TestCase):
    """lizard measures nested page scripts at the same limit."""

    def setUp(self):
        """Temporary project with a function at the limit (18) and one above it (19) in web/js/sub/."""
        self.tmp = tempfile.TemporaryDirectory()
        self.cwd = os.getcwd()
        js = os.path.join(self.tmp.name, "web", "js", "sub")
        os.makedirs(js)
        with open(os.path.join(js, "page.js"), "w", encoding="utf-8") as f:
            f.write(js_function("atLimit", 17) + js_function("overLimit", 18))
        os.chdir(self.tmp.name)

    def tearDown(self):
        """Back to the old directory, temporary project removed."""
        os.chdir(self.cwd)
        self.tmp.cleanup()

    def test_ccn_of_nested_js(self):
        """Exact CCN per function; only overLimit is above the hard limit."""
        rows = check_complexity.measure(check_complexity.find_lizard(), ["web/js"])
        ccn = {name: value for _, _, name, value in rows}
        self.assertEqual({"atLimit": 18, "overLimit": 19}, ccn)
        self.assertEqual(["overLimit"], [r[2] for r in rows if r[3] > check_complexity.kHardLimit])


if __name__ == "__main__":
    unittest.main()
