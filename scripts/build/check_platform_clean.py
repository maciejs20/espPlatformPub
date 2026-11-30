#!/usr/bin/env python3
# Keeps the shared tree free of any product: the tree checked from its own root, whichever project holds it.
#   - An #include in lib/, src/ or test/native/ must resolve inside the tree or be a product header of
#     docs/contract.md (PRODUCT_HEADERS); no "../" include.
#   - No forbidden name in any text file of the tree (op. 2026-11-03): the trademark of the bus vendor, the names of
#     the consuming products, and the operator's environment (his domains and user name).  The names are no part of
#     the tree: they come from a names file kept outside every repository, named by --names <file> or the environment
#     variable ESP_PLATFORM_NAMES, else esp-release-names.txt beside the repository directory (format at
#     read_names()); without any of them the name rule is skipped and reported as not checked.  The agent tooling
#     (FORBIDDEN_CASED, no AI traces) is checked with the names.  Technical and
#     industry names (TF-Bus, CLU, SmartPanel, 1-Wire, OM, Modbus, Lua, LVGL, telnet, TFTP, ...) are allowed
#     everywhere.  What the tree had when the check came in is listed per file with its count in
#     scripts/build/platform_clean_baseline.txt: a count may fall, never rise, and a fallen count must be written down
#     there, so the list only shrinks.  The fixture, this check's own files and a worktree's .git file are not
#     scanned.
#   - board::kFeatures.<field> in the code of src/ and lib/ only names the seven fields of the PlatformFeatures concept,
#     and the concept holds exactly those seven.
#   - No IPv4 address other than the fixed ones of ALLOWED_IPS and the documentation ranges of RFC 5737 (DOC_NETS),
#     outside test/native/ (whose vectors are made-up private and boundary addresses).
# Python standard library only.
#
#   python3 scripts/build/check_platform_clean.py [--names <file>]           checks the tree this script is in
#   python3 scripts/build/check_platform_clean.py [--names <file>] --counts  prints the per-file counts (a new baseline)
#
# Does not check: comments for meaning, names outside the names file and FORBIDDEN_CASED, the operator's Wi-Fi names
# and passwords (not known to the tree; never write them here); the name rule without a names file.
# Exit code: 0 clean, 1 errors, 2 usage or a names file that is named but missing.

import os
import re
import sys

# The headers a product supplies under these names (docs/contract.md, "Product headers").
PRODUCT_HEADERS = frozenset([
    "app/app_config.h", "app/platform_lists.h", "bsp/board.h", "bsp/bsp.h", "core/board_status.h",
    "core/config_store.h", "core/product_switch_product.h", "net/product_net.h", "net/product_state.h",
    "net/product_status.h", "notify/notify_https_product.h", "notify/notify_product.h", "web/memory_product.h",
    "web/ota_product.h", "web/routes_product.h", "web/ws_product.h",
    "settings_model.h", "board_check.h", "board_types.h", "crash_parts.h",
    "gen/build_info_gen.h", "gen/web_assets_gen.h",
])
# The switches of the shared code (board_base.h, PlatformFeatures).
PLATFORM_FEATURES = ("wifi", "ethernet", "eth_spi", "usb_console", "psram", "rtc", "mqtt_tls")
# Environment variable naming the names file (outside every repository; read_names() gives the format).
NAMES_ENV = "ESP_PLATFORM_NAMES"
# Names file used when neither --names nor NAMES_ENV is given (op. 2026-11-05: the operator never points the scripts
# at it): this file name beside the repository directory (default_names_path()).
DEFAULT_NAMES_FILE = "esp-release-names.txt"
# Forbidden as written, with the names: the agent tooling (no AI traces, op. 2026-10-23).
FORBIDDEN_CASED = re.compile(r"CLAUDE\.md|\.claude/|anthropic")
# Fixed addresses that are no deployment fact: any, broadcast, loopback, the default AP address.
ALLOWED_IPS = frozenset(["0.0.0.0", "255.255.255.255", "127.0.0.1", "192.168.4.1"])
# Documentation networks (RFC 5737): example addresses, never a deployment fact.
DOC_NETS = ("192.0.2.", "198.51.100.", "203.0.113.")
_IP = re.compile(r"(?<![\d.])(\d{1,3}\.\d{1,3}\.\d{1,3}\.\d{1,3})(?![\d.])")
_INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.M)
_FEATURE = re.compile(r"\bkFeatures\.(\w+)")
_CONCEPT = re.compile(r"concept PlatformFeatures\s*=\s*requires[^{]*\{(.*?)\n\};", re.S)
_CONCEPT_FIELD = re.compile(r"\{\s*f\.(\w+)\s*\}")
_TEXT_EXT = (".h", ".hpp", ".cpp", ".c", ".inc", ".py", ".sh", ".js", ".html", ".css", ".json", ".ini", ".md", ".csv",
             ".txt", ".diff", ".map", ".nm", "")
