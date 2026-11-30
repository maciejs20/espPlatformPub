# PlatformIO pre script: neutral source paths in the firmware image.
#
# Without it the compiler writes the absolute paths of the build machine into the objects (__FILE__ in asserts and log
# macros, debug info), so the image carries the project dir, the PlatformIO core dir (with the user name) and the
# build workspace dir; the release scanner (scan_release.py) reports them. The script adds to CCFLAGS (C, C++ and
# preprocessed assembler of every compile unit of the env: product and tree sources, libraries, the Arduino framework
# compiled in the build) one `-ffile-prefix-map=<dir>=<neutral>` and one `-fmacro-prefix-map=<dir>=<neutral>` per
# directory. The directories come from the PlatformIO env at build time, never from a constant. Prebuilt archives
# (the SDK package `.a` files) are not compiled here and keep the paths of their own build.
# Product use: one line `pre:platform/scripts/build/prefix_map.py` in the firmware env's extra_scripts (not in the
# native test env).

import os

# Neutral replacement per PlatformIO directory variable; the order is the order on the command line.
DIR_NAMES = (
    ("PROJECT_DIR", "."),
    ("PROJECT_WORKSPACE_DIR", "build"),
    ("PROJECT_CORE_DIR", "pio"),
)


def prefix_flags(dirs):
    """Compiler flags for the (path, neutral) pairs `dirs`: an empty or repeated path is skipped; longer paths come
    last, because GCC uses the last matching map and a nested dir must win over its parent."""
    seen = set()
    pairs = []
    for path, neutral in dirs:
        norm = os.path.normpath(path) if path else ""
        if not norm or norm in seen:
            continue
        seen.add(norm)
        pairs.append((norm, neutral))
    pairs.sort(key=lambda pair: len(pair[0]))
    flags = []
    for path, neutral in pairs:
        flags.append("-ffile-prefix-map=%s=%s" % (path, neutral))
        flags.append("-fmacro-prefix-map=%s=%s" % (path, neutral))
    return flags


def _scons_main(env):
    """Pre-script body: appends the maps of the env's project, workspace and core dirs to CCFLAGS."""
    dirs = []
    for var, neutral in DIR_NAMES:
        path = env.subst("$" + var)
        dirs.append((path, neutral))
        real = os.path.realpath(path) if path else ""
        dirs.append((real, neutral))
    flags = prefix_flags(dirs)
    env.Append(CCFLAGS=flags)
    print("[prefix_map] %d path maps" % (len(flags) // 2))


try:
    _IMPORT = Import  # noqa: F821 – provided by PlatformIO (SCons) only when run as an extra script
except NameError:
    _IMPORT = None

if _IMPORT is not None:
    _IMPORT("env")
    _scons_main(env)  # noqa: F821
