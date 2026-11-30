#!/usr/bin/env python3
# Public tree exporter: makes or updates a source-available copy of a repository as a separate git repository without
# the source history ("pub repo"). Exports exactly the tracked tree of one git ref (`git archive`, never untracked
# files), drops the paths of a product-supplied exclude file (gitignore syntax, matched by git itself), rewrites the
# URL of each named submodule to its public URL with the gitlink set to the HEAD of the already exported pub repo of
# that submodule, checks the result and only then replaces the tree of the pub repo and adds one commit (the history
# of the pub repo grows one commit per release). Generic: no product name in this file.
#
# Checks (a failure leaves the pub repo unchanged; the export is made in a temp directory first):
#   - LICENSE present and its first line starts with "Required Notice:";
#   - no file above MAX_FILE_BYTES; binary files only with an extension of BINARY_EXTENSIONS (every binary listed;
#     .zip allowed since 0.54.2);
#   - no agent or supervisor path (FORBIDDEN_PARTS, FORBIDDEN_NAMES);
#   - every submodule of .gitmodules mapped with --submodule, except a submodule whose path the exclude file matches:
#     its section is removed from .gitmodules (and .gitmodules when it becomes empty), so neither the private URL
#     nor a gitlink goes public (e.g. the coding-rule submodule docs/coding-rules of a product);
#   - text scan with the scan_release.py deny-list: every deny-list value (minus the words allowed with --allow-word)
#     and the user name of the machine, each as a whole token (source text holds short values inside identifiers,
#     e.g. a 3-letter value inside "CalibMax", which a substring match of an image would flag); every finding fails,
#     printed masked; the "Required Notice:" line of LICENSE (the owner's public name) is not scanned for them, the
#     words of the --author name are allowed (public in every pub commit), and every occurrence of a text named with
#     --allow-text (case-insensitive) is left out of the token scan (since 0.54.0; e.g. a public contact address that
#     holds the machine's user name, which --allow-word cannot allow) and of the env_literals.py patterns below
#     (since 0.54.1; e.g. a quoted NAS metadata name that a file walker of the product skips);
#   - reported (WARN), not failures: the generic patterns of env_literals.py (private addresses, home host names; test
#     fixtures need neutral private addresses), absolute machine paths (/mnt/<dir>, /home/<user>) and NAS metadata
#     (@eaDir); with --strict (since 0.34.0, product exports) absolute paths, NAS metadata (also in a file path) and
#     private addresses fail instead, except private addresses in files whose path matches a --fixture-glob pattern
#     (fnmatch, "*" also matches "/"; test fixtures need neutral private addresses) and NAS metadata in an ignore
#     rule file (.gitignore, the kept --exclude-file; since 0.53.1); home host names still warn.
#
# Usage:
#   python3 scripts/release/make_public.py --src <repo> --ref <git ref> --out <pub repo dir> --message <text>
#       [--exclude-file <file>] [--author "Name <mail>"] [--submodule <path>=<url>@<pub repo dir>] ...
#       [--denylist <file>] [--allow-word <word>] ... [--allow-text <text>] ... [--strict]
#       [--fixture-glob <pattern>] ... [--dry-run]
#   python3 scripts/release/make_public.py --help
#   --exclude-file  gitignore-style patterns of paths left out (tracked in the product repository)
#   --author        author and committer of the pub commit (default DEFAULT_AUTHOR; never a private address)
#   --submodule     repeatable; <path> of the submodule, its public <url>, and the local pub repo dir whose HEAD becomes
#                   the gitlink
#   --denylist      deny-list file; else the environment variable ESP_RELEASE_DENYLIST, else esp-release-denylist.txt
#                   beside the --src repository directory (scan_release.py rules; missing = exit 2)
#   --allow-word    repeatable; a deny-list value allowed in the public text (case-insensitive equal)
#   --allow-text    repeatable; an exact text (case-insensitive) left out of every text check wherever it occurs; the
#                   deny-list values, the user name and the env_literals.py patterns inside it pass, the same values
#                   elsewhere still fail or warn
#   --strict        absolute paths, NAS metadata and private addresses fail instead of warning
#   --fixture-glob  repeatable; with --strict, private addresses in files whose path matches it only warn
#   --dry-run       prints the kept file list and the check results; writes nothing outside the temp dir
# Log: /tmp/make-public-<basename of --out>.log (file list, every finding and warning). Console: findings, warnings,
# totals.
# Exit codes: 0 exported (or dry run clean, or nothing changed), 1 a check failed (pub repo unchanged), 2 usage error,
# missing tool or deny-list, --out exists but is no pub repo of this tool, git error.
# Does not check: content of binary files, licences of third-party files, links between documents.

