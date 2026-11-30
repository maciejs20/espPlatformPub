# Selection of the web page files that embed_web.py builds into the firmware, importable by the checks
# (check_targets.py calls it on a sample tree, so the rule is tested, not only searched for in the script text).
# Every file below web/ whose extension is a served type goes in, except hidden directories and the TF-Bus sniffer
# page web/sniff/, which only the sniff test env embeds (-D<SNIFF_MACRO>=1, docs/diag-tfbus-sniff.md), and the
# page scripts of FEATURE_FILES, which only an image with their board feature embeds (the MQTT and Modbus pages, the
# screen preview; the embedded index.html then leaves them out of its script list, script_list()).  page_set() gives
# the hash of the page set and the texts to embed, with ?v=<hash> in the references of the HTML pages
# (versioned_refs()).
"""Web page file selection of embed_web.py."""

import hashlib
import os
import posixpath
import re

import project_paths  # noqa: F401 (puts the product's scripts/build on sys.path)
import project_config

# Served types of the page files by extension (embed_web.py packs these; check_targets.py scans the text ones).
WEB_TYPES = {
    ".html": "text/html; charset=utf-8",
    ".js": "application/javascript; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".svg": "image/svg+xml",
    ".ico": "image/x-icon",
    ".json": "application/json",
}
# The text types of WEB_TYPES (all but the binary icon), scanned for the operator's environment (R10-13).
WEB_TEXT_EXT = tuple(ext for ext in WEB_TYPES if ext != ".ico")

# Build flag of the sniff test env (features.py entry "tfbus_sniff").
SNIFF_FLAG = re.compile(r"-D%s=1\b" % project_config.SNIFF_MACRO)
# Directory of the sniffer page, relative to web/.
SNIFF_DIR = project_config.SNIFF_WEB_DIR
# Page scripts embedded only with a board feature (product data).
FEATURE_FILES = project_config.WEB_FEATURE_FILES
# The script list of index.html: `const SCRIPTS = [ 'a', 'b', ... ];`.
_SCRIPTS_RE = re.compile(r"(const SCRIPTS = \[)(.*?)(\];)", re.S)
# Reference of a <link> or <script> tag, without a query or fragment (one with them is left as it is).
_TAG_REF_RE = re.compile(r"""(<(?:link|script)\b[^>]*?\b(?:href|src)=)(["'])([^"'?#]+)\2""", re.I)
# Template literal that builds a page file address (`/js/${name}.js`), with an optional retry suffix after it
# (+ (attempt ? `?try=...`), whose "?" must become "&" once the address has a query).
_BUILT_REF_RE = re.compile(r"`(/[^`\s?#]*)`(\s*\+\s*\([^()`]*\?\s*`\?)?")
_BUILT_PART_RE = re.compile(r"\$\{[^}]*\}")
# Types whose references carry the version: the page's own style sheets and scripts.
_VERSIONED_TYPES = (".css", ".js")
# Length of the page set hash in hex digits: the ETag and the v value.
_HASH_DIGITS = 12


def sniff_on(build_flags):
    """True when the build flags (a list of option lines or one text) switch the sniffer on."""
    text = build_flags if isinstance(build_flags, str) else " ".join(build_flags)
    return SNIFF_FLAG.search(text) is not None


# Documentation types never served or embedded, whatever `types` a caller passes (web/design.md lives beside the
# shared page files, 0.10.1).
DOC_TYPES = (".md",)


def page_files(web_dir, types, build_flags, flags=None):
    """Sorted paths relative to `web_dir` (with "/") of the files to embed: extension in `types`, no hidden directory,
    web/sniff/ only when `build_flags` switch the sniffer on, a file of FEATURE_FILES only when `flags` (dict feature
    -> bool of the board, None = every feature on) has its feature.  Documentation (DOC_TYPES) is never listed."""
    sniff = sniff_on(build_flags)
    sniff_dir = os.path.join(web_dir, SNIFF_DIR)
    files = []
    for dirpath, dirnames, filenames in os.walk(web_dir):
        dirnames[:] = [d for d in dirnames if not d.startswith(".")
                       and (sniff or os.path.join(dirpath, d) != sniff_dir)]
        for filename in filenames:
            ext = os.path.splitext(filename)[1].lower()
            if ext not in types or ext in DOC_TYPES:
                continue
            rel = os.path.relpath(os.path.join(dirpath, filename), web_dir).replace(os.sep, "/")
            if flags is not None and rel in FEATURE_FILES and not flags.get(FEATURE_FILES[rel], False):
                continue
            files.append(rel)
    return sorted(files)


