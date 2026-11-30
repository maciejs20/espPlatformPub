#!/usr/bin/env python3
# Layout of the build image sets in bin/ (op. 2026-10-20), shared by every producer and consumer of the sets:
#
#   bin/<variant>/<env>/<version>/   one set per firmware version (copy_bins.py writes it, a rebuild of the same
#                                    version overwrites only its own directory, and only when built from the same
#                                    commit: file `commit` in it, Z-855)
#   bin/<variant>/<env>/current      relative symlink to the highest version present (e.g. current -> 0.5.10)
#   bin/<variant>/<env>/CURRENT.txt  the same version as text (for shares without symlinks, flash_mac.sh)
#
# An env whose board.ini sets custom_bin_path (BIN_PATH_OPTION) keeps its sets in bin/<variant>/<custom_bin_path>/
# instead of bin/<variant>/<env>/, e.g. two hardware revisions of one board side by side ("<board env>/rev-a" and
# "<board env>/rev-b"); everything above then applies to that directory.
# <variant> is the firmware class of the env's module variant (-D<VARIANT_MACRO>=<id>, `Firmware::<Class>` of its
# kVariant_<id> in the board spec, board_features.parse_variants), never its name: "full", "lite" or "tfbus".
# <version> is the version of the first CHANGELOG.md header
# (gen_common.changelog_version, the generator of the firmware version). Versions compare semantically (tuple of
# ints, 0.5.9 < 0.5.10). Consumers take an explicit version, else `current`, else the highest version present.
# Used by copy_bins.py (SCons), build_all.sh, check_symbols.py, scripts/flash/*.py, flash_mac.sh and the skill
# build.sh; tested by platform/scripts/build/test_bin_layout.py. Python stdlib only; the project
# directory comes from project_paths.py.
#
# Command line (prints one line, exit 1 with a message on stderr when it cannot):
#   bin_layout.py version                      firmware version of CHANGELOG.md
#   bin_layout.py variant <env>                lite | full | tfbus
#   bin_layout.py root <env>                   bin/<variant>/<env> (or its custom_bin_path)
#   bin_layout.py path <env> <version>         <root>/<version> (not checked for existence)
#   bin_layout.py resolve <env> [--version V]  directory of the set a consumer uses (V, current, highest)
#   bin_layout.py highest <env>                highest version present

import hashlib
import os
import re
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import board_features  # noqa: E402
import project_config  # noqa: E402
import project_paths  # noqa: E402
from gen_common import changelog_version  # noqa: E402

BIN_DIR = "bin"
CURRENT_LINK = "current"
CURRENT_TXT = "CURRENT.txt"
# Source commit of a version set: `git rev-parse HEAD`, plus DIRTY_SUFFIX and "-<12 hex>" for a dirty tree (Z-855,
# R10-10): the hex is the start of a sha256 over `git diff HEAD --binary` plus path and content of every untracked,
# not ignored file under SOURCE_DIRS, so two different dirty states never share a record (an untracked source file
# alone makes the tree dirty). Sets written before 0.10.6 hold a bare "-dirty"; it never equals a new record.
COMMIT_FILE = "commit"
DIRTY_SUFFIX = "-dirty"
DIRTY_HASH_LEN = 12
# Source directories whose untracked files count as a change of the build input (those that exist are scanned).
SOURCE_DIRS = ("src", "lib", "include", "web", "platform")
# Commit of the shared tree a version set was built with: file in the set and key of its target.json (two states of the
# tree under one dirty product commit have equal `commit` records).
PLATFORM_COMMIT_FILE = "platform_commit"
TREE_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
_COMMIT_RE = re.compile(r"^[0-9a-f]{40}(-dirty(-[0-9a-f]{12})?)?$")
VARIANTS = project_config.FIRMWARE_CLASSES
# Option of an env's board.ini naming the directory of its sets below bin/<variant>/ ("/"-separated plain names);
# optional, an env without it uses its own name.
BIN_PATH_OPTION = "custom_bin_path"
# One part of such a path: a plain file name (no separator, no space).
_PATH_PART_RE = re.compile(r"^[A-Za-z0-9_.-]+$")
# A version directory name: x.y.z with an optional suffix (the CHANGELOG header allows one, e.g. 0.6.0-rc1).
_VERSION_RE = re.compile(r"^(\d+)\.(\d+)\.(\d+)(.*)$")


