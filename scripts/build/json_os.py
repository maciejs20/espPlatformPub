# PlatformIO pre script (board images): build the JSON-heavy src/web translation units with -Os (Z-526).
#
# The prebuilt S3 "high_perf" SDK uses CONFIG_COMPILER_OPTIMIZATION_PERF, so project code compiles at -O2 and every
# ArduinoJson access (obj["k"] = v, v["k"].as<T>()) is inlined (findKey, allocSlot, doSet): about 400-500 B per
# access. In the JSON-only web handlers below that inlining dominates the object size while the files are off the hot
# path, so size matters more than speed there. This build middleware appends -Os to the compile flags of exactly
# these files (the last -O on the command line wins), rebuilding only the matching nodes.
#
# Scope note (Z-526): only src/web files are listed here. The other JSON-only candidates are left at the SDK -O2 on
# purpose:
#   - the lib/<area>/*_model libraries (bus_config.cpp, board_config.cpp, esp32_config.cpp, onewire_config.cpp,
#     mqtt_config.cpp, modbus_config.cpp) are NOT JSON-only - the same libraries also hold algorithm code (debounce,
#     threshold, reading_average, mqtt_payload, modbus_runtime, ...), so a library-wide "build.flags": "-Os" in
#     library.json would pessimize that code too;
#   - the src/plugins/*_files.cpp parsers are already compiled under platform/scripts/build/stack_frame_check.py's build
#     middleware (frame-size guard, Z-189). PlatformIO chains middlewares and keeps only the first builder issued for
#     a target, so a second env.Object here cannot add -Os without either dropping that frame guard or mutating SCons
#     internals; they are left at -O2.
# The src/web list alone saves far more than the review estimate (measured, see CHANGELOG), so the optional shared
# read_doc() helper (task step 3) is not needed.
#
# Not applied to Lua, LVGL, the RGB/display path (e.g. src/web/api_screen.cpp, which streams the screen), the
# TF-Bus/UDP protocol code or ISR code: those stay at the SDK -O2.
#
# To add a file: put its project-relative path (forward slashes) in kJsonOs below, and keep it off the paths that
# stack_frame_check.py matches (src/plugins/, lib/<area>/*_model/). Registered in extra_scripts of [chip_common] in
# platformio.ini, so it applies to every board env.

import os
import sys

Import("env")  # noqa: F821 – provided by PlatformIO (SCons)

# Flag that forces size optimisation; appended so it overrides the SDK's -O2 (GCC: the last -O wins).
kFlag = "-Os"

# JSON-only src/web translation units built with -Os (project-relative paths, forward slashes). None of these is on
# a path that stack_frame_check.py matches, so each arrives at this middleware as the raw source File with no other
# per-target flag override. A file absent from a board build (feature gated by lib_ignore) is simply never matched.
PROJECT_DIR = env.subst("$PROJECT_DIR")  # noqa: F821
sys.path.insert(0, os.path.join(PROJECT_DIR, "scripts", "build"))
import project_config  # noqa: E402

kJsonOs = project_config.JSON_OS_SOURCES


def _with_size_opt(env, node):
    """Build middleware: a JSON-only src/web source is compiled with -Os appended; every other node is unchanged.

    Called once per source node while PlatformIO collects the build files. PlatformIO chains middlewares, so for a
    file that an earlier middleware (stack_frame_check.py) matched this callback is handed that middleware's object
    node (a NodeList, no srcnode) instead of the source File. None of the listed src/web files is matched by any
    other middleware, so such a node is never one of ours: return it unchanged. For the raw source File of a listed
    file, return one object built with -Os appended to the base CCFLAGS (a fresh list, so the shared construction
    environment is never mutated).
    """
    if not hasattr(node, "srcnode"):
        return node
    path = os.path.relpath(node.srcnode().get_abspath(), PROJECT_DIR).replace(os.sep, "/")
    if path not in kJsonOs:
        return node
    return env.Object(node, CCFLAGS=env["CCFLAGS"] + [kFlag])


env.AddBuildMiddleware(_with_size_opt)  # noqa: F821
