#!/usr/bin/env python3
# Release scanner: no image may hold data of the operator's environment (op. 2026-11-02).  Scans firmware.bin,
# assets.bin (when present) of release sets (bin/<variant>/<env>/<version>/, bin_layout.py), and firmware.elf only with
# --elf (op. 2026-11-05: the ELF is not part of a public release, it stays local for core dump decoding), for
#   - the generic patterns of env_literals.py (secrets include, private address, home host), in the printable strings
#     (at least 4 characters) of every file;
#   - every value of a local deny-list kept outside every repository: the file named by --denylist <file> or the
#     environment variable ESP_RELEASE_DENYLIST, else esp-release-denylist.txt beside the product's repository
#     directory (op. 2026-11-05: the operator never points to it) (one value per line, a line whose first non-blank
#     character is "#" is a comment, a "#" elsewhere is part of the value; matched case-insensitively);
#   - the string values of the #defines of the product's gitignored src/app/secrets.h when that file exists;
#   - the host name of the build machine and the user name, matched only as whole tokens;
#   - the same in the content of every gzip member found in a file (magic 1f 8b 08, e.g. the embedded web page, since
#     0.10.6, R10-13); a member that does not decompress is skipped; a finding names the member offset.
#   - with --tree <dir> (since 0.34.0): every regular file below <dir> (text and binary, symlinks not followed) by the
#     same rules, as one set, e.g. the unpacked application tree of a container image;
#   - with --public (since 0.34.0, a public release ships without startupPortal registration): in the direct printable
#     strings of firmware.bin and of every --tree file also the registration markers PUBLIC_MARKERS and (since 0.51.0)
#     the zteBridge notifier format markers ZTE_MARKERS, and in the direct
#     printable strings of firmware.bin the internal IDs of env_literals.internal_ids() (Z-nn, L-nn, ...; gzip members
#     are page sources whose comments may cite them, so they are left out).
# Every finding prints masked (first 2 characters + "***"); a deny-list value is never printed in full.
# Allowed literals (since 0.9.24, op. 2026-11-05): the product may commit `release_scan_allow.txt` in its root with
# literals the image must keep although they contain a listed value (e.g. a stored name of an older firmware read once
# for a migration); one literal per line, a line whose first character is "#" is a comment.  A string that ends with
# such a literal (strings in an image end with NUL, the start may run into the bytes before) has no listed-value
# finding inside that literal; the patterns and the build machine tokens are still checked.
# Allowed words (since 0.53.0): --allow-word <word> (repeatable) drops the deny-list values equal to the word
# (case-insensitive), the same option and meaning as make_public.py: a value the product names publicly, e.g. a protocol
# name in its page text.  The build machine tokens and the patterns stay checked.
# Pattern exceptions (since 0.57.0): the optional RELEASE_PATTERN_ALLOWED of the product's project_config.py, a dict
# "<kind>:<value>" -> why, exempts the pattern findings of that kind and exact value (kind one of PATTERN_EXEMPT_KINDS:
# "private address", "home host", "secrets include"), e.g. a broker address a private build compiles in.  An entry
# without a why text or with another kind is a usage error (exit 2); an entry that exempts no finding in any file of
# the run is a finding ("stale exception").  Absolute paths, NAS metadata, deny-list values, the build machine tokens
# and the --public checks are never exempted, and with --public the table is not used at all.
#
# Usage:
#   python3 platform/scripts/build/scan_release.py [<options>] <version dir> [<version dir> ...]
#   python3 platform/scripts/build/scan_release.py [<options>] --all <bin dir>   the `current` set of every env below
#                                                                               <bin dir>
#   python3 platform/scripts/build/scan_release.py [<options>] --tree <dir>      every regular file below <dir>
#   options, in any order: --denylist <file> names the deny-list file (overrides ESP_RELEASE_DENYLIST); --elf also
#   scans firmware.elf of every set; --public adds the public release checks (above); --allow-word <word>
#   (repeatable) drops the deny-list values equal to <word> (above)
#   python3 platform/scripts/build/scan_release.py --parse <log>     re-summarises an earlier log
# Log: /tmp/<product dir name>-scan-release.log (every finding; the console shows the same lines and the totals).
# Exit codes: 0 no finding, 1 findings, 2 usage error, missing directory, missing deny-list or a malformed pattern
# exception.
# Does not check: UTF-16 strings, compressed content other than gzip, encrypted content, values that are neither
# patterns nor listed.

