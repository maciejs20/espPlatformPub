#!/usr/bin/env python3
# Where a build script finds things: the script's own tree from its file, the product's data from the project
# directory. A script may sit in a shared tree inside the project (platform/scripts/build/), so the project is not
# simply two levels above it. Importing this module also puts <project>/scripts/build on sys.path, so
# `import project_config` works next. Imported by the command line build scripts (PlatformIO extra scripts have no
# __file__ and import project_config first).
#
#   python3 platform/scripts/build/project_paths.py                 prints the project directory (build_all.sh)
#   python3 platform/scripts/build/project_paths.py --pio-product   prints project_config.PIO_PRODUCT, the name of
#       the isolated PlatformIO environment (scripts/lib/pio_env.sh)
#
# Exit code: 0 printed, 2 no project found.

import os
import sys

# The product file that marks a project directory, relative to it.
_MARKER = os.path.join("scripts", "build", "project_config.py")
# Directory of the scripts themselves, and the root of their tree (their fixtures are below test/scripts/).
TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
TOOLS_ROOT = os.path.dirname(os.path.dirname(TOOLS_DIR))


def find_project_dir(start, environ=None):
    """The project directory: the variable PROJECT_DIR of `environ` (os.environ when None) when set, else the nearest
    directory from `start` upward that holds scripts/build/project_config.py; None when there is none."""
    given = (os.environ if environ is None else environ).get("PROJECT_DIR")
    if given:
        return os.path.abspath(given)
    path = os.path.abspath(start)
    while not os.path.isfile(os.path.join(path, _MARKER)):
        parent = os.path.dirname(path)
        if parent == path:
            return None
        path = parent
    return path


# The fixture product of the shared tree: the project of a run with PLATFORM_FIXTURE=1 and of the shared tree alone
# (no product above it). Its data has its own directory because the tree's root also holds the scripts themselves.
FIXTURE = os.environ.get("PLATFORM_FIXTURE") == "1" or (not os.environ.get("PROJECT_DIR")
                                                        and find_project_dir(TOOLS_DIR) is None
                                                        and os.path.isdir(os.path.join(TOOLS_ROOT, "fixture")))
# The project of this run.
PROJECT_DIR = TOOLS_ROOT if FIXTURE else (find_project_dir(TOOLS_DIR) or os.getcwd())
_PRODUCT_SCRIPTS = (os.path.join(TOOLS_ROOT, "fixture", "scripts", "build") if FIXTURE
                    else os.path.join(PROJECT_DIR, "scripts", "build"))
if _PRODUCT_SCRIPTS not in sys.path:
    sys.path.insert(0, _PRODUCT_SCRIPTS)


def main(argv=None):
    """Prints the project directory, or with --pio-product the product's PIO_PRODUCT; returns the exit code."""
    argv = sys.argv[1:] if argv is None else argv
    if argv == ["--pio-product"]:
        import project_config  # noqa: E402  (found through the sys.path entry above)
        name = getattr(project_config, "PIO_PRODUCT", "")
        if not name:
            sys.stderr.write("project_paths: project_config.PIO_PRODUCT missing\n")
            return 2
        print(name)
        return 0
    if argv:
        sys.stderr.write("usage: project_paths.py [--pio-product]\n")
        return 2
    found = PROJECT_DIR if FIXTURE else find_project_dir(TOOLS_DIR)
    if found is None:
        sys.stderr.write("project_paths: no %s above %s and no PROJECT_DIR\n" % (_MARKER, TOOLS_DIR))
        return 2
    print(found)
    return 0


if __name__ == "__main__":
    sys.exit(main())
