#!/usr/bin/env python3
# Size of the web page set a product embeds, measured the way embed_web.py builds it: the files of
# project_config.WEB_DIRS (web_files.page_files / merged_sources / page_set), each stripped (web_strip.strip_file)
# and gzip compressed (level 9, mtime 0).  With a firmware image and its partition table it also prints the app
# partition size and the free bytes, and with a baseline gzip size the free bytes projected after the change.
# Run from the product root (or the shared tree alone for its fixture product).
#
# Usage:
#   python3 platform/scripts/build/web_size.py [--off <feature>]... [--image <firmware.bin> --partitions <csv>]
#                                              [--baseline <gz bytes>]
#     --off <feature>     page as an image without that board feature (repeatable, like web_preview.py --off)
#     --image <bin>       firmware image whose size is compared with the app partition (needs --partitions)
#     --partitions <csv>  partition table: the smallest app partition is the limit
#     --baseline <B>      gzip size of the page set before the change: projected free bytes = free + baseline - gz
#
# Output: one summary line per number on stdout; no log file (nothing long is printed).
# Exit codes: 0 printed, 2 usage error, missing file or no app partition, 1 the image does not fit its partition.

import argparse
import gzip
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import project_paths  # noqa: E402
import project_config  # noqa: E402
import web_files  # noqa: E402
from web_strip import strip_file  # noqa: E402

# Extensions embed_web.py embeds (its TYPES keys; only the set matters here).
TYPES = {".html": "", ".js": "", ".css": "", ".svg": "", ".ico": "", ".json": ""}


def page_sizes(web_dirs, off=()):
    """(file count, raw B, stripped B, gzip B) of the page set of `web_dirs` without the features in `off`.
    Raises ValueError when a path is in two directories (web_files.merged_sources)."""
    flags = {feature: feature not in off for feature in web_files.FEATURE_FILES.values()} if off else None
    sources = web_files.merged_sources({d: web_files.page_files(d, TYPES, "", flags) for d in web_dirs})
    raws = {}
    for name, path in sources.items():
        with open(path, "rb") as f:
            raws[name] = f.read()
    _hash, embedded = web_files.page_set(raws)
    raw_b = stripped_b = gz_b = 0
    for name, raw in embedded.items():
        stripped = strip_file(name, raw)
        raw_b += len(raw)
        stripped_b += len(stripped)
        gz_b += len(gzip.compress(stripped, compresslevel=9, mtime=0))
    return len(embedded), raw_b, stripped_b, gz_b


def app_partition_size(csv_path):
    """Size in bytes of the smallest app partition of partition table `csv_path`; None when it has none."""
    sizes = []
    with open(csv_path, encoding="utf-8") as f:
        for line in f:
            cols = [c.strip() for c in line.split("#", 1)[0].split(",")]
            if len(cols) >= 5 and cols[0] and cols[1] == "app":
                sizes.append(int(cols[4], 0))
    return min(sizes) if sizes else None


def parse_args(argv):
    """Parsed options of `argv`; argparse exits with code 2 on a usage error."""
    ap = argparse.ArgumentParser(description="Gzip size of the embedded web page set.")
    ap.add_argument("--off", action="append", default=[], choices=sorted(set(web_files.FEATURE_FILES.values())))
    ap.add_argument("--image")
    ap.add_argument("--partitions")
    ap.add_argument("--baseline", type=int)
    args = ap.parse_args(argv)
    if bool(args.image) != bool(args.partitions):
        ap.error("--image and --partitions go together")
    if args.baseline is not None and not args.image:
        ap.error("--baseline needs --image and --partitions")
    return args


def main(argv=None):
    """Prints the summary lines; returns the exit code."""
    args = parse_args(sys.argv[1:] if argv is None else argv)
    web_dirs = [os.path.join(project_paths.PROJECT_DIR, d) for d in project_config.WEB_DIRS]
    try:
        count, raw_b, stripped_b, gz_b = page_sizes(web_dirs, args.off)
    except (OSError, ValueError) as e:
        print("FAIL page set: %s" % e)
        return 2
    print("page files: %d" % count)
    print("raw: %d B" % raw_b)
    print("stripped: %d B" % stripped_b)
    print("gzip: %d B" % gz_b)
    if not args.image:
        return 0
    for path in (args.image, args.partitions):
        if not os.path.isfile(path):
            print("FAIL missing file: %s" % path)
            return 2
    part = app_partition_size(args.partitions)
    if part is None:
        print("FAIL no app partition in %s" % args.partitions)
        return 2
    free = part - os.path.getsize(args.image)
    print("app partition: %d B" % part)
    print("free: %d B" % free)
    if args.baseline is not None:
        print("projected free: %d B" % (free + args.baseline - gz_b))
    return 0 if free >= 0 else 1


if __name__ == "__main__":
    sys.exit(main())