import getpass
import glob
import os
import re
import socket
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import env_literals  # noqa: E402

# Files of a public release set that are scanned (copy_bins.py writes them); assets.bin is optional per set.
SCANNED_FILES = ("firmware.bin", "assets.bin")
# Local-only file of a set, scanned only with --elf (op. 2026-11-05).
ELF_FILE = "firmware.elf"
# Environment variable naming the deny-list file, kept outside every repository; --denylist overrides it.
DENYLIST_ENV = "ESP_RELEASE_DENYLIST"
# Deny-list used without either (op. 2026-11-05: the operator never points to it): this file name beside the product's
# repository directory; no absolute path, so the tree names no machine (default_denylist()).
DEFAULT_DENYLIST_FILE = "esp-release-denylist.txt"
# Optional committed file of the product with its allowed literals (see the header).
ALLOW_FILE = "release_scan_allow.txt"
# Name of the product's optional pattern exception table in project_config.py (see the header).
PATTERN_ALLOWED = "RELEASE_PATTERN_ALLOWED"
# Finding kinds of env_literals.findings() a product may exempt in that table.
PATTERN_EXEMPT_KINDS = ("private address", "home host", "secrets include")
# Registration markers a public image must not hold (startup-portal switch off, docs/contract.md section 21): the
# registration path (kRegisterPath, lib/net/net_portal_reg/src/portal_reg.h) and the DNS-SD service of the portal
# (kMdnsService, lib/net/net_portal_reg/src/portal_mdns.h; the Node agent uses the same two).
PUBLIC_MARKERS = ("/api/register", "_startup-portal")
# zteBridge notifier format markers a public image must not hold (op. 2026-11-26, docs/contract.md section 31): the
# topic levels of the order and its answer (kZteSpec, lib/notify/notify_transport/src/notify_zte.cpp).
ZTE_MARKERS = ("/sms/send", "/sms/sent")
# Marker sets of the public release checks with the finding kind each prints.
_PUBLIC_MARKER_SETS = ((PUBLIC_MARKERS, "startupPortal marker"), (ZTE_MARKERS, "zteBridge marker"))
# The file of a set whose direct strings get the internal ID check of --public.
PUBLIC_ID_FILE = "firmware.bin"
# Shortest printable run taken as a string (as `strings` does by default).
MIN_STRING = 4
# Link name of the set a consumer uses (bin_layout.CURRENT_LINK).
CURRENT_LINK = "current"
_PRINTABLE = re.compile(rb"[\x20-\x7e]{%d,}" % MIN_STRING)
_DEFINE_STRING = re.compile(r'^\s*#\s*define\s+\w+\s+"([^"]+)"', re.M)
_USAGE = ("usage: scan_release.py [--denylist <file>] [--elf] [--public] [--allow-word <word>] ... "
          "<version dir> [...] | --all <bin dir> | --tree <dir>\n       scan_release.py --parse <log>\n"
          "exit: 0 clean, 1 findings, 2 usage / missing directory / missing deny-list")
_DENYLIST_HELP = ("deny-list %s missing: create it (outside every repository) with one value of your environment per "
                  "line (Wi-Fi names, passwords, host names, domains, addresses); '#' at the line start starts a "
                  "comment, elsewhere it is part of the value; name it with --denylist or %s")


def printable_strings(data):
    """(offset, text) of every run of at least MIN_STRING printable ASCII bytes of `data`."""
    return [(m.start(), m.group(0).decode("ascii")) for m in _PRINTABLE.finditer(data)]