def merged_sources(files_of_dir):
    """Dict path relative to its directory -> full path, sorted by path, of `files_of_dir` (dict directory -> its
    page_files() list). Raises ValueError when a path is in two directories: one file must not hide another."""
    sources = {}
    for web_dir, files in files_of_dir.items():
        for rel in files:
            if rel in sources:
                raise ValueError("%s is in both %s and %s" % (rel, os.path.dirname(sources[rel]), web_dir))
            sources[rel] = os.path.join(web_dir, rel.replace("/", os.sep))
    return dict(sorted(sources.items()))


def script_list(text, files):
    """`text` of index.html with the names of SCRIPTS whose js/<name>.js is not in `files` removed (the page loads
    only embedded scripts); unchanged when it has no such list."""
    def keep(m):
        """The SCRIPTS literal of match `m` without the absent names."""
        names = re.findall(r"'([\w-]+)'", m.group(2))
        kept = [n for n in names if "js/%s.js" % n in files]
        return m.group(1) + "\n        " + ", ".join("'%s'" % n for n in kept) + "\n      " + m.group(3)
    return _SCRIPTS_RE.sub(keep, text, count=1)


def _is_versioned(name):
    """True when a reference to embedded file `name` carries the version."""
    return name.lower().endswith(_VERSIONED_TYPES)


def _tag_ref_file(ref, page):
    """Embedded path a tag reference `ref` of HTML file `page` points at; None for an address of another host."""
    if ref.startswith("//") or ":" in ref:
        return None
    base = "/" if ref.startswith("/") else "/" + posixpath.dirname(page)
    return posixpath.normpath(posixpath.join(base, ref)).lstrip("/")


def _built_ref_known(literal, files):
    """True when template literal text `literal` can build the address of a versioned file of `files`."""
    pattern = "[^/]+".join(re.escape(part) for part in _BUILT_PART_RE.split(literal))
    return any(_is_versioned(f) and re.fullmatch(pattern, "/" + f) for f in files)


def versioned_refs(text, page, files, assets_hash):
    """`text` of HTML file `page` with ?v=`assets_hash` added to the references to the style sheets and scripts of
    `files`: in <link> and <script> tags and in template literals that build the address.  Other references stay; a
    reference that already has a query stays, so a second pass changes nothing."""
    query = "?v=" + assets_hash

    def tag(m):
        """The tag reference of match `m`, versioned when it names a style sheet or script of the page set."""
        name = _tag_ref_file(m.group(3), page)
        if name not in files or not _is_versioned(name):
            return m.group(0)
        return "%s%s%s%s%s" % (m.group(1), m.group(2), m.group(3), query, m.group(2))

    def built(m):
        """The template literal of match `m`, versioned when it builds such an address; its retry suffix follows."""
        if not _built_ref_known(m.group(1), files):
            return m.group(0)
        suffix = m.group(2)[:-1] + "&" if m.group(2) else ""
        return "`%s%s`%s" % (m.group(1), query, suffix)

    return _BUILT_REF_RE.sub(built, _TAG_REF_RE.sub(tag, text))


def page_set(raws):
    """(hash, dict path -> bytes to embed) of the page set `raws` (dict path -> file bytes, in hash order).  The hash
    covers the sources (names, and index.html after script_list()), never the versioned references, so it cannot depend
    on itself and an unchanged page set builds the same output."""
    files = list(raws)
    sources = {name: script_list(raw.decode("utf-8"), files).encode("utf-8") if name == "index.html" else raw
               for name, raw in raws.items()}
    digest = hashlib.sha1()
    for name, raw in sources.items():
        digest.update(name.encode() + b"\0" + raw)
    assets_hash = digest.hexdigest()[:_HASH_DIGITS]
    embedded = {name: versioned_refs(raw.decode("utf-8"), name, files, assets_hash).encode("utf-8")
                if name.lower().endswith(".html") else raw
                for name, raw in sources.items()}
    return assets_hash, embedded
