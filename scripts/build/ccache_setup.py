# PlatformIO pre script and command line tool: compiler cache (ccache) for the firmware builds.
#
# Build: when ccache is found (PATH, then ~/.local/bin, where scripts/dev/install_ccache.sh puts it) and
# CCACHE_DISABLE is not set in the environment, every C, C++ and preprocessed assembler compile of the env (project
# sources, project libraries, LVGL, the Arduino framework) runs through it. PlatformIO cleans every env's build dir
# when a source file is added or removed (project checksum), so without a cache each such change recompiles all
# objects of every env; with it the unchanged objects come from the cache. Without ccache (cloud sessions) the build
# runs unchanged. The wrapper does not change the compiler command line, so the objects and images are the same.
# Command line: `python3 platform/scripts/build/ccache_setup.py stats` prints "<hits> <misses>" of the cache
# (scripts/build/
# build_all.sh takes the difference per env); exit 1 when ccache is missing.
# The constants are the single source of the cache settings for both uses.

import os
import shutil
import subprocess
import sys

# Cache next to the PlatformIO workspace (platformio_local.ini workspace_dir ~/pio-build/...) on the local disk; the
# project tree is on a network share, the cache must not be (op. 2026-10-29, build speed-up).
CACHE_DIR = os.path.expanduser("~/pio-build/ccache")
# One cold build_all of every env stores about 0.2 GB (measured 2026-10-29, docs/architektura.md "Build cache"); 5 GB
# keeps the objects of many source states of both chips before ccache evicts the oldest.
MAX_SIZE = "5G"
# Fallback location of the binary when it is not on PATH (scripts/dev/install_ccache.sh installs it there).
LOCAL_BIN = os.path.expanduser("~/.local/bin/ccache")
# Compile commands of SCons that call the compiler driver: C, C++ and assembler with the C preprocessor (.S). Plain
# assembler (ASCOM, .s, the `as` binary) is not cacheable by ccache.
WRAPPED_COMMANDS = ("CCCOM", "CXXCOM", "ASPPCOM")
# ccache counters summed as hits (--print-stats keys) and the miss counter.
HIT_KEYS = ("direct_cache_hit", "preprocessed_cache_hit")
MISS_KEY = "cache_miss"


def find_ccache(environ=None, which=shutil.which, local_bin=LOCAL_BIN):
    """Path of the ccache binary to use, or None: None when `environ` (default os.environ) sets CCACHE_DISABLE to a
    non-empty value, else PATH first, then `local_bin` when it is an executable file."""
    environ = os.environ if environ is None else environ
    if environ.get("CCACHE_DISABLE"):
        return None
    found = which("ccache")
    if found:
        return found
    if os.path.isfile(local_bin) and os.access(local_bin, os.X_OK):
        return local_bin
    return None


def cache_env():
    """Environment variables of every ccache call (build and stats): cache dir, size limit, the working directory
    left out of the hash (hits survive a cleaned build dir; the cwd is the project dir anyway) and the compiler
    identified by its content (a reinstalled toolchain with a new mtime still hits, a changed one misses)."""
    return {
        "CCACHE_DIR": CACHE_DIR,
        "CCACHE_MAXSIZE": MAX_SIZE,
        "CCACHE_NOHASHDIR": "1",
        "CCACHE_COMPILERCHECK": "content",
    }


def wrapped(command, ccache):
    """SCons command string `command` run through `ccache` (quoted path prefixed); an empty command stays empty."""
    if not command:
        return command
    return '"%s" %s' % (ccache, command)


def parse_stats(text):
    """(hits, misses) from the output of `ccache --print-stats` (tab separated key and value per line); a missing
    counter counts 0, a line that is not "key<TAB>integer" is ignored."""
    values = {}
    for line in text.splitlines():
        parts = line.split("\t")
        if len(parts) == 2 and parts[1].strip().isdigit():
            values[parts[0].strip()] = int(parts[1])
    return sum(values.get(k, 0) for k in HIT_KEYS), values.get(MISS_KEY, 0)


def _scons_main(env):
    """Pre-script body: wraps the compile commands of the env with ccache when it is found; prints the choice."""
    ccache = find_ccache()
    if ccache is None:
        print("[ccache] off (not found or CCACHE_DISABLE set)")
        return
    for name, value in cache_env().items():
        env["ENV"][name] = value
    for name in WRAPPED_COMMANDS:
        env.Replace(**{name: wrapped(env.get(name), ccache)})
    print("[ccache] %s, cache %s (max %s)" % (ccache, CACHE_DIR, MAX_SIZE))


def _cli(argv):
    """`stats`: prints "<hits> <misses>"; exit 0, 1 when ccache is missing or fails, 2 on a usage error."""
    if argv != ["stats"]:
        sys.stderr.write("usage: python3 platform/scripts/build/ccache_setup.py stats\n")
        return 2
    ccache = find_ccache()
    if ccache is None:
        return 1
    try:
        out = subprocess.run([ccache, "--print-stats"], capture_output=True, text=True, timeout=30, check=True,
                             env=dict(os.environ, **cache_env())).stdout
    except (OSError, subprocess.SubprocessError):
        return 1
    print("%d %d" % parse_stats(out))
    return 0


try:
    _IMPORT = Import  # noqa: F821 – provided by PlatformIO (SCons) only when run as an extra script
except NameError:
    _IMPORT = None

if _IMPORT is not None:
    _IMPORT("env")
    _scons_main(env)  # noqa: F821
elif __name__ == "__main__":
    sys.exit(_cli(sys.argv[1:]))