# Start of a gzip member (RFC 1952: ID1 ID2, CM deflate).
GZIP_MAGIC = b"\x1f\x8b\x08"
# Most bytes one member may expand to: the embedded pages are well below it; caps a damaged or hostile member.
GZIP_MAX_OUT = 16 * 1024 * 1024


def gzip_members(data):
    """(offset, content) of every gzip member of `data` that decompresses; broken ones are skipped."""
    found = []
    pos = data.find(GZIP_MAGIC)
    while pos >= 0:
        try:
            content = zlib.decompressobj(31).decompress(data[pos:], GZIP_MAX_OUT)
        except zlib.error:
            content = b""
        if content:
            found.append((pos, content))
        pos = data.find(GZIP_MAGIC, pos + 1)
    return found


def read_denylist(text):
    """Values of a deny-list text: one per line, stripped; empty lines and lines whose first non-blank character is "#"
    are left out. A "#" elsewhere belongs to the value (passwords may hold it, op. 2026-11-05)."""
    values = []
    for line in text.split("\n"):
        value = line.strip()
        if value and not value.startswith("#"):
            values.append(value)
    return values


def read_allow(text):
    """Allowed literals of an allow-file text: one per line, kept as written (no stripping, so a literal may hold
    spaces); empty lines and lines whose first character is "#" are left out."""
    return [line for line in text.split("\n") if line and not line.startswith("#")]


def allowed_span(text, allowed):
    """Start offset in `text` of the longest literal of `allowed` that `text` ends with, or len(text) for none."""
    best = len(text)
    for literal in allowed:
        if text.endswith(literal):
            best = min(best, len(text) - len(literal))
    return best


def secrets_values(text):
    """String values of the #defines of a secrets header text (empty strings left out)."""
    return _DEFINE_STRING.findall(text)


def token_regex(value):
    """Case-insensitive regex of `value` as a whole token (no letter or digit right before or after it)."""
    return re.compile(r"(?<![A-Za-z0-9])%s(?![A-Za-z0-9])" % re.escape(value), re.I)


def mask(value):
    """`value` masked for output: its first 2 characters and "***"."""
    return value[:2] + "***"


def pattern_findings(text, exempt=None):
    """(offset, kind, value) of the generic patterns of `text`, without those whose "<kind>:<value>" is a key of the
    pattern exception table of `exempt` ((table, used set) or None); every key that exempted one goes into the used
    set."""
    found = []
    for offset, kind, value in env_literals.findings(text):
        key = "%s:%s" % (kind, value)
        if exempt is not None and key in exempt[0]:
            exempt[1].add(key)
        else:
            found.append((offset, kind, value))
    return found


def string_findings(strings, listed, tokens, allowed=(), exempt=None):
    """(offset, kind, value) of every finding in `strings` ((offset, text) pairs): the generic patterns (without the
    product's pattern exceptions `exempt`, pattern_findings()), each value of `listed` as a case-insensitive substring
    ("listed value") unless it lies inside an allowed literal the string ends with (`allowed`, allowed_span()), and
    each regex of `tokens` (name, regex) as a whole token ("build machine" kind <name>); sorted by offset."""
    found = []
    lowered = [(v, v.lower()) for v in listed]
    for base, text in strings:
        found += [(base + o, kind, v) for o, kind, v in pattern_findings(text, exempt)]
        low = text.lower()
        free_end = allowed_span(text, allowed)
        for value, needle in lowered:
            pos = low.find(needle)
            while pos >= 0:
                if pos < free_end:
                    found.append((base + pos, "listed value", value))
                pos = low.find(needle, pos + 1)
        for name, regex in tokens:
            found += [(base + m.start(), name, m.group(0)) for m in regex.finditer(text)]
    return sorted(found)


