# Tests of platform/scripts/build/web_strip.py (comment and indentation stripping of the embedded web page, Z-525).
# Run from the project root: python3 platform/scripts/build/test_web_strip.py
"""Tests of web_strip."""

import os
import re
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import web_strip  # noqa: E402
import project_paths  # noqa: E402
import project_config  # noqa: E402

ROOT = project_paths.PROJECT_DIR
WEBS = [os.path.join(ROOT, d) for d in project_config.WEB_DIRS]
NODE = "/usr/bin/node"
INLINE_SCRIPT = re.compile(r"<script[^>]*>(.*?)</script>", re.S)


def node_check(test, source, label):
    """Fails `test` when node --check rejects the JavaScript `source` (named `label` in the message)."""
    with tempfile.NamedTemporaryFile("w", suffix=".js", delete=False, encoding="utf-8") as f:
        f.write(source)
        path = f.name
    try:
        r = subprocess.run([NODE, "--check", path], capture_output=True, text=True, check=False)
        test.assertEqual(0, r.returncode, "%s: %s" % (label, r.stderr))
    finally:
        os.unlink(path)


def read(rel):
    """Text of web/<rel>."""
    for web in WEBS:
        path = os.path.join(web, rel)
        if os.path.isfile(path):
            with open(path, encoding="utf-8") as f:
                return f.read()
    raise FileNotFoundError(rel)


class StripJs(unittest.TestCase):
    """strip_js rules."""

    def test_template_literal_unchanged(self):
        """A multi-line template literal keeps its `//`, its indentation and its empty line byte for byte."""
        src = "const t = `a\n    // not a comment\n\n  ${x}`;\n"
        self.assertEqual("const t = `a\n    // not a comment\n\n  ${x}`;\n", web_strip.strip_js(src))

    def test_template_with_nested_template_in_substitution(self):
        """A template inside `${}` does not end the outer template."""
        src = "const t = `a ${f(`b`)}\n  c`;\n  x();\n"
        self.assertEqual("const t = `a ${f(`b`)}\n  c`;\nx();\n", web_strip.strip_js(src))

    def test_url_in_string_kept(self):
        """`//` inside a string is code, not a comment."""
        self.assertEqual("const u = 'http://x';\n", web_strip.strip_js("  const u = 'http://x';\n"))

    def test_full_line_comment_removed(self):
        """A trimmed line starting with `//` goes."""
        self.assertEqual("a();\nb();\n", web_strip.strip_js("a();\n  // note\nb();\n"))

    def test_comment_after_code_kept(self):
        """A comment after code stays on its line."""
        self.assertEqual("a(); // why\n", web_strip.strip_js("    a(); // why\n"))

    def test_block_comment_removed(self):
        """A block comment over several lines and a one-line block comment go."""
        self.assertEqual("a();\nb();\n", web_strip.strip_js("/* one\n * two\n */\na();\n  /* x */\nb();\n"))

    def test_block_comment_with_code_after_keeps_code(self):
        """Code after the end of a block comment stays."""
        self.assertEqual("b();\n", web_strip.strip_js("/* one\n two */ b();\n"))

    def test_empty_lines_and_indentation_removed(self):
        """Empty lines and leading whitespace go; the final newline stays."""
        self.assertEqual("if (a) {\nb();\n}\n", web_strip.strip_js("if (a) {\n\n    b();\n  \n}\n"))

    def test_quote_in_string_does_not_open_template(self):
        """A backtick inside a string is not a template start."""
        self.assertEqual("const q = '`';\nx();\n", web_strip.strip_js("const q = '`';\n    x();\n"))

    def test_comment_start_in_regex_is_code(self):
        """`/*` inside a regex literal opens no block comment: the lines after it stay (the reproduced case)."""
        src = 's = s.replace(/\\/*$/, "");\n  foo();\n  bar(); /* x */\n'
        self.assertEqual('s = s.replace(/\\/*$/, "");\nfoo();\nbar(); /* x */\n', web_strip.strip_js(src))

    def test_backtick_in_regex_is_code(self):
        """A backtick inside a regex (also in a class) opens no template: the next line is stripped as code."""
        src = "const r = /[`]/g, t = x.match(/a`b/);\n    y();\n"
        self.assertEqual("const r = /[`]/g, t = x.match(/a`b/);\ny();\n", web_strip.strip_js(src))

    def test_regex_after_keyword_and_in_substitution(self):
        """A regex after `return` and inside a template substitution is skipped whole."""
        src = "function f(s) {\n  return /\\/*/.test(s) ? `${/`/.source}` : s;\n  // gone\n  g();\n}\n"
        self.assertEqual("function f(s) {\nreturn /\\/*/.test(s) ? `${/`/.source}` : s;\ng();\n}\n",
                         web_strip.strip_js(src))

    def test_division_is_not_a_regex(self):
        """`/` after an operand is a division: a `/*` later on the line still opens a comment."""
        src = "a = b / c; d = (e) / 2; /* note\n   more */\nf();\n"
        self.assertEqual("a = b / c; d = (e) / 2; /* note\nf();\n", web_strip.strip_js(src))

    def test_empty_input(self):
        """Empty text stays empty."""
        self.assertEqual("", web_strip.strip_js(""))