class LayoutError(Exception):
    """An env, board spec or set the layout cannot resolve (message names what is missing)."""


def version_key(version):
    """Sort key of a version string: (major, minor, patch, release flag, suffix) – ints compared as ints, a version
    without suffix after the same version with one; raises LayoutError when the text is not a version."""
    m = _VERSION_RE.match(version)
    if m is None:
        raise LayoutError("%r is not a version (x.y.z)" % version)
    suffix = m.group(4)
    return int(m.group(1)), int(m.group(2)), int(m.group(3)), 0 if suffix else 1, suffix


def is_version(name):
    """True when `name` is a version directory name (x.y.z[suffix])."""
    return _VERSION_RE.match(name) is not None


def firmware_version(root):
    """Firmware version of project `root`: the first CHANGELOG.md header (SystemExit without one)."""
    return changelog_version(root)


def variant_of_board(root, board, panel_variant):
    """Firmware class ("full", "lite" or "tfbus") of module variant `panel_variant` of board directory `board`; raises
    LayoutError when the spec cannot be read, has no such variant or names another class."""
    try:
        variants = board_features.parse_variants(root, board)
    except (board_features.SpecError, OSError) as exc:
        raise LayoutError(str(exc)) from None
    if panel_variant not in variants:
        raise LayoutError("%s: no variant %s" % (board_features.spec_path(root, board), panel_variant))
    firmware = variants[panel_variant]["firmware"]
    if firmware not in VARIANTS:
        raise LayoutError("%s: variant %s has the unknown class %s"
                          % (board_features.spec_path(root, board), panel_variant, firmware))
    return firmware


def _ini(root):
    """The ini files of project `root` (board_features.Ini); raises LayoutError on a file configparser rejects."""
    try:
        return board_features.Ini(root)
    except board_features.SpecError as exc:
        raise LayoutError(str(exc)) from None


def board_of_env(root, env, ini=None):
    """(board directory, module variant) of env `env` (its -D<BOARD_MACRO> and -D<VARIANT_MACRO>); raises LayoutError
    for an unknown env or one without them."""
    ini = ini or _ini(root)
    if env not in ini.envs():
        raise LayoutError("unknown env %s (%s/*/board.ini)" % (env, project_config.BOARDS_DIR))
    flags = ini.flags(env)
    board = board_features.flag_value(flags, project_config.BOARD_MACRO)
    panel_variant = board_features.flag_value(flags, project_config.VARIANT_MACRO)
    if board is None or panel_variant is None:
        raise LayoutError("%s: no -D%s or -D%s in build_src_flags"
                          % (env, project_config.BOARD_MACRO, project_config.VARIANT_MACRO))
    return board, panel_variant


def variant_of_env(root, env, ini=None):
    """Variant ("lite", "full" or "tfbus") of env `env` from its board spec; raises LayoutError."""
    return variant_of_board(root, *board_of_env(root, env, ini))


def env_path(root, env, ini=None):
    """Directory of the sets of env `env` below bin/<variant>/, "/"-separated: its custom_bin_path, else the env name;
    raises LayoutError when the option is not a relative path of plain names or one of its parts is ".", "..", a
    version or a name the env directory uses itself (current, CURRENT.txt)."""
    raw = (ini or _ini(root)).get("env:" + env, BIN_PATH_OPTION).strip()
    if not raw:
        return env
    parts = raw.split("/")
    if any(not _PATH_PART_RE.match(p) or p in (".", "..", CURRENT_LINK, CURRENT_TXT) or is_version(p) for p in parts):
        raise LayoutError("%s: %s %r must be a relative path of plain names, none of them a version, current or "
                          "CURRENT.txt" % (env, BIN_PATH_OPTION, raw))
    return "/".join(parts)