def public_findings(strings, ids):
    """(offset, kind, value) of the public release checks in `strings` ((offset, text) pairs): every PUBLIC_MARKERS
    value ("startupPortal marker"), every ZTE_MARKERS value ("zteBridge marker") and, when `ids`, every internal ID
    ("internal id"); sorted by offset."""
    found = []
    for base, text in strings:
        for markers, kind in _PUBLIC_MARKER_SETS:
            for marker in markers:
                pos = text.find(marker)
                while pos >= 0:
                    found.append((base + pos, kind, marker))
                    pos = text.find(marker, pos + 1)
        if ids:
            found += [(base + o, "internal id", v) for o, v in env_literals.internal_ids(text)]
    return sorted(found)


def finding_line(path, finding):
    """Output line of one finding of file `path`."""
    offset, kind, value = finding
    return "FAIL %s: %s '%s' at 0x%x" % (path, kind, mask(value), offset)


def scan_file(path, rules, public=None):
    """Finding lines of the file `path` and of its gzip members under `rules` (listed, tokens, allowed, exempt: the
    pattern exceptions as (table, used set) or None); `public`: None for no public checks, else whether the internal
    ID check applies (public_findings())."""
    listed, tokens, allowed, exempt = rules
    with open(path, "rb") as f:
        data = f.read()
    strings = printable_strings(data)
    found = string_findings(strings, listed, tokens, allowed, exempt)
    if public is not None:
        found = sorted(found + public_findings(strings, public))
    lines = [finding_line(path, x) for x in found]
    for offset, content in gzip_members(data):
        where = "%s[gzip at 0x%x]" % (path, offset)
        lines += [finding_line(where, x)
                  for x in string_findings(printable_strings(content), listed, tokens, allowed, exempt)]
    return lines


def scan_set(set_dir, listed, tokens, elf=False, allowed=(), public=False, exempt=None):
    """Finding lines of the release set `set_dir` (files of SCANNED_FILES that exist, plus ELF_FILE when `elf`);
    `allowed`: the product's allowed literals; `public`: the public checks on PUBLIC_ID_FILE; `exempt`: the pattern
    exceptions as (table, used set) or None."""
    lines = []
    for name in SCANNED_FILES + ((ELF_FILE,) if elf else ()):
        path = os.path.join(set_dir, name)
        if os.path.isfile(path):
            checks = True if public and name == PUBLIC_ID_FILE else None
            lines += scan_file(path, (listed, tokens, allowed, exempt), checks)
    return lines


def tree_files(root):
    """Paths of every regular file below `root` (symlinks neither followed nor scanned), sorted."""
    found = []
    for base, dirs, files in os.walk(root):
        dirs.sort()
        found += [os.path.join(base, n) for n in files if os.path.isfile(os.path.join(base, n))
                  and not os.path.islink(os.path.join(base, n))]
    return sorted(found)


def scan_tree(root, listed, tokens, allowed=(), public=False, exempt=None):
    """Finding lines of every regular file below `root`; `public` adds the markers (no internal ID check); `exempt`:
    the pattern exceptions as (table, used set) or None."""
    lines = []
    for path in tree_files(root):
        lines += scan_file(path, (listed, tokens, allowed, exempt), False if public else None)
    return lines


def current_sets(bin_dir):
    """Directories of the `current` set of every env below `bin_dir` (<variant>/<env>/current, and
    <variant>/<board env>/<revision>/current of an env with custom_bin_path, bin_layout.py), sorted."""
    links = glob.glob(os.path.join(bin_dir, "*", "*", CURRENT_LINK))
    links += glob.glob(os.path.join(bin_dir, "*", "*", "*", CURRENT_LINK))
    return sorted(os.path.realpath(p) for p in links if os.path.isdir(p))


def machine_tokens():
    """(kind, regex) of the build machine's host name and the user name."""
    tokens = []
    for kind, value in (("host name", socket.gethostname().split(".")[0]), ("user name", getpass.getuser())):
        if value:
            tokens.append((kind, token_regex(value)))
    return tokens