import argparse
import fnmatch
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "build"))
import scan_release  # noqa: E402

# Author and committer of every pub commit unless --author names another (public no-reply address only).
DEFAULT_AUTHOR = "Maciej Szulc <maciejs20@users.noreply.github.com>"
# Limit of one git check-ignore call over the submodule paths (a handful of paths, local; 60 s is far above need).
GIT_TIMEOUT_S = 60
# Marker file inside the .git directory of a pub repo made by this tool (outside the tree, never published).
MARKER = "make-public"
# Largest file allowed in a public tree (GitHub warns above 50 MB; firmware sources need far less).
MAX_FILE_BYTES = 5 * 1024 * 1024
# Extensions a binary file may have (images, fonts, prebuilt font or table blobs already tracked by the products).
# .zip since 0.54.2: small test archives of a product (its own fixtures); their content is not scanned, like every
# binary file, so the product checks them by hand.
BINARY_EXTENSIONS = (".png", ".jpg", ".jpeg", ".gif", ".ico", ".bmp", ".webp", ".woff", ".woff2", ".ttf", ".otf",
                     ".bin", ".gz", ".zip")
# Path components that never go public (agent instructions, supervisor and task files).
FORBIDDEN_PARTS = (".claude", "nadzor", "todo")
# File names that never go public, in any directory.
FORBIDDEN_NAMES = ("CLAUDE.md", "CLAUDE.local.md")
# env_literals.py kinds that fail with --strict instead of warning (a product export holds no machine data).
STRICT_KINDS = ("absolute path", "nas metadata", "private address")
# The --strict kind a --fixture-glob file may keep as a warning.
FIXTURE_KIND = "private address"
# The --strict kind an ignore rule file (IGNORE_FILE in any directory, the kept --exclude-file) keeps as a warning: a
# rule naming NAS metadata keeps that metadata out of the tree (0.53.1).
IGNORE_KIND = "nas metadata"
# Base name of git's ignore rule files.
IGNORE_FILE = ".gitignore"
# Bytes read to decide whether a file is binary (a NUL byte in them).
_SNIFF_BYTES = 8192
_AUTHOR = re.compile(r"^([^<>]+?)\s*<([^<>@\s]+@[^<>\s]+)>$")
_SUBMODULE = re.compile(r"^([^=]+)=(.+)@([^@]+)$")


class ToolError(Exception):
    """A usage or environment error (exit 2)."""


def run_git(args, cwd=None, env=None, data=None):
    """Output (bytes) of `git <args>` in `cwd`; raises ToolError with git's message on failure."""
    proc = subprocess.run(["git"] + args, cwd=cwd, env=env, input=data, capture_output=True)
    if proc.returncode != 0:
        raise ToolError("git %s: %s" % (" ".join(args), proc.stderr.decode("utf-8", "replace").strip()))
    return proc.stdout


def parse_author(text):
    """(name, mail) of an author string "Name <mail>"; raises ToolError when malformed."""
    m = _AUTHOR.match(text.strip())
    if not m:
        raise ToolError("author must be \"Name <mail>\": %s" % text)
    return m.group(1), m.group(2)


