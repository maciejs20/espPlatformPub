#!/usr/bin/env python3
# Diff coverage of the changed lib/ lines (90 % line / 80 % branch), called by platform/scripts/test/coverage.sh --diff.
"""Diff coverage: line and branch coverage of the lib/ lines added or changed against a git base.

Called by platform/scripts/test/coverage.sh --diff [<base>] after the native_cov run; can also be run alone on an
existing gcovr JSON report. Rule (project rules, op. 2026-10-19): changed lines >= 90 % line and
>= 80 % branch coverage. Only *.{cpp,h} below project_config.COVERAGE_PREFIXES count (lib/); third-party code
(project_config.VENDOR_PREFIXES), */gen/* and test/ are excluded like in coverage.sh. Non-executable lines (no gcov
record) do not count. A changed .cpp without any coverage data
(never compiled into a native test) is reported as "no data" and fails the check; a header without data
holds only declarations (gcov records no line of it) and is skipped.

Usage: diff_coverage.py --json build/coverage/coverage.json [--base <rev>] [--diff-file <unified diff>]
  --base       git revision to diff against (default: merge-base of HEAD and origin/main)
  --diff-file  read the diff from a file instead of git (used by the self-test)
Exit code: 0 PASS, 1 FAIL, 2 usage or tool error.
"""
import argparse
import json
import os
import re
import subprocess
import sys
from collections import defaultdict

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "build"))
import project_paths  # noqa: E402
import project_config  # noqa: E402

kLineMin = 90.0
kBranchMin = 80.0
kWorstRows = 10
# Repository the gate judges: the project this run belongs to, wherever the script sits.
kRepoRoot = project_paths.PROJECT_DIR
kHunk = re.compile(r"^@@ -\d+(?:,\d+)? \+(\d+)(?:,(\d+))? @@")


def is_counted(path):
    """True for project library sources the rule covers (same exclusions as coverage.sh)."""
    if not path.startswith(project_config.COVERAGE_PREFIXES) or path.startswith(project_config.VENDOR_PREFIXES):
        return False
    if "/gen/" in path or path.startswith("test/") or "/test/" in path:
        return False
    return path.endswith(".cpp") or path.endswith(".h")


def parse_diff(text):
    """Returns {path: set(new line numbers)} of added/changed lines from a -U0 unified diff."""
    changed = defaultdict(set)
    path = None
    for line in text.splitlines():
        if line.startswith("+++ "):
            name = line[4:].strip()
            path = name[2:] if name.startswith("b/") else None
            continue
        m = kHunk.match(line)
        if m and path and is_counted(path):
            start = int(m.group(1))
            count = int(m.group(2)) if m.group(2) is not None else 1
            changed[path].update(range(start, start + count))
    return changed


def git_cmd(*args):
    """Returns the git command line for this repository only.

    In a worktree owned by another user git refuses every command ("dubious ownership"), so
    `--diff` failed with "Could not access 'origin/main'".  The exception is passed per call and
    names only this repository's root, so no global git setting changes and no other repository
    is trusted.
    """
    return ["git", "-c", f"safe.directory={kRepoRoot}", "-C", kRepoRoot, *args]


def git_diff(base):
    """Runs git diff -U0 base for lib/ sources; returns the text or None on a git error."""
    if base is None:
        r = subprocess.run(git_cmd("merge-base", "HEAD", "origin/main"), capture_output=True, text=True)
        if r.returncode != 0:
            print("diff_coverage: no merge-base with origin/main", file=sys.stderr)
            return None
        base = r.stdout.strip()
    pathspec = project_config.COVERAGE_PREFIXES
    r = subprocess.run(git_cmd("diff", "-U0", "--no-color", "--no-ext-diff", base, "--", *pathspec),
                       capture_output=True, text=True)
    if r.returncode != 0:
        print(f"diff_coverage: git diff failed: {r.stderr.strip()}", file=sys.stderr)
        return None
    return r.stdout


def load_lines(json_path):
    """Returns {path: {line: (hit, [branch hit flags])}} merged over duplicate gcovr records."""
    data = json.load(open(json_path))
    files = {}
    for f in data["files"]:
        per = files.setdefault(f["file"], {})
        for rec in f["lines"]:
            if rec.get("gcovr/noncode"):
                continue
            n = rec["line_number"]
            hit, branches = per.get(n, (False, []))
            hit = hit or rec["count"] > 0
            # Template/function duplicates of one line: a branch counts as taken if any copy took it.
            for i, b in enumerate(rec.get("branches", [])):
                if i < len(branches):
                    branches[i] = branches[i] or b["count"] > 0
                else:
                    branches.append(b["count"] > 0)
            per[n] = (hit, branches)
    return files


def pct(hit, total):
    """Percentage with an empty set counted as fully covered."""
    return 100.0 * hit / total if total else 100.0


def measure(changed, cov):
    """Returns rows (path, lines, lines hit, branches, branches hit, has_data) per changed file."""
    rows = []
    for path in sorted(changed):
        per = cov.get(path)
        if per is None:
            if path.endswith(".h"):
                continue  # declarations only: no executable line
            rows.append((path, 0, 0, 0, 0, False))
            continue
        lines = [per[n] for n in changed[path] if n in per]
        if not lines:
            continue  # only non-executable lines changed
        br = [b for _, bs in lines for b in bs]
        rows.append((path, len(lines), sum(h for h, _ in lines), len(br), sum(br), True))
    return rows


def report(rows):
    """Prints the table (worst files first) and the verdict; returns True on PASS."""
    rows.sort(key=lambda r: (r[5], pct(r[2], r[1]), pct(r[4], r[3])))
    print(f"{'changed file':58} {'lines':>5} {'line%':>6} {'br':>5} {'br%':>6}")
    for path, l, lh, b, bh, data in rows:
        if not data:
            print(f"{path:58} {'no data (not in any native test)':>26}")
        else:
            print(f"{path:58} {l:5d} {pct(lh, l):6.1f} {b:5d} {pct(bh, b):6.1f}")
    l, lh, b, bh = (sum(r[i] for r in rows) for i in range(1, 5))
    no_data = sum(1 for r in rows if not r[5])
    ok = pct(lh, l) >= kLineMin and pct(bh, b) >= kBranchMin and no_data == 0
    print(f"{'TOTAL':58} {l:5d} {pct(lh, l):6.1f} {b:5d} {pct(bh, b):6.1f}")
    print(f"diff coverage {'PASS' if ok else 'FAIL'} (min {kLineMin:.0f} % lines, {kBranchMin:.0f} % branches"
          f"{f'; {no_data} file(s) without data' if no_data else ''})")
    return ok


def main():
    """Parses arguments, builds the changed-line set, prints the report; returns the exit code."""
    ap = argparse.ArgumentParser(description="Diff coverage of changed lib/ lines")
    ap.add_argument("--json", required=True)
    ap.add_argument("--base")
    ap.add_argument("--diff-file")
    a = ap.parse_args()
    text = open(a.diff_file).read() if a.diff_file else git_diff(a.base)
    if text is None:
        return 2
    try:
        cov = load_lines(a.json)
    except (OSError, ValueError, KeyError) as e:
        print(f"diff_coverage: cannot read {a.json}: {e}", file=sys.stderr)
        return 2
    rows = measure(parse_diff(text), cov)
    if not rows:
        print("diff coverage PASS (no changed executable lib/ lines)")
        return 0
    return 0 if report(rows) else 1


if __name__ == "__main__":
    sys.exit(main())