def summary(lines, count, unit="set(s)"):
    """Totals line for the finding `lines` over `count` scanned items named `unit`."""
    return "%d %s scanned, %d finding(s)" % (count, unit, sum(1 for x in lines if x.startswith("FAIL ")))


def parse_log(path):
    """Re-prints the findings and totals of an earlier log; returns the exit code."""
    with open(path, encoding="utf-8") as f:
        lines = f.read().split("\n")
    fails = [x for x in lines if x.startswith("FAIL ")]
    for line in fails:
        print(line)
    print("\n".join(x for x in lines if x.startswith("SCANNED ")) or "no SCANNED line")
    print("%d finding(s)" % len(fails))
    return 1 if fails else 0


def default_denylist(project_dir):
    """DEFAULT_DENYLIST_FILE beside the repository directory `project_dir` (missing or not, load_listed reports)."""
    return os.path.join(os.path.dirname(os.path.abspath(project_dir)), DEFAULT_DENYLIST_FILE)


def load_listed(project_dir, path, allow_words=()):
    """Deny-list values of the file `path` plus the secrets header values, without the values equal to a word of
    `allow_words` (case-insensitive); None when the deny-list file is not named or missing (message printed)."""
    path = os.path.expanduser(path) if path else "(not named)"
    if not os.path.isfile(path):
        print(_DENYLIST_HELP % (path, DENYLIST_ENV))
        return None
    with open(path, encoding="utf-8") as f:
        listed = read_denylist(f.read())
    secrets = os.path.join(project_dir, "src", "app", "secrets.h")
    if os.path.isfile(secrets):
        with open(secrets, encoding="utf-8", errors="replace") as f:
            listed += secrets_values(f.read())
    allowed = {w.lower() for w in allow_words}
    return [v for v in listed if v.lower() not in allowed]


def load_allow(project_dir):
    """Allowed literals of the product's ALLOW_FILE; empty when the file does not exist."""
    path = os.path.join(project_dir, ALLOW_FILE)
    if not os.path.isfile(path):
        return []
    with open(path, encoding="utf-8") as f:
        return read_allow(f.read())


def pattern_allowed_errors(table):
    """Errors of the product's pattern exception table `table` (dict "<kind>:<value>" -> why): not a dict, a kind
    outside PATTERN_EXEMPT_KINDS, an empty value, an empty or missing why text."""
    if not isinstance(table, dict):
        return ["%s: a dict \"<kind>:<value>\" -> why is expected" % PATTERN_ALLOWED]
    errors = []
    for key in sorted(table, key=str):
        kind, sep, value = str(key).partition(":")
        if not sep or kind not in PATTERN_EXEMPT_KINDS or not value:
            errors.append("%s: entry %s is not \"<kind>:<value>\" with a kind of %s"
                          % (PATTERN_ALLOWED, key, ", ".join(PATTERN_EXEMPT_KINDS)))
        why = table[key]
        if not isinstance(why, str) or not why.strip():
            errors.append("%s: entry %s has no why text" % (PATTERN_ALLOWED, key))
    return errors


def stale_lines(exempt):
    """Finding lines of the pattern exceptions of `exempt` ((table, used set) or None) that exempted nothing."""
    if exempt is None:
        return []
    return ["FAIL %s: stale exception %s '%s' (no finding in the scanned files)"
            % (PATTERN_ALLOWED, key.partition(":")[0], mask(key.partition(":")[2]))
            for key in sorted(set(exempt[0]) - exempt[1])]


def set_dirs(args):
    """Release set directories named by the arguments; None on a usage error or a missing directory (printed)."""
    if args[:1] == ["--tree"]:
        if len(args) != 2 or not os.path.isdir(args[1]):
            print(_USAGE if len(args) != 2 else "missing directory %s" % args[1])
            return None
        return list(args)
    if args[:1] == ["--all"]:
        if len(args) != 2 or not os.path.isdir(args[1]):
            print(_USAGE if len(args) != 2 else "missing directory %s" % args[1])
            return None
        return current_sets(args[1])
    if not args or any(a.startswith("-") for a in args):
        print(_USAGE)
        return None
    missing = [a for a in args if not os.path.isdir(a)]
    if missing:
        print("missing directory %s" % missing[0])
        return None
    return list(args)