def placed_envs(root, ini=None):
    """dict path -> env of every env with custom_bin_path; raises LayoutError on a bad path or when two envs share one
    (an env inheriting the option by `extends` without its own would overwrite the other's sets)."""
    ini = ini or _ini(root)
    placed = {}
    for env in ini.envs():
        path = env_path(root, env, ini)
        if path == env:
            continue
        if path in placed:
            raise LayoutError("envs %s and %s share %s %s" % (placed[path], env, BIN_PATH_OPTION, path))
        placed[path] = env
    return placed


def env_root(root, env, variant=None):
    """bin/<variant>/<env> (or bin/<variant>/<custom_bin_path>) under project `root` (variant from the board spec when
    not given); raises LayoutError, also when the env shares its custom_bin_path with another env."""
    ini = _ini(root)
    path = env_path(root, env, ini)
    if path != env:
        placed_envs(root, ini)
    return os.path.join(root, BIN_DIR, variant or variant_of_env(root, env, ini), *path.split("/"))


def version_dir(root, env, version, variant=None):
    """bin/<variant>/<env>/<version> under project `root` (not checked for existence)."""
    return os.path.join(env_root(root, env, variant), version)


def versions(env_dir):
    """Version directories present in `env_dir` (bin/<variant>/<env>), lowest first; symlinks (current) left out."""
    if not os.path.isdir(env_dir):
        return []
    names = [n for n in os.listdir(env_dir) if is_version(n) and os.path.isdir(os.path.join(env_dir, n))
             and not os.path.islink(os.path.join(env_dir, n))]
    return sorted(names, key=version_key)


def highest_version(env_dir):
    """Highest version present in `env_dir`; None when there is none."""
    found = versions(env_dir)
    return found[-1] if found else None


def current_version(env_dir):
    """Version the `current` link of `env_dir` points to when it is a link to a present version directory; None
    otherwise (missing link, broken link, share without symlinks)."""
    link = os.path.join(env_dir, CURRENT_LINK)
    if not os.path.islink(link):
        return None
    name = os.path.basename(os.path.normpath(os.readlink(link)))
    return name if is_version(name) and os.path.isdir(os.path.join(env_dir, name)) else None


def update_current(env_dir):
    """Points `current` and CURRENT.txt of `env_dir` at the highest version present (never at a lower one written
    later); returns that version or None when there is none. A filesystem without symlinks keeps CURRENT.txt only
    (warning on stderr)."""
    highest = highest_version(env_dir)
    if highest is None:
        return None
    link = os.path.join(env_dir, CURRENT_LINK)
    tmp = link + ".tmp"
    # Replace through a temporary link so a reader never sees `current` missing.
    try:
        if os.path.lexists(tmp):
            os.remove(tmp)
        os.symlink(highest, tmp)
        os.replace(tmp, link)
    except OSError as exc:
        sys.stderr.write("[bin-layout] warning: %s not updated: %s\n" % (link, exc))
    with open(os.path.join(env_dir, CURRENT_TXT), "w", encoding="utf-8", newline="\n") as f:
        f.write(highest + "\n")
    return highest


# Build output retention (codingRules 1.25.0 scripts.md, op. 2026-11-15): an env directory keeps this many newest
# version sets plus the one `current` points to and the versions listed in KEEP_FILE; older sets go after a
# successful build, so a few rollback images stay at hand without the directory growing without bound.
KEEP_VERSIONS = 3
# Optional plain-text file of an env directory: versions known to run on a device (one per line, `#` comments);
# never removed. Written by hand by the operator; no network lookup.
KEEP_FILE = "keep.txt"
# Environment variable: "1" skips the removal for one build (the operator keeps every set).
KEEP_ALL_ENV = "PLATFORM_BIN_KEEP_ALL"
# A removal candidate: plain x.y.z only. A suffixed name (0.6.0-rc1) or any other entry is never touched; a dirty
# build writes its plain version dir and records "-dirty" only in its `commit` file, so no "-dirty" dir is produced.
_PLAIN_VERSION_RE = re.compile(r"^\d+\.\d+\.\d+$")