class StripCssHtml(unittest.TestCase):
    """strip_css and strip_html rules."""

    def test_css_comments_removed(self):
        """Every CSS comment, the indentation and the empty lines go."""
        src = "/* head\n   more */\n.a {\n  color: red; /* why */\n\n}\n"
        self.assertEqual(".a {\ncolor: red;\n}\n", web_strip.strip_css(src))

    def test_html_comments_removed(self):
        """HTML comments (also over several lines) and indentation go."""
        src = "<!-- a\n b -->\n<div>\n    <!-- c -->\n    <p>x</p>\n</div>\n"
        self.assertEqual("<div>\n<p>x</p>\n</div>\n", web_strip.strip_html(src))

    def test_html_inline_script_through_strip_js(self):
        """An inline script loses its comments and indentation, the markup around it too."""
        src = "<head>\n  <script>\n    // c\n    a();\n  </script>\n</head>\n"
        self.assertEqual("<head>\n<script>\na();\n</script>\n</head>\n", web_strip.strip_html(src))

    def test_other_files_unchanged(self):
        """A file that is not JS, CSS or HTML keeps its bytes."""
        self.assertEqual(b"<svg>  <!-- x --> </svg>", web_strip.strip_file("favicon.svg", b"<svg>  <!-- x --> </svg>"))

    def test_style_css_has_no_comment_start_in_strings(self):
        """No string of a style sheet of the page holds "/*" (the CSS rule removes every comment)."""
        for name in sorted(n for web in WEBS for n in os.listdir(web)):
            if name.endswith(".css"):
                self.assertIsNone(re.search(r"(['\"])[^'\"\n]*/\*", read(name)), name)

    def test_index_html_has_no_pre_and_empty_textarea(self):
        """Stripping indentation is safe: no <pre> and only empty <textarea> elements in the pages."""
        for rel in project_config.WEB_STRIP_PAGES:
            text = read(rel)
            self.assertNotIn("<pre", text)
            for m in re.finditer(r"<textarea[^>]*>(.*?)</textarea>", text, re.S):
                self.assertEqual("", m.group(1))


@unittest.skipUnless(os.path.exists(NODE), "node missing: %s (syntax checks skipped)" % NODE)
class StrippedPageParses(unittest.TestCase):
    """The stripped page scripts still parse (node --check)."""

    def test_every_page_script(self):
        """Every web/js/*.js after strip_js."""
        js_dirs = [os.path.join(web, "js") for web in WEBS if os.path.isdir(os.path.join(web, "js"))]
        for name in sorted(n for js_dir in js_dirs for n in os.listdir(js_dir)):
            if name.endswith(".js"):
                node_check(self, web_strip.strip_js(read("js/" + name)), name)

    def test_inline_scripts(self):
        """The script elements of every page (project_config.WEB_STRIP_PAGES, page -> count) after strip_html."""
        for rel, count in project_config.WEB_STRIP_PAGES.items():
            bodies = INLINE_SCRIPT.findall(web_strip.strip_html(read(rel)))
            self.assertEqual(count, len(bodies))
            for i, body in enumerate(bodies):
                node_check(self, body, "%s script %d" % (rel, i))


if __name__ == "__main__":
    unittest.main()
