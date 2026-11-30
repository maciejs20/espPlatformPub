#!/usr/bin/env python3
# Cyclomatic complexity gate (lizard, CCN <= 18) of src/, lib/ and the page scripts web/js/, run at the end of
# platform/scripts/build/build_all.sh.
"""Cyclomatic complexity gate of the project code (project rules, lizard).

Runs lizard on src/ and lib/ (without lib/vendor/ and generated */gen/* files) and, since 0.9.29, on the JavaScript
of the page (`<web dir>/js/**/*.js` of every project_config.WEB_DIRS entry: the shared page and the product's),
prints every function above the hard limit CCN 18 as file:line and the number of functions at 15-18 (above the target
14, still accepted). Called once at the end of platform/scripts/build/build_all.sh.

    python3 platform/scripts/build/check_complexity.py

Exit code: 1 when a function is above 18, 0 otherwise; also 0 with a "skipped" line when lizard is not installed
(the cloud session may lack it).
"""

import csv
import io
import os
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import project_paths  # noqa: E402
import project_config  # noqa: E402

# Hard limit and target of the project rules.
kHardLimit = 18
kTarget = 14
# Project directories measured and the paths left out (third-party and generated code).
kRoots = project_config.SOURCE_ROOTS
kExcludes = tuple(p + "*" for p in project_config.VENDOR_PREFIXES) + ("*/gen/*",)


def js_roots(project_dir, web_dirs):
    """The `<web dir>/js` directories (relative to project_dir) that exist, in WEB_DIRS order."""
    return [d + "/js" for d in web_dirs if os.path.isdir(os.path.join(project_dir, d, "js"))]


def roots(project_dir):
    """Every measured root: the source roots, then the page script directories."""
    return list(kRoots) + js_roots(project_dir, getattr(project_config, "WEB_DIRS", ()))


def find_lizard():
    """Path of the lizard executable (PATH or ~/.local/bin), or None when it is not installed."""
    found = shutil.which("lizard")
    if found:
        return found
    local = os.path.expanduser("~/.local/bin/lizard")
    return local if os.access(local, os.X_OK) else None


def measure(lizard, measured):
    """Runs lizard in CSV mode on the `measured` roots (relative to the current directory); returns (file, line, name,
    ccn) per function, None on failure."""
    cmd = [lizard, "--csv"]
    for pattern in kExcludes:
        cmd += ["-x", "./" + pattern]
    cmd += ["./" + root for root in measured]
    proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
    # lizard exits 1 when it reports warnings; only missing output is a failure.
    if not proc.stdout:
        print("check_complexity: lizard failed: " + proc.stderr.strip())
        return None
    rows = []
    # CSV columns: NLOC, CCN, token, PARAM, length, location, file, function, long name, start, end.
    for row in csv.reader(io.StringIO(proc.stdout)):
        if len(row) < 10 or not row[1].isdigit():
            continue
        rows.append((row[6].removeprefix("./"), int(row[9]), row[7], int(row[1])))
    return rows


def main():
    """Prints the functions above the hard limit and the count above the target; returns the exit code."""
    os.chdir(project_paths.PROJECT_DIR)
    lizard = find_lizard()
    if lizard is None:
        print("check_complexity: lizard not installed – skipped")
        return 0
    rows = measure(lizard, roots(project_paths.PROJECT_DIR))
    if rows is None:
        return 1
    over = [r for r in rows if r[3] > kHardLimit]
    warn = sum(1 for r in rows if kTarget < r[3] <= kHardLimit)
    for path, line, name, ccn in over:
        print(f"{path}:{line}: {name} CCN {ccn} > {kHardLimit}")
    status = "FAIL" if over else "OK"
    print(f"check_complexity: {status}  {len(rows)} functions, {len(over)} above {kHardLimit}, "
          f"{warn} at {kTarget + 1}-{kHardLimit}")
    return 1 if over else 0


if __name__ == "__main__":
    sys.exit(main())