def parse_submodule(text):
    """(path, url, pub repo dir) of a --submodule value "<path>=<url>@<dir>"; raises ToolError when malformed."""
    m = _SUBMODULE.match(text)
    if not m:
        raise ToolError("--submodule must be <path>=<url>@<pub repo dir>: %s" % text)
    return m.group(1).strip("/"), m.group(2), m.group(3)


def export_tree(src, ref, dest):
    """Extracts the tracked tree of `ref` of the repository `src` into the empty directory `dest`."""
    data = run_git(["archive", "--format=tar", ref], cwd=src)
    tar_path = os.path.join(os.path.dirname(dest), "export.tar")
    with open(tar_path, "wb") as f:
        f.write(data)
    with tarfile.open(tar_path) as tar:
        tar.extractall(dest, filter="data")
    os.remove(tar_path)


def list_files(root):
    """Relative paths (with "/") of every file and symlink below `root`, sorted."""
    found = []
    for base, dirs, files in os.walk(root):
        dirs.sort()
        for name in files:
            found.append(os.path.relpath(os.path.join(base, name), root).replace(os.sep, "/"))
    return sorted(found)


def excluded_paths(root, exclude_file):
    """Files below `root` that the gitignore-style patterns of `exclude_file` match (git's own matching, in a scratch
    repository whose work tree is `root`), sorted; empty without a file."""
    if not exclude_file:
        return []
    scratch = tempfile.mkdtemp(prefix="make-public-git-")
    try:
        env = dict(os.environ, GIT_DIR=scratch, GIT_WORK_TREE=root)
        run_git(["init", "-q", "--bare", scratch])
        out = run_git(["ls-files", "--others", "--ignored", "-z", "--exclude-from=" + os.path.abspath(exclude_file)],
                      cwd=root, env=env)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    return sorted(p for p in out.decode("utf-8").split("\0") if p)


def remove_paths(root, paths):
    """Deletes the files `paths` below `root` and every directory left empty."""
    for rel in paths:
        os.remove(os.path.join(root, rel))
    for base, dirs, files in os.walk(root, topdown=False):
        if base != root and not os.listdir(base):
            os.rmdir(base)


def submodule_names(gitmodules):
    """{path: name} of the submodules of a .gitmodules file; empty when the file does not exist."""
    if not os.path.isfile(gitmodules):
        return {}
    try:
        out = run_git(["config", "-f", gitmodules, "--get-regexp", r"^submodule\..*\.path$"]).decode("utf-8")
    except ToolError:
        return {}
    names = {}
    for line in out.splitlines():
        key, path = line.split(" ", 1)
        names[path.strip("/")] = key[len("submodule."):-len(".path")]
    return names


def drop_excluded_submodules(root, exclude_file):
    """Removes from root/.gitmodules every submodule whose path the gitignore-style patterns of `exclude_file` match
    (git's own matching, as excluded_paths()); deletes .gitmodules when no section is left. Returns the removed paths,
    sorted; empty without an exclude file or .gitmodules."""
    gitmodules = os.path.join(root, ".gitmodules")
    names = submodule_names(gitmodules)
    if not exclude_file or not names:
        return []
    scratch = tempfile.mkdtemp(prefix="make-public-git-")
    try:
        env = dict(os.environ, GIT_DIR=scratch, GIT_WORK_TREE=root)
        run_git(["init", "-q", "--bare", scratch])
        check = ["-c", "core.excludesFile=" + os.path.abspath(exclude_file), "check-ignore", "--no-index", "-z",
                 "--stdin"]
        # A trailing slash marks each path as a directory, so directory-only patterns ("docs/x/") match too.
        out = subprocess.run(["git"] + check, cwd=root, env=env, input="".join(p + "/\0" for p in names).encode(),
                             capture_output=True, timeout=GIT_TIMEOUT_S, check=False)
        if out.returncode not in (0, 1):
            raise ToolError("git check-ignore failed: %s" % out.stderr.decode("utf-8", "replace").strip())
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    dropped = sorted(p.rstrip("/") for p in out.stdout.decode("utf-8").split("\0") if p)
    for path in dropped:
        run_git(["config", "-f", gitmodules, "--remove-section", "submodule." + names[path]])
    if not submodule_names(gitmodules):
        os.remove(gitmodules)
    return dropped