def versions_to_remove(names, current, protected, keep=KEEP_VERSIONS):
    """Pure retention decision for one env directory: of the entry `names`, the plain x.y.z versions that are neither
    among the `keep` numerically newest, nor `current`, nor in `protected`; returned lowest first."""
    plain = sorted({n for n in names if _PLAIN_VERSION_RE.match(n)}, key=version_key)
    newest = set(plain[-keep:]) if keep > 0 else set()
    return [v for v in plain if v not in newest and v != current and v not in protected]


def read_keep(env_dir):
    """Versions listed in KEEP_FILE of `env_dir` (one per line, text after `#` ignored); empty set when missing."""
    path = os.path.join(env_dir, KEEP_FILE)
    try:
        with open(path, encoding="utf-8") as f:
            lines = f.read().splitlines()
    except FileNotFoundError:
        return set()
    return {ln.split("#", 1)[0].strip() for ln in lines} - {""}


def keep_all(environ=None):
    """True when KEEP_ALL_ENV is "1" in `environ` (default os.environ): retention skipped."""
    return (os.environ if environ is None else environ).get(KEEP_ALL_ENV, "") == "1"


def prune(env_dir, environ=None):
    """Applies the retention rule to `env_dir` after a successful build: removes the version directories
    versions_to_remove() names. Returns (removed paths, warnings); a failed removal is a warning, never raised.
    Nothing is removed when keep_all(environ)."""
    if keep_all(environ) or not os.path.isdir(env_dir):
        return [], []
    try:
        protected = read_keep(env_dir)
    except OSError as exc:
        return [], ["%s unreadable, nothing removed: %s" % (os.path.join(env_dir, KEEP_FILE), exc)]
    removed, warnings = [], []
    for v in versions_to_remove(versions(env_dir), current_version(env_dir), protected):
        path = os.path.join(env_dir, v)
        try:
            shutil.rmtree(path)
            removed.append(path)
        except OSError as exc:
            warnings.append("%s not removed: %s" % (path, exc))
    return removed, warnings


# Archive of the firmware.elf of every built version (op. 2026-11-29): bin/elf/<the set's
# path below bin/>/ holds firmware.elf and its `commit`, outside the retention, so a core dump of any version that ran
# on a device can still be decoded after its set is gone. Never pruned; a version rebuilt from another commit (its set
# was removed by the retention first) keeps the first ELF.
ELF_ARCHIVE_DIR = "elf"
ELF_NAME = "firmware.elf"


def elf_archive_dir(root, out_dir):
    """Archive directory of the version set `out_dir` (below `root`/bin/): `root`/bin/elf/<its path below bin/>."""
    rel = os.path.relpath(out_dir, os.path.join(root, BIN_DIR))
    return os.path.join(root, BIN_DIR, ELF_ARCHIVE_DIR, rel)


def archive_elf(root, out_dir):
    """Copies `out_dir`/firmware.elf and its `commit` file into elf_archive_dir() (temp file + rename). Returns
    (archive directory, None), or (None, warning) when the set has no ELF or the archive holds the ELF of another
    commit (kept). OSError propagates."""
    src = os.path.join(out_dir, ELF_NAME)
    if not os.path.isfile(src):
        return None, "%s missing, not archived" % src
    dst_dir = elf_archive_dir(root, out_dir)
    commit = read_commit(out_dir)
    old = read_commit(dst_dir)
    if old is not None and old != commit:
        return None, "%s holds the ELF of commit %s, kept" % (dst_dir, old)
    os.makedirs(dst_dir, exist_ok=True)
    tmp = os.path.join(dst_dir, ELF_NAME + ".tmp")
    shutil.copyfile(src, tmp)
    os.replace(tmp, os.path.join(dst_dir, ELF_NAME))
    if commit is not None:
        write_commit(dst_dir, commit)
    return dst_dir, None