def parse_options(argv, environ):
    """(options dict with deny, elf, public, allow_words; remaining arguments) of the leading options of `argv`, in
    any order; None when --denylist has no file or --allow-word no word."""
    opts = {"deny": environ.get(DENYLIST_ENV, ""), "elf": False, "public": False, "allow_words": []}
    while argv[:1] in (["--denylist"], ["--elf"], ["--public"], ["--allow-word"]):
        if argv[0] in ("--denylist", "--allow-word"):
            if len(argv) < 2:
                return None
            if argv[0] == "--denylist":
                opts["deny"] = argv[1]
            else:
                opts["allow_words"].append(argv[1])
            argv = argv[2:]
        else:
            opts[argv[0][2:]], argv = True, argv[1:]
    return opts, argv


def scan_all(sets, opts, rules):
    """(finding lines plus the SCANNED totals line) of the set directories or the ["--tree", dir] of `sets` under
    `rules` (listed, tokens, allowed, pattern exception table); the table is left out with --public, and its entries
    that exempted nothing are findings."""
    listed, tokens, allowed, table = rules
    exempt = None if opts["public"] or not table else (table, set())
    if sets[:1] == ["--tree"]:
        lines = scan_tree(sets[1], listed, tokens, allowed, opts["public"], exempt)
        lines += stale_lines(exempt)
        return lines + ["SCANNED " + summary(lines, len(tree_files(sets[1])), "file(s)")]
    lines = []
    for set_dir in sets:
        lines += scan_set(set_dir, listed, tokens, opts["elf"], allowed, opts["public"], exempt)
    lines += stale_lines(exempt)
    return lines + ["SCANNED " + summary(lines, len(sets))]


def product_pattern_allowed():
    """The product's pattern exception table (project_config.RELEASE_PATTERN_ALLOWED, {} when not set)."""
    import project_paths  # noqa: E402,F401 (puts the product's scripts/build on sys.path)
    import project_config  # noqa: E402
    return getattr(project_config, PATTERN_ALLOWED, {})


def main(argv, environ=None, project_dir=None, pattern_allowed=None):
    """Runs the scanner with the arguments `argv`; `project_dir` and `pattern_allowed` (the pattern exception table)
    default to the product of the command line run; returns the exit code."""
    environ = os.environ if environ is None else environ
    if argv[:1] == ["--parse"]:
        if len(argv) != 2 or not os.path.isfile(argv[1]):
            print(_USAGE)
            return 2
        return parse_log(argv[1])
    parsed = parse_options(argv, environ)
    if parsed is None:
        print(_USAGE)
        return 2
    opts, argv = parsed
    sets = set_dirs(argv)
    if sets is None:
        return 2
    deny = opts["deny"]
    if project_dir is None:
        import project_paths  # noqa: E402 (only the command line run needs the product)
        project_dir = project_paths.PROJECT_DIR
        pattern_allowed = product_pattern_allowed() if pattern_allowed is None else pattern_allowed
    pattern_allowed = {} if pattern_allowed is None else pattern_allowed
    table_errors = pattern_allowed_errors(pattern_allowed)
    if table_errors:
        print("\n".join(table_errors))
        return 2
    listed = load_listed(project_dir, deny or default_denylist(project_dir), opts["allow_words"])
    if listed is None:
        return 2
    lines = scan_all(sets, opts, (listed, machine_tokens(), load_allow(project_dir), pattern_allowed))
    log = "/tmp/%s-scan-release.log" % os.path.basename(os.path.abspath(project_dir))
    with open(log, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    for line in lines:
        print(line)
    print("log: %s" % log)
    return 1 if len(lines) > 1 else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