def apply_submodules(root, submodules):
    """Rewrites the URL of each (path, url, pub dir) in root/.gitmodules; returns ([(path, commit)], problems)."""
    gitmodules = os.path.join(root, ".gitmodules")
    names = submodule_names(gitmodules)
    links, problems = [], []
    for path, url, pub_dir in submodules:
        if path not in names:
            problems.append("FAIL submodule %s: not in .gitmodules" % path)
            continue
        if not os.path.isfile(os.path.join(pub_dir, ".git", MARKER)):
            problems.append("FAIL submodule %s: %s is no pub repo made by this tool" % (path, pub_dir))
            continue
        commit = run_git(["rev-parse", "HEAD"], cwd=pub_dir).decode("ascii").strip()
        run_git(["config", "-f", gitmodules, "submodule.%s.url" % names[path], url])
        links.append((path, commit))
    for path in sorted(set(names) - {s[0] for s in submodules}):
        problems.append("FAIL submodule %s: no --submodule mapping (its private URL would go public)" % path)
    return links, problems


def is_binary(path):
    """True when the first _SNIFF_BYTES of the file hold a NUL byte."""
    with open(path, "rb") as f:
        return b"\0" in f.read(_SNIFF_BYTES)


def check_license(root):
    """Problems of the LICENSE file of `root` (missing, or first line without "Required Notice:")."""
    path = os.path.join(root, "LICENSE")
    if not os.path.isfile(path):
        return ["FAIL LICENSE: missing"]
    with open(path, encoding="utf-8", errors="replace") as f:
        first = f.readline()
    return [] if first.startswith("Required Notice:") else ["FAIL LICENSE: first line is not \"Required Notice: ...\""]


def check_paths(files):
    """Problems of forbidden paths among `files`."""
    problems = []
    for rel in files:
        parts = rel.split("/")
        if parts[-1] in FORBIDDEN_NAMES or any(p in FORBIDDEN_PARTS for p in parts[:-1]):
            problems.append("FAIL %s: agent or supervisor file" % rel)
    return problems


def line_of(text, offset):
    """1-based line number of `offset` in `text`."""
    return text.count("\n", 0, offset) + 1


def strict_fails(rel, kind, policy):
    """True when an env_literals.py finding of `kind` in file `rel` fails under `policy` (strict, fixture globs and
    optionally the tree path of the exclude file): not for a private address in a fixture glob file, nor for NAS
    metadata in an ignore rule file (IGNORE_FILE or the exclude file)."""
    strict, globs = policy[0], policy[1]
    exclude_rel = policy[2] if len(policy) > 2 else None
    if not strict or kind not in STRICT_KINDS:
        return False
    if kind == IGNORE_KIND and (os.path.basename(rel) == IGNORE_FILE or rel == exclude_rel):
        return False
    return not (kind == FIXTURE_KIND and any(fnmatch.fnmatch(rel, g) for g in globs))


def blank_allowed(text, allowed):
    """`text` with every case-insensitive occurrence of each text of `allowed` replaced by spaces of the same length,
    so offsets and line numbers stay."""
    for value in allowed:
        if value:
            text = re.sub(re.escape(value), lambda m: " " * len(m.group(0)), text, flags=re.IGNORECASE)
    return text