_SOURCE_EXT = (".h", ".hpp", ".cpp", ".c", ".inc")
# Not part of the tree or not product-free by purpose; also build/ at the root (output), not scripts/build/.
_SKIP_DIRS = (".git", ".pio", "__pycache__", "include", "fixture", "bin")
# The public copy tools name the agent paths they leave out and the public author by purpose (0.16.0).
_SELF_FILES = frozenset(["scripts/build/check_platform_clean.py", "scripts/build/test_check_platform_clean.py",
                         "scripts/build/platform_clean_baseline.txt", "CLAUDE.md", "README.md", "docs/contract.md",
                         "public-exclude.txt", "docs/public-release.md", "scripts/release/make_public.py",
                         "scripts/release/test_make_public.py"])
_BASELINE = os.path.join("scripts", "build", "platform_clean_baseline.txt")


def tree_files(root):
    """Sorted paths relative to `root` (with "/") of the text files of the tree, without the rule-set submodule."""
    found = []
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [d for d in dirnames if d not in _SKIP_DIRS
                       and not os.path.join(dirpath, d).endswith(os.path.join("docs", "coding-rules"))
                       and not (dirpath == root and d == "build")]
        for name in filenames:
            # A worktree's .git is a file naming the main repository's path, no part of the tree.
            if os.path.splitext(name)[1] in _TEXT_EXT and name != ".git":
                found.append(os.path.relpath(os.path.join(dirpath, name), root).replace(os.sep, "/"))
    return sorted(found)


def read_text(root, rel):
    """Text of file `rel`; empty for a binary file."""
    try:
        with open(os.path.join(root, rel), encoding="utf-8") as f:
            return f.read()
    except UnicodeDecodeError:
        return ""


def code_part(text):
    """`text` without // and /* */ comments, line numbers kept."""
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def include_errors(root, files):
    """Errors of the #include rule over the source files of lib/, src/ and test/native/."""
    known = set()
    for rel in files:
        known.add(os.path.basename(rel))
        if rel.startswith("src/"):
            known.add(rel[len("src/"):])
    errors = []
    for rel in files:
        if not rel.startswith(("lib/", "src/", "test/native/")) or os.path.splitext(rel)[1] not in _SOURCE_EXT:
            continue
        for inc in _INCLUDE.findall(read_text(root, rel)):
            if inc.startswith("../") or "/../" in inc:
                errors.append("%s: include climbs out: %s" % (rel, inc))
            elif inc not in PRODUCT_HEADERS and inc not in known and not (
                    rel.startswith("test/native/") and os.path.isfile(os.path.join(root, "fixture", "src", inc))):
                errors.append("%s: upward include: %s" % (rel, inc))
    return errors


def read_names(text):
    """Compiled pattern of the names file `text`: one name per line; a blank line or one whose first non-blank
    character is "#" is skipped; a name is matched anywhere in a line in any case, a name written "=Name" only as
    written and from a word start, ending at a word end unless it ends with "_" (a macro prefix such as "=PREFIX_").
    None when the file names nothing."""
    parts = []
    for line in text.split("\n"):
        name = line.strip()
        if not name or name.startswith("#"):
            continue
        if name.startswith("=") and len(name) > 1:
            word = name[1:]
            parts.append(r"(?-i:\b%s%s)" % (re.escape(word), "" if word.endswith("_") else r"\b"))
        else:
            parts.append(re.escape(name))
    return re.compile("|".join(parts), re.I) if parts else None


def repo_dir(root):
    """The repository directory holding the tree at `root`: the product root when the tree is its `platform/`
    submodule (the parent holds platformio.ini), else `root` itself."""
    parent = os.path.dirname(os.path.abspath(root))
    submodule = os.path.basename(os.path.abspath(root)) == "platform"
    if submodule and os.path.isfile(os.path.join(parent, "platformio.ini")):
        return parent
    return os.path.abspath(root)


def default_names_path(root):
    """DEFAULT_NAMES_FILE beside the repository directory of the tree at `root` when it exists, else ""."""
    path = os.path.join(os.path.dirname(repo_dir(root)), DEFAULT_NAMES_FILE)
    return path if os.path.isfile(path) else ""


def names_path_for(root, given=None):
    """The names file: `given` (--names) when not None, else NAMES_ENV, else default_names_path(root); "" = none."""
    if given is not None:
        return given
    return os.environ.get(NAMES_ENV, "") or default_names_path(root)


def load_names(path):
    """(pattern, error) of the names file `path`: (None, None) when `path` is empty (rule not checked), (None, text)
    when the file is missing."""
    if not path:
        return None, None
    path = os.path.expanduser(path)
    if not os.path.isfile(path):
        return None, "names file %s missing (%s or --names)" % (path, NAMES_ENV)
    with open(path, encoding="utf-8") as f:
        return read_names(f.read()), None


