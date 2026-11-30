# Unit tests of the page directory list (Z-927) and the versioned references of platform/scripts/build/web_files.py
# (stdlib unittest).
# Run from the project root: python3 platform/scripts/build/test_web_files.py
"""Tests of the web page directory list and of the versioned references."""

import hashlib
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import project_paths  # noqa: E402
import project_config  # noqa: E402
import web_files  # noqa: E402

ROOT = project_paths.PROJECT_DIR
TYPES = {".html": "", ".js": ""}


def write_files(root, files):
    """Creates the empty `files` (paths relative to `root`)."""
    for rel in files:
        path = os.path.join(root, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8"):
            pass


class MergedSources(unittest.TestCase):
    """web_files.merged_sources on sample lists and trees."""

    def test_one_directory(self):
        """One directory: every file, under its own path."""
        got = web_files.merged_sources({"d": ["index.html", "js/a.js"]})
        self.assertEqual(got, {"index.html": os.path.join("d", "index.html"), "js/a.js": os.path.join("d", "js", "a.js")})

    def test_two_directories_sorted(self):
        """Two directories give one list sorted by path, the order of the page hash."""
        got = web_files.merged_sources({"p": ["js/z.js"], "d": ["index.html", "js/a.js"]})
        self.assertEqual(list(got), ["index.html", "js/a.js", "js/z.js"])
        self.assertEqual(got["js/z.js"], os.path.join("p", "js", "z.js"))

    def test_same_path_twice_is_refused(self):
        """A path in two directories is an error naming both."""
        with self.assertRaises(ValueError) as caught:
            web_files.merged_sources({"p": ["js/util.js"], "d": ["js/util.js"]})
        self.assertEqual(str(caught.exception), "js/util.js is in both %s and d" % os.path.join("p", "js"))

    def test_empty(self):
        """No directories, or an empty one: nothing."""
        self.assertEqual(web_files.merged_sources({}), {})
        self.assertEqual(web_files.merged_sources({"d": []}), {})

    def test_markdown_never_listed(self):
        """A .md file (web/design.md) is skipped even when a caller lists the type."""
        with tempfile.TemporaryDirectory() as tmp:
            write_files(tmp, ["index.html", "design.md", "js/a.js", "js/NOTES.MD"])
            self.assertEqual(web_files.page_files(tmp, dict(TYPES, **{".md": ""}), ""), ["index.html", "js/a.js"])

    def test_tree_page_dir_has_design_md_not_listed(self):
        """The shared web/ holds design.md and page_files() leaves it out."""
        web = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "web")
        self.assertTrue(os.path.isfile(os.path.join(web, "design.md")))
        self.assertNotIn("design.md", web_files.page_files(web, {".md": "", ".css": ""}, ""))

    def test_sniff_gate_in_each_directory(self):
        """The sniffer page of every directory stays out without the switch and is in with it."""
        with tempfile.TemporaryDirectory() as tmp:
            first, second = os.path.join(tmp, "a"), os.path.join(tmp, "b")
            write_files(first, ["index.html", "%s/a.html" % project_config.SNIFF_WEB_DIR])
            write_files(second, ["js/b.js", "%s/b.html" % project_config.SNIFF_WEB_DIR])
            off = {d: web_files.page_files(d, TYPES, "") for d in (first, second)}
            self.assertEqual(list(web_files.merged_sources(off)), ["index.html", "js/b.js"])
            flag = "-D%s=1" % project_config.SNIFF_MACRO
            on = {d: web_files.page_files(d, TYPES, flag) for d in (first, second)}
            self.assertEqual(list(web_files.merged_sources(on)), ["index.html", "js/b.js",
                                                                  "%s/a.html" % project_config.SNIFF_WEB_DIR,
                                                                  "%s/b.html" % project_config.SNIFF_WEB_DIR])


class ProductData(unittest.TestCase):
    """The product's directory list."""

    def test_directories_exist(self):
        """Every listed directory exists and one of them holds index.html."""
        dirs = [os.path.join(ROOT, d) for d in project_config.WEB_DIRS]
        self.assertTrue(dirs)
        self.assertTrue(all(os.path.isdir(d) for d in dirs))
        self.assertTrue(any(os.path.isfile(os.path.join(d, "index.html")) for d in dirs))

    def test_panel_sources_merge(self):
        """The real list merges without a clash."""
        dirs = [os.path.join(ROOT, d) for d in project_config.WEB_DIRS]
        got = web_files.merged_sources({d: web_files.page_files(d, TYPES, "") for d in dirs})
        self.assertIn("js/util.js", got)