def text_findings(rel, text, tokens, policy=(False, ()), allowed=()):
    """(problems, warnings) of one text file: whole-token hits of `tokens` [(kind, regex)] fail, the env_literals.py
    patterns (private addresses, home hosts, absolute paths, NAS metadata) warn, or fail when strict_fails() under
    `policy`; the first line of LICENSE is not checked for tokens, and the texts of `allowed` (--allow-text) are
    checked for nothing (since 0.54.1 also not for the env_literals.py patterns)."""
    problems, warnings = [], []
    scanned = blank_allowed(text, allowed)
    if rel == "LICENSE" and text.startswith("Required Notice:"):
        first_end = len(text) if text.find("\n") < 0 else text.find("\n")
        scanned = " " * first_end + scanned[first_end:]
    for kind, regex in tokens:
        for m in regex.finditer(scanned):
            problems.append("FAIL %s:%d: %s '%s'" % (rel, line_of(text, m.start()), kind,
                                                      scan_release.mask(m.group(0))))
    for offset, kind, value in scan_release.env_literals.findings(blank_allowed(text, allowed)):
        line = "%s:%d: %s '%s'" % (rel, line_of(text, offset), kind, scan_release.mask(value))
        if strict_fails(rel, kind, policy):
            problems.append("FAIL " + line)
        else:
            warnings.append("WARN " + line)
    return problems, warnings


def scan_tokens(listed):
    """(kind, regex) of every deny-list value and of the machine's user name, matched as whole tokens."""
    tokens = [("listed value", scan_release.token_regex(v)) for v in listed]
    return tokens + [t for t in scan_release.machine_tokens() if t[0] == "user name"]


def check_files(root, files, tokens, policy=(False, ()), allowed=()):
    """(problems, warnings, binaries) of the files: size, binary extension, text scan (text_findings under `policy`
    and with the --allow-text texts `allowed`), and with strict `policy` NAS metadata in a file path."""
    problems, warnings, binaries = [], [], []
    for rel in files:
        if policy[0] and scan_release.env_literals.nas_metadata(rel):
            problems.append("FAIL %s: nas metadata in the path" % rel)
        path = os.path.join(root, rel)
        if os.path.islink(path):
            continue
        if os.path.getsize(path) > MAX_FILE_BYTES:
            problems.append("FAIL %s: %d bytes, above %d" % (rel, os.path.getsize(path), MAX_FILE_BYTES))
        if is_binary(path):
            binaries.append(rel)
            if not rel.lower().endswith(BINARY_EXTENSIONS):
                problems.append("FAIL %s: binary file with an extension not allowed" % rel)
            continue
        with open(path, encoding="utf-8", errors="replace") as f:
            text = f.read()
        more, warned = text_findings(rel, text, tokens, policy, allowed)
        problems += more
        warnings += warned
    return problems, warnings, binaries


def resolve_denylist(option, environ, src):
    """Deny-list file: the option, else ESP_RELEASE_DENYLIST, else the default file beside the `src` directory."""
    return option or environ.get(scan_release.DENYLIST_ENV, "") or scan_release.default_denylist(src)


def load_denylist(path, allow_words):
    """Deny-list values of `path` without the allowed words (case-insensitive; export() adds the words of the author
    name, public in every pub commit anyway); raises ToolError when missing."""
    if not os.path.isfile(path):
        raise ToolError(scan_release._DENYLIST_HELP % (path, scan_release.DENYLIST_ENV))
    with open(path, encoding="utf-8") as f:
        values = scan_release.read_denylist(f.read())
    allowed = {w.lower() for w in allow_words}
    return [v for v in values if v.lower() not in allowed]


def check_out_dir(out):
    """Raises ToolError when `out` exists, is not empty and is no pub repo made by this tool."""
    if os.path.isdir(out) and os.listdir(out) and not os.path.isfile(os.path.join(out, ".git", MARKER)):
        raise ToolError("%s exists and is no pub repo made by this tool (no .git/%s)" % (out, MARKER))
    if os.path.exists(out) and not os.path.isdir(out):
        raise ToolError("%s is not a directory" % out)