def name_count(text, names):
    """Number of lines of `text` with a name of the pattern `names` (None = no names) or of FORBIDDEN_CASED."""
    return sum(1 for line in text.split("\n")
               if (names is not None and names.search(line)) or FORBIDDEN_CASED.search(line))


def counts(root, files, names):
    """Dict file -> number of lines with a product name, without the files that have none and the check's own."""
    result = {}
    for rel in files:
        if rel in _SELF_FILES:
            continue
        n = name_count(read_text(root, rel), names)
        if n:
            result[rel] = n
    return result


def read_baseline(root):
    """Dict file -> allowed count from the baseline file ("<count> <file>" lines); empty when absent."""
    path = os.path.join(root, _BASELINE)
    if not os.path.isfile(path):
        return {}
    baseline = {}
    with open(path, encoding="utf-8") as f:
        for line in f:
            if line.strip() and not line.startswith("#"):
                count, rel = line.split(None, 1)
                baseline[rel.strip()] = int(count)
    return baseline


def name_errors(root, files, names):
    """Errors of the product name rule against the baseline, both ways (`names`: pattern of read_names())."""
    now = counts(root, files, names)
    baseline = read_baseline(root)
    errors = []
    for rel in sorted(set(now) | set(baseline)):
        have, allowed = now.get(rel, 0), baseline.get(rel, 0)
        if have > allowed:
            errors.append("%s: %d line(s) with a product name, %d allowed" % (rel, have, allowed))
        elif have < allowed:
            errors.append("%s: %d line(s) with a product name, baseline still says %d: lower it" % (rel, have, allowed))
    return errors


def feature_errors(root, files):
    """Errors of the board field rule: fields of the code and the fields of the concept."""
    errors = []
    allowed = set(PLATFORM_FEATURES)
    for rel in files:
        if not rel.startswith(("lib/", "src/")) or os.path.splitext(rel)[1] not in _SOURCE_EXT:
            continue
        for field in sorted(set(_FEATURE.findall(code_part(read_text(root, rel))))):
            if field not in allowed:
                errors.append("%s: board field %s is not one of the seven of PlatformFeatures" % (rel, field))
    base = "lib/core/board_base/src/board_base.h"
    m = _CONCEPT.search(read_text(root, base)) if base in files else None
    if m is None:
        errors.append("%s: no PlatformFeatures concept" % base)
    elif tuple(_CONCEPT_FIELD.findall(m.group(1))) != PLATFORM_FEATURES:
        errors.append("%s: PlatformFeatures holds %s, expected %s"
                      % (base, _CONCEPT_FIELD.findall(m.group(1)), list(PLATFORM_FEATURES)))
    return errors


def ip_errors(root, files):
    """Errors of the address rule."""
    errors = []
    for rel in files:
        if rel in _SELF_FILES or rel.startswith(("sdk/", "test/native/")):
            continue
        for number, line in enumerate(read_text(root, rel).split("\n"), 1):
            for ip in _IP.findall(line):
                if (ip not in ALLOWED_IPS and not ip.startswith(DOC_NETS)
                        and all(int(part) < 256 for part in ip.split("."))):
                    errors.append("%s:%d: address %s" % (rel, number, ip))
    return errors


def check(root, names_path=None):
    """Every error of the tree at `root`; the name rule only with a names file (`names_path`, else the file of the
    environment variable NAMES_ENV, else DEFAULT_NAMES_FILE beside the repository; none = not checked)."""
    files = tree_files(root)
    path = names_path_for(root, names_path)
    names, error = load_names(path)
    errors = [error] if error else []
    if path and not error:
        errors += name_errors(root, files, names)
    return include_errors(root, files) + errors + feature_errors(root, files) + ip_errors(root, files)


def main(argv):
    """Command line (see the file header); returns the exit code."""
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    path = None
    if argv[:1] == ["--names"] and len(argv) >= 2:
        path, argv = argv[1], argv[2:]
    path = names_path_for(root, path)
    if argv not in ([], ["--counts"]):
        sys.stderr.write("usage: check_platform_clean.py [--names <file>] [--counts]\n")
        return 2
    names, error = load_names(path)
    if error:
        sys.stderr.write("check_platform_clean: %s\n" % error)
        return 2
    if argv == ["--counts"]:
        for rel, n in sorted(counts(root, tree_files(root), names).items()):
            print("%d %s" % (n, rel))
        return 0
    errors = check(root, path)
    for error in errors:
        print("check_platform_clean: %s" % error)
    if errors:
        print("check_platform_clean: %d error(s)" % len(errors))
        return 1
    if not path:
        print("check_platform_clean: names not checked (no names file: %s, --names or ../%s)"
              % (NAMES_ENV, DEFAULT_NAMES_FILE))
    print("check_platform_clean: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
