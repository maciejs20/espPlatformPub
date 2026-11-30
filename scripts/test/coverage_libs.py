#!/usr/bin/env python3
# Per-library coverage table and coverage ratchet of platform/scripts/test/coverage.sh (X-01).
"""Per-library coverage of a gcovr JSON report, and the ratchet against a stored per-library baseline.

    python3 platform/scripts/test/coverage_libs.py --json build/coverage/coverage.json [--ratchet | --update]
            [--baseline <file>]

Always prints the table: library <area>/<lib> (lib/<area>/<lib>), line %, branch %, lines; ascending by line %, then
TOTAL. --ratchet compares every library with the baseline file and fails when its line or branch coverage is below the
stored value (a library new to the baseline passes with a WARN line; one missing from the report gets a WARN line, as
removing a library is no drop). --update raises the stored values to the current ones (never lowers them, adds new
libraries, keeps missing ones) and writes the file atomically. The baseline file defaults to COVERAGE_BASELINE of the
product's project_config.py (relative to the project root); format: JSON {"<area>/<lib>": {"line": 87.5,
"branch": 70.1}}, one decimal.

Exit code: 0 ok, 1 a drop below the baseline, 2 usage error, unreadable report or baseline, no baseline configured.
"""

import argparse
import json
import os
import sys
from collections import defaultdict

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "build"))

# Values are stored with one decimal; the current value is rounded the same way before comparing, so a value equal
# to the stored one never fails on rounding.
kDecimals = 1
kKinds = ("line", "branch")


def pct(hit, total):
    """Percentage of `hit` in `total`; 100 when there is nothing to cover."""
    return 100.0 * hit / total if total else 100.0


def per_library(data):
    """{"<area>/<lib>": [lines, lines hit, branches, branches hit]} from a gcovr JSON document."""
    libs = defaultdict(lambda: [0, 0, 0, 0])
    for f in data["files"]:
        parts = f["file"].split("/")
        if len(parts) < 4:
            continue
        acc = libs["/".join(parts[1:3])]
        for line in f["lines"]:
            if line.get("gcovr/noncode"):
                continue
            acc[0] += 1
            acc[1] += line["count"] > 0
            for b in line.get("branches", []):
                acc[2] += 1
                acc[3] += b["count"] > 0
    return dict(libs)


def percentages(libs):
    """{"<area>/<lib>": {"line": x, "branch": y}} rounded to kDecimals."""
    return {name: {"line": round(pct(v[1], v[0]), kDecimals), "branch": round(pct(v[3], v[2]), kDecimals)}
            for name, v in libs.items()}


def table(libs):
    """The printed table as a list of lines (ascending by line %, then by name), then TOTAL."""
    out = [f"{'library':34} {'line%':>6} {'branch%':>7} {'lines':>6}"]
    for name, (l, lh, b, bh) in sorted(libs.items(), key=lambda kv: (pct(kv[1][1], kv[1][0]), kv[0])):
        out.append(f"{name:34} {pct(lh, l):6.1f} {pct(bh, b):7.1f} {l:6d}")
    t = [sum(v[i] for v in libs.values()) for i in range(4)]
    out.append(f"{'TOTAL':34} {pct(t[1], t[0]):6.1f} {pct(t[3], t[2]):7.1f} {t[0]:6d}")
    return out


def compare(current, baseline):
    """Ratchet result (drops, new, missing); drops as "<lib> <kind> <now> < <stored>", all sorted."""
    drops = []
    for name in sorted(set(current) & set(baseline)):
        for kind in kKinds:
            stored = float(baseline[name].get(kind, 0.0))
            if current[name][kind] < stored:
                drops.append(f"{name} {kind} {current[name][kind]:.1f} < {stored:.1f}")
    return drops, sorted(set(current) - set(baseline)), sorted(set(baseline) - set(current))


def raised(current, baseline):
    """New baseline: per library and kind the higher of stored and current; libraries of both kept, sorted."""
    out = {name: dict(v) for name, v in baseline.items()}
    for name, v in current.items():
        old = out.get(name, {})
        out[name] = {kind: max(v[kind], float(old.get(kind, 0.0))) for kind in kKinds}
    return dict(sorted(out.items()))


def default_baseline():
    """Absolute path of the product's COVERAGE_BASELINE, or None when the product sets none."""
    import project_paths  # noqa: E402 – finds the product (or fixture) project_config
    import project_config  # noqa: E402
    rel = getattr(project_config, "COVERAGE_BASELINE", None)
    return os.path.join(project_paths.PROJECT_DIR, rel) if rel else None


def load_json(path):
    """Parsed JSON of `path` (OSError or ValueError on failure)."""
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def write_atomic(path, doc):
    """Writes `doc` as JSON (sorted keys, indent 2, final newline) to path.tmp, then renames it over `path`."""
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(doc, f, indent=2, sort_keys=True)
        f.write("\n")
    os.replace(tmp, path)


def report(current, baseline):
    """Prints the ratchet lines and the summary; returns the exit code (1 on a drop)."""
    drops, new, missing = compare(current, baseline)
    for d in drops:
        print("FAIL ratchet " + d)
    for name in new:
        print(f"WARN ratchet {name}: not in the baseline (coverage.sh --ratchet-update stores it)")
    for name in missing:
        print(f"WARN ratchet {name}: in the baseline, not in the report")
    print(f"coverage ratchet {'FAIL' if drops else 'PASS'}: {len(current)} libraries, {len(drops)} drops")
    return 1 if drops else 0


def baseline_step(libs, path, update):
    """Runs the ratchet or the update against `path`; returns the exit code."""
    current = percentages(libs)
    exists = os.path.isfile(path)
    if not update and not exists:
        print(f"coverage_libs: baseline {path} not found – create it with coverage.sh --ratchet-update",
              file=sys.stderr)
        return 2
    try:
        stored = load_json(path) if exists else {}
    except (OSError, ValueError) as e:
        print(f"coverage_libs: cannot read baseline {path}: {e}", file=sys.stderr)
        return 2
    if not isinstance(stored, dict) or not all(isinstance(v, dict) for v in stored.values()):
        print(f"coverage_libs: damaged baseline {path}", file=sys.stderr)
        return 2
    if not update:
        return report(current, stored)
    write_atomic(path, raised(current, stored))
    print(f"coverage baseline written: {path}")
    return 0


def main(argv=None):
    """Parses the options, prints the table, runs the ratchet or the update; returns the exit code."""
    ap = argparse.ArgumentParser(description="Per-library coverage table and ratchet")
    ap.add_argument("--json", required=True, help="gcovr JSON report")
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--ratchet", action="store_true", help="fail on a drop below the baseline")
    mode.add_argument("--update", action="store_true", help="raise the baseline to the current values")
    ap.add_argument("--baseline", help="baseline file (default: COVERAGE_BASELINE of project_config.py)")
    args = ap.parse_args(argv)
    try:
        libs = per_library(load_json(args.json))
    except (OSError, ValueError, KeyError, TypeError) as e:
        print(f"coverage_libs: cannot read {args.json}: {e}", file=sys.stderr)
        return 2
    print("\n".join(table(libs)))
    if not (args.ratchet or args.update):
        return 0
    path = args.baseline or default_baseline()
    if not path:
        print("coverage_libs: no baseline – set COVERAGE_BASELINE in project_config.py", file=sys.stderr)
        return 2
    return baseline_step(libs, path, args.update)


if __name__ == "__main__":
    sys.exit(main())