def resolve_version(env_dir, version=None):
    """Version a consumer uses in `env_dir`: `version` when given (must be present), else `current`, else the
    highest present; raises LayoutError when there is none."""
    if version:
        if not os.path.isdir(os.path.join(env_dir, version)):
            raise LayoutError("no set %s in %s" % (version, env_dir))
        return version
    found = current_version(env_dir) or highest_version(env_dir)
    if found is None:
        raise LayoutError("no version set in %s" % env_dir)
    return found


def resolve_set(root, env, version=None):
    """Directory of the set of env `env` a consumer uses (explicit version, current, highest); raises LayoutError."""
    env_dir = env_root(root, env)
    return os.path.join(env_dir, resolve_version(env_dir, version))


def overwrite_allowed(old, new):
    """True when a build of commit `new` may write into a version directory whose `commit` file holds `old` (None:
    no file, a set from before Z-855 that cannot prove another commit). Equal records allow, anything else (another
    sha, dirty vs clean, empty or garbled file) refuses."""
    if old is None:
        return True
    return _COMMIT_RE.match(old) is not None and old == new


def read_commit(out_dir):
    """Stripped content of `out_dir`/commit; None when the file does not exist."""
    path = os.path.join(out_dir, COMMIT_FILE)
    if not os.path.isfile(path):
        return None
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read().strip()


def write_commit(out_dir, commit):
    """Writes `commit` into `out_dir`/commit atomically (temp file + rename)."""
    path = os.path.join(out_dir, COMMIT_FILE)
    with open(path + ".tmp", "w", encoding="utf-8", newline="\n") as f:
        f.write(commit + "\n")
    os.replace(path + ".tmp", path)


def platform_commit(tree=TREE_ROOT):
    """HEAD sha of the shared tree (the tree holding this script); raises LayoutError when git is missing or fails."""
    try:
        return subprocess.run(["git", "-C", tree, "rev-parse", "HEAD"], capture_output=True, text=True,
                              stdin=subprocess.DEVNULL, timeout=30, check=True).stdout.strip()
    except (OSError, subprocess.SubprocessError) as exc:
        raise LayoutError("git failed on the shared tree %s (a foreign owner needs safe.directory): %s"
                          % (tree, exc)) from None


def read_platform_commit(out_dir):
    """Stripped content of `out_dir`/platform_commit; None when the file does not exist."""
    path = os.path.join(out_dir, PLATFORM_COMMIT_FILE)
    if not os.path.isfile(path):
        return None
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read().strip()


def write_platform_commit(out_dir, sha):
    """Writes `sha` into `out_dir`/platform_commit atomically (temp file + rename)."""
    path = os.path.join(out_dir, PLATFORM_COMMIT_FILE)
    with open(path + ".tmp", "w", encoding="utf-8", newline="\n") as f:
        f.write(sha + "\n")
    os.replace(path + ".tmp", path)


def overwrite_problem(out_dir, commit, platform_sha):
    """Message when a build of product `commit` with shared tree `platform_sha` may not write the set `out_dir`; None
    when it may. A set without a platform record has only the rule of overwrite_allowed."""
    old = read_commit(out_dir)
    if not overwrite_allowed(old, commit):
        return "%s holds images of %s, this build is %s; bump the version or remove the dir" % (
            out_dir, old or "(empty)", commit)
    recorded = read_platform_commit(out_dir)
    if recorded is not None and recorded != platform_sha:
        return "%s holds images of platform %s, this build has %s; bump the version or remove the dir" % (
            out_dir, recorded or "(empty)", platform_sha)
    return None


def _git(root, args, timeout=30):
    """Stdout bytes of `git -C root <args>`; raises LayoutError when git is missing or fails."""
    try:
        return subprocess.run(["git", "-C", root] + args, capture_output=True, timeout=timeout,
                              check=True).stdout
    except (OSError, subprocess.SubprocessError) as exc:
        raise LayoutError("git unavailable, cannot record the source commit (exit 2): %s" % exc) from None