def replace_tree(out, tree):
    """Makes the work tree of the pub repo `out` (created with git init when new) equal to `tree`."""
    if not os.path.isdir(os.path.join(out, ".git")):
        os.makedirs(out, exist_ok=True)
        run_git(["init", "-q", "-b", "main", out])
        with open(os.path.join(out, ".git", MARKER), "w", encoding="utf-8") as f:
            f.write("pub repo made by make_public.py\n")
    for name in os.listdir(out):
        if name != ".git":
            target = os.path.join(out, name)
            shutil.rmtree(target) if os.path.isdir(target) and not os.path.islink(target) else os.remove(target)
    for name in os.listdir(tree):
        shutil.move(os.path.join(tree, name), os.path.join(out, name))


def commit_tree(out, links, author, message):
    """Stages the whole tree of `out` plus the gitlinks [(path, commit)] and commits as `author` (also committer);
    returns the new commit id, or None when nothing changed."""
    name, mail = author
    env = dict(os.environ, GIT_AUTHOR_NAME=name, GIT_AUTHOR_EMAIL=mail, GIT_COMMITTER_NAME=name,
               GIT_COMMITTER_EMAIL=mail)
    run_git(["add", "-A", "."], cwd=out)
    for path, commit in links:
        run_git(["update-index", "--add", "--cacheinfo", "160000,%s,%s" % (commit, path)], cwd=out)
    has_head = subprocess.run(["git", "rev-parse", "-q", "--verify", "HEAD"], cwd=out, capture_output=True)
    if has_head.returncode == 0 and subprocess.run(["git", "diff", "--cached", "--quiet"], cwd=out).returncode == 0:
        return None
    run_git(["commit", "-q", "--no-verify", "--no-gpg-sign", "-m", message], cwd=out, env=env)
    return run_git(["rev-parse", "HEAD"], cwd=out).decode("ascii").strip()


def build_parser():
    """Command line parser (argparse exits 2 on a usage error)."""
    p = argparse.ArgumentParser(description="Export the tracked tree of a git ref into a public repository without "
                                "history (one commit per release).")
    p.add_argument("--src", required=True, help="source repository")
    p.add_argument("--ref", required=True, help="git ref to export")
    p.add_argument("--out", required=True, help="pub repo directory (created when missing)")
    p.add_argument("--message", required=True, help="commit message of the pub commit")
    p.add_argument("--exclude-file", help="gitignore-style patterns of paths left out")
    p.add_argument("--author", default=DEFAULT_AUTHOR, help="author and committer (default: %(default)s)")
    p.add_argument("--submodule", action="append", default=[], help="<path>=<public url>@<local pub repo dir>")
    p.add_argument("--denylist", help="deny-list file (else %s, else %s beside --src)"
                   % (scan_release.DENYLIST_ENV, scan_release.DEFAULT_DENYLIST_FILE))
    p.add_argument("--allow-word", action="append", default=[], help="deny-list value allowed in the public text")
    p.add_argument("--allow-text", action="append", default=[],
                   help="exact text (case-insensitive) left out of every text check wherever it occurs")
    p.add_argument("--strict", action="store_true", help="absolute paths, NAS metadata, private addresses fail")
    p.add_argument("--fixture-glob", action="append", default=[],
                   help="with --strict: private addresses in matching paths only warn")
    p.add_argument("--dry-run", action="store_true", help="print the file list and the checks, write nothing")
    return p


def run_checks(tree, submodules, tokens, policy=(False, ()), allowed=()):
    """(kept files, links, problems, warnings, binaries) of the export in `tree` after the exclusion; `policy`
    (strict, fixture globs) and `allowed` (--allow-text) as text_findings()."""
    files = list_files(tree)
    links, problems = apply_submodules(tree, submodules)
    problems += check_license(tree) + check_paths(files)
    more, warnings, binaries = check_files(tree, files, tokens, policy, allowed)
    return files, links, problems + more, warnings, binaries


