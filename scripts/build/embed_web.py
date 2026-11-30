Import("env")

# Web pages (directories project_config.WEB_DIRS) built into the firmware, with no file system image:
#  - every .html/.js/.css/.svg/.ico file is gzip compressed (the server sends it with Content-Encoding: gzip, without
#    unpacking),
#  - WEB_ASSETS_HASH is a hash of all files, used as the ETag, so the browser keeps the assets cached and asks only
#    about a change (304 Not Modified),
#  - the references of the HTML pages to the page's style sheets and scripts carry ?v=WEB_ASSETS_HASH
#    (web_files.page_set), for the browser lifetime cfg::kAssetMaxAgeS; the hash is taken before they are written,
#  - "/" is mapped to "/index.html" on the server side.
# Before gzip the HTML, JS and CSS files lose their comments and indentation (web_strip.py, Z-525); the ETag hash is
# taken over the unstripped bytes.
# Output: include/gen/web_assets_gen.h (not in the repository), included only by
# src/web/web_assets.cpp. The file is rewritten only when its content changes.

import gzip
import os
import re
import sys

PROJECT_DIR = env.subst("$PROJECT_DIR")
sys.path.insert(0, os.path.join(PROJECT_DIR, "scripts", "build"))
import project_config  # noqa: E402 (names the shared scripts)
from gen_common import bytes_literal, write_if_changed  # noqa: E402
from web_files import WEB_TYPES, merged_sources, page_files, page_set  # noqa: E402
from web_strip import strip_file  # noqa: E402
import board_features  # noqa: E402
# Page directories, from the product data (project_config.WEB_DIRS).
WEB_DIRS = [os.path.join(PROJECT_DIR, d) for d in project_config.WEB_DIRS]
OUT = os.path.join(PROJECT_DIR, "include", "gen", "web_assets_gen.h")

TYPES = WEB_TYPES


def _ident(name):
    """C identifier of the asset `name` (its path relative to its page directory)."""
    return "WEB_" + re.sub(r"[^A-Za-z0-9]", "_", name).upper()


for _web_dir in WEB_DIRS:
    if not os.path.isdir(_web_dir):
        raise SystemExit("[embed-web] missing directory %s" % _web_dir)

# Subdirectories (e.g. web/js/) go into the firmware too; the address is the path relative to the page directory.  The TF-Bus
# sniffer page web/sniff/ goes only into the env that builds the sniffer (web_files.py; checked by check_targets.py).
# The page scripts of a board feature (web_files.FEATURE_FILES) only in an image with that feature.
_BUILD_FLAGS = board_features.project_flags(env)
_BOARD = board_features.flag_value(_BUILD_FLAGS, project_config.BOARD_MACRO)
_FLAGS = board_features.parse_flags(PROJECT_DIR, _BOARD, _BUILD_FLAGS) if _BOARD else None
try:
    sources = merged_sources({d: page_files(d, TYPES, _BUILD_FLAGS, _FLAGS) for d in WEB_DIRS})
except ValueError as e:
    raise SystemExit("[embed-web] %s" % e)
files = list(sources)
if "index.html" not in files:
    raise SystemExit("[embed-web] missing index.html")

raws = {}
for name in files:
    with open(sources[name], "rb") as f:
        raws[name] = f.read()
assets_hash, embedded = page_set(raws)
parts = [
    "// Wygenerowane przez platform/scripts/build/embed_web.py z katalogu web/ – nie edytować.",
    "#pragma once",
    "#include <cstddef>",
    "#include <cstdint>",
    '#include "web/web_assets.h" // struct web::Asset',
    "",
    "namespace web::gen",
    "{",
]
table = []
total_raw = total_stripped = total_gz = 0
for name in files:
    raw = embedded[name]
    stripped = strip_file(name, raw)
    gz = gzip.compress(stripped, compresslevel=9, mtime=0)
    total_raw += len(raw)
    total_stripped += len(stripped)
    total_gz += len(gz)
    ident = _ident(name)
    parts.append("alignas(4) static const uint8_t %s[] = {\n%s\n};" % (ident, bytes_literal(gz)))
    table.append('  {"/%s", "%s", %s, sizeof(%s)},' % (name, TYPES[os.path.splitext(name)[1].lower()], ident, ident))

parts.append("")
parts.append('static constexpr const char *kAssetsHash = "%s";' % assets_hash)
parts.append("")
parts.append("static const Asset kAssets[] = {")
parts.extend(table)
parts.append("};")
parts.append("static constexpr size_t kAssetsCount = sizeof(kAssets) / sizeof(kAssets[0]);")
parts.append("} // namespace web::gen")
content = "\n".join(parts) + "\n"

write_if_changed(OUT, content)
print("[embed-web] %d files, raw %d B -> stripped %d B -> gz %d B gzip, hash %s"
      % (len(files), total_raw, total_stripped, total_gz, assets_hash))