def dirty_hash(root):
    """Hex id of the uncommitted state of `root` (DIRTY_HASH_LEN chars), or "" for a clean tree: sha256 over the
    binary diff against HEAD plus path and content of the untracked, not ignored files under SOURCE_DIRS."""
    diff = _git(root, ["diff", "HEAD", "--binary"])
    dirs = [d for d in SOURCE_DIRS if os.path.isdir(os.path.join(root, d))]
    untracked = []
    if dirs:
        out = _git(root, ["ls-files", "--others", "--exclude-standard", "-z", "--"] + dirs)
        untracked = sorted(p for p in out.split(b"\0") if p)
    if not diff and not untracked:
        return ""
    digest = hashlib.sha256(diff)
    for rel in untracked:
        digest.update(b"\0" + rel + b"\0")
        try:
            with open(os.path.join(root, os.fsdecode(rel)), "rb") as f:
                digest.update(f.read())
        except OSError:
            digest.update(b"(unreadable)")
    return digest.hexdigest()[:DIRTY_HASH_LEN]


def source_commit(root):
    """Commit of the tree `root`: HEAD sha, plus "-dirty-<hex>" (dirty_hash) for uncommitted changes or untracked
    source files; raises LayoutError when git is missing or fails."""
    sha = _git(root, ["rev-parse", "HEAD"], timeout=10).decode().strip()
    extra = dirty_hash(root)
    return sha + (DIRTY_SUFFIX + "-" + extra if extra else "")


def all_envs(root):
    """(variant, env, env dir) of every env directory present under bin/<variant>/, sorted by variant, then by
    directory: an env with custom_bin_path under its env name, every other directory under its own name; a directory
    that only holds the custom_bin_path directories of envs (and is no env's own) is left out. Raises LayoutError."""
    ini = _ini(root)
    placed = placed_envs(root, ini)
    holders = {p.split("/")[0] for p in placed} - set(ini.envs())
    found = []
    for variant in VARIANTS:
        base = os.path.join(root, BIN_DIR, variant)
        if not os.path.isdir(base):
            continue
        dirs = [(n, os.path.join(base, n)) for n in os.listdir(base) if n not in holders and n not in placed]
        dirs += [(env, os.path.join(base, *path.split("/"))) for path, env in placed.items()]
        found += [(variant, env, d) for env, d in sorted(dirs, key=lambda x: x[1]) if os.path.isdir(d)]
    return found


def _rel(root, path):
    """`path` relative to project `root` with forward slashes (what the scripts print and pass on)."""
    return os.path.relpath(path, root).replace(os.sep, "/")


def _cli_value(root, argv):
    """Value printed by the command line `argv` (see the file header); raises LayoutError, ValueError on usage."""
    cmd, args = (argv[0], argv[1:]) if argv else ("", [])
    if cmd == "version" and not args:
        return firmware_version(root)
    if cmd in ("variant", "root", "highest") and len(args) == 1:
        if cmd == "variant":
            return variant_of_env(root, args[0])
        env_dir = env_root(root, args[0])
        if cmd == "root":
            return _rel(root, env_dir)
        highest = highest_version(env_dir)
        if highest is None:
            raise LayoutError("no version set in %s" % _rel(root, env_dir))
        return highest
    if cmd == "path" and len(args) == 2:
        return _rel(root, version_dir(root, args[0], args[1]))
    if cmd == "resolve" and len(args) in (1, 3) and (len(args) == 1 or args[1] == "--version"):
        return _rel(root, resolve_set(root, args[0], args[2] if len(args) == 3 else None))
    raise ValueError("usage: bin_layout.py version | variant <env> | root <env> | path <env> <version> | "
                     "resolve <env> [--version V] | highest <env>")


def main(argv):
    """Command line entry; returns 0 with the value printed, 1 when it cannot be resolved, 2 on a usage error."""
    try:
        print(_cli_value(project_paths.PROJECT_DIR, argv))
    except ValueError as exc:
        sys.stderr.write("%s\n" % exc)
        return 2
    except LayoutError as exc:
        sys.stderr.write("bin_layout: %s\n" % exc)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