def report(log_path, lines, console):
    """Writes `lines` to the log and prints `console`."""
    with open(log_path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    for line in console:
        print(line)
    print("log: %s" % log_path)


def check_policy(args):
    """(strict, fixture globs, tree path of the exclude file or None) of the arguments: the policy of
    text_findings()."""
    exclude_rel = (os.path.relpath(os.path.abspath(args.exclude_file), os.path.abspath(args.src))
                   if args.exclude_file else None)
    return (args.strict, args.fixture_glob, exclude_rel)


def prepare_tree(args, tree):
    """Exports the ref of --src into the empty dir `tree` and removes what the exclude file matches (paths and
    submodules); returns the excluded paths, submodules marked " (submodule)"."""
    export_tree(os.path.abspath(args.src), args.ref, tree)
    dropped = excluded_paths(tree, args.exclude_file)
    remove_paths(tree, dropped)
    return dropped + [p + " (submodule)" for p in drop_excluded_submodules(tree, args.exclude_file)]


def result_lines(tree, checked, dropped, dry_run):
    """(log lines, console lines) of the checked export in `tree`; `checked` = (files, problems,
    warnings, binaries); the console lists the kept files only on a dry run."""
    files, problems, warnings, binaries = checked
    size = sum(os.path.getsize(os.path.join(tree, f)) for f in files if not os.path.islink(os.path.join(tree, f)))
    totals = "%d file(s) kept, %d excluded, %.2f MB, %d binary, %d failure(s), %d warning(s)" % (
        len(files), len(dropped), size / 1e6, len(binaries), len(problems), len(warnings))
    lines = ["KEEP " + f for f in files] + ["EXCLUDE " + f for f in dropped] + ["BINARY " + b for b in binaries]
    lines += problems + warnings + ["TOTAL " + totals]
    console = (["KEEP " + f for f in files] if dry_run else []) + ["BINARY " + b for b in binaries]
    return lines, console + problems + warnings + ["TOTAL " + totals]


def export(args, environ):
    """Runs one export; returns the exit code (ToolError propagates)."""
    author = parse_author(args.author)
    submodules = [parse_submodule(s) for s in args.submodule]
    if args.exclude_file and not os.path.isfile(args.exclude_file):
        raise ToolError("exclude file %s missing" % args.exclude_file)
    out = os.path.abspath(args.out)
    check_out_dir(out)
    allow = args.allow_word + author[0].split()
    listed = load_denylist(resolve_denylist(args.denylist, environ, os.path.abspath(args.src)), allow)
    log_path = "/tmp/make-public-%s.log" % os.path.basename(out.rstrip("/"))
    work = tempfile.mkdtemp(prefix="make-public-")
    try:
        tree = os.path.join(work, "tree")
        os.makedirs(tree)
        dropped = prepare_tree(args, tree)
        files, links, problems, warnings, binaries = run_checks(tree, submodules, scan_tokens(listed),
                                                                    check_policy(args), args.allow_text)
        lines, console = result_lines(tree, (files, problems, warnings, binaries), dropped, args.dry_run)
        if problems:
            report(log_path, lines, console + ["pub repo left unchanged"])
            return 1
        if args.dry_run:
            report(log_path, lines, console + ["dry run: nothing written"])
            return 0
        replace_tree(out, tree)
        commit = commit_tree(out, links, author, args.message)
        done = "commit %s in %s" % (commit, out) if commit else "nothing changed in %s, no commit" % out
        report(log_path, lines + [done], console + [done])
        return 0
    finally:
        shutil.rmtree(work, ignore_errors=True)


def main(argv, environ=None):
    """Command line entry; returns the exit code."""
    args = build_parser().parse_args(argv)
    if shutil.which("git") is None:
        print("git not found in PATH")
        return 2
    try:
        return export(args, os.environ if environ is None else environ)
    except ToolError as e:
        print("ERROR %s" % e)
        return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