class VersionedRefs(unittest.TestCase):
    """web_files.versioned_refs on page texts in the forms the pages of both products use."""

    FILES = ["index.html", "style.css", "platform.css", "favicon.svg", "js/a.js", "js/util.js", "sniff/index.html"]

    def versioned(self, text, page="index.html"):
        """`text` of `page` with the sample hash H written in."""
        return web_files.versioned_refs(text, page, self.FILES, "H")

    def test_style_sheet_with_other_attributes(self):
        """A <link> with an absolute address, its attributes kept."""
        self.assertEqual(self.versioned('<link rel="stylesheet" href="/style.css" onerror="retryStyle(this)">'),
                         '<link rel="stylesheet" href="/style.css?v=H" onerror="retryStyle(this)">')

    def test_preload_link(self):
        """A preload link is a <link> too."""
        self.assertEqual(self.versioned('<link rel="preload" as="script" href="/js/a.js">'),
                         '<link rel="preload" as="script" href="/js/a.js?v=H">')

    def test_relative_script(self):
        """A <script> with an address relative to the page; single quotes kept."""
        self.assertEqual(self.versioned('<script src="js/util.js"></script>'),
                         '<script src="js/util.js?v=H"></script>')
        self.assertEqual(self.versioned("<script src='js/a.js'></script>"), "<script src='js/a.js?v=H'></script>")

    def test_relative_from_sub_page(self):
        """A relative address resolves from the directory of the page."""
        self.assertEqual(self.versioned('<link href="../style.css">', "sniff/index.html"),
                         '<link href="../style.css?v=H">')
        self.assertEqual(self.versioned('<link href="style.css">', "sniff/index.html"), '<link href="style.css">')

    def test_other_references_stay(self):
        """An icon, a file outside the page set, another host, a query, a link in the text: unchanged."""
        for text in ('<link rel="icon" href="/favicon.svg">', '<link href="/absent.css">',
                     '<script src="//cdn.example/js/a.js"></script>', '<script src="http://x/js/a.js"></script>',
                     '<link href="/style.css?x=1">', '<a href="/style.css">', '<script>inline()</script>'):
            self.assertEqual(self.versioned(text), text)

    def test_built_address_with_retry(self):
        """The script loader of a page: the version in the literal, the retry parameter joined by "&"."""
        self.assertEqual(self.versioned("el.src = `/js/${SCRIPTS[i]}.js` + (attempt ? `?try=${attempt}` : '');"),
                         "el.src = `/js/${SCRIPTS[i]}.js?v=H` + (attempt ? `&try=${attempt}` : '');")

    def test_built_address_without_retry(self):
        """A built address alone."""
        self.assertEqual(self.versioned("el.src = `/js/${name}.js`;"), "el.src = `/js/${name}.js?v=H`;")

    def test_other_literals_stay(self):
        """A literal that can build no style sheet or script of the page set: unchanged."""
        for text in ("x = `/api/${name}`;", "x = `/other/${name}.js`;", "x = `/${name}/${n}/a.js`;",
                     "x = `/js/${name}.js?a=1`;", "x = `Plik ${name}.js`;"):
            self.assertEqual(self.versioned(text), text)

    def test_second_pass_changes_nothing(self):
        """Every reference has a query after the first pass."""
        text = ('<link href="/style.css"><script src="js/a.js"></script>\n'
                "x = `/js/${n}.js` + (t ? `?try=${t}` : '');")
        once = self.versioned(text)
        self.assertNotEqual(once, text)
        self.assertEqual(self.versioned(once), once)


class PageSet(unittest.TestCase):
    """web_files.page_set: the hash of the sources and the texts to embed."""

    RAWS = {"index.html": b'<link href="/style.css">\n', "js/a.js": b"const a = '<link href=\"/style.css\">';\n",
            "style.css": b"a { color: red; }\n"}

    def test_hash_equals_hash_of_sources(self):
        """Names and unchanged source bytes in order: the value the ETag had before the references carried it."""
        digest = hashlib.sha1()
        for name, raw in self.RAWS.items():
            digest.update(name.encode() + b"\0" + raw)
        self.assertEqual(web_files.page_set(self.RAWS)[0], digest.hexdigest()[:12])

    def test_html_carries_hash_other_files_stay(self):
        """Only the HTML page is rewritten, with the hash the page set reports."""
        assets_hash, embedded = web_files.page_set(self.RAWS)
        self.assertEqual(embedded["index.html"], b'<link href="/style.css?v=%s">\n' % assets_hash.encode())
        self.assertEqual(embedded["js/a.js"], self.RAWS["js/a.js"])
        self.assertEqual(embedded["style.css"], self.RAWS["style.css"])

    def test_same_sources_same_output(self):
        """A second build of the same sources gives the same bytes, so write-on-change writes nothing."""
        self.assertEqual(web_files.page_set(dict(self.RAWS)), web_files.page_set(dict(self.RAWS)))

    def test_changed_file_changes_hash_and_references(self):
        """A change in any file gives a new hash, also in the references of the page."""
        changed = dict(self.RAWS)
        changed["style.css"] = b"a { color: blue; }\n"
        old_hash, _ = web_files.page_set(self.RAWS)
        new_hash, embedded = web_files.page_set(changed)
        self.assertNotEqual(new_hash, old_hash)
        self.assertEqual(embedded["index.html"], b'<link href="/style.css?v=%s">\n' % new_hash.encode())

    def test_script_list_before_hash(self):
        """An absent script leaves the list of index.html before the hash, as before."""
        raw = b"const SCRIPTS = [ 'a', 'gone' ];\n"
        kept = b"const SCRIPTS = [\n        'a'\n      ];\n"
        raws = {"index.html": raw, "js/a.js": b""}
        digest = hashlib.sha1()
        digest.update(b"index.html\0" + kept)
        digest.update(b"js/a.js\0")
        assets_hash, embedded = web_files.page_set(raws)
        self.assertEqual(assets_hash, digest.hexdigest()[:12])
        self.assertEqual(embedded["index.html"], kept)


if __name__ == "__main__":
    unittest.main()
