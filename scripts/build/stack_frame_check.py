# PlatformIO pre script (board images): stack frame limit for the code of the small-stack tasks (Z-189).
#
# 0.1.264 boot-looped with "Stack canary watchpoint triggered (cluio)": mqtt_model::config_defaults() built an
# 8.7 KB temporary Config (`out = Config{}`) on the 6 KB cluio stack. This script compiles the plugin code
# (src/plugins, tasks cluplug and cluio) and the plugin model libraries (lib/<area>/*_model) with
# -Wframe-larger-than=<kFrameLimit>, so a function with a larger frame is a compiler warning, and the project
# build must stay at 0 warnings. Only the board build (GCC for Xtensa): native tests run on x86_64, where frames
# differ. Other code keeps its frames (Lua library, CLU (Lua) task with its own large stack, httpd handlers;
# listed in Z-189).

import os
import sys

Import("env")  # noqa: F821 – provided by PlatformIO (SCons)

# Largest stack frame allowed in the checked code [B].
kFrameLimit = 1024
kFlag = "-Wframe-larger-than=%d" % kFrameLimit

PROJECT_DIR = env.subst("$PROJECT_DIR")  # noqa: F821
sys.path.insert(0, os.path.join(PROJECT_DIR, "scripts", "build"))
import project_config  # noqa: E402

# Sources under these project paths are checked (forward slashes, relative to the project directory).
kChecked = project_config.STACK_FRAME_CHECKED


def _with_frame_limit(env, node):
    """Build middleware: the checked sources get the frame limit flag, every other node is left as it is."""
    path = os.path.relpath(node.srcnode().get_abspath(), PROJECT_DIR).replace(os.sep, "/")
    if not kChecked.match(path):
        return node
    return env.Object(node, CCFLAGS=env["CCFLAGS"] + [kFlag])


env.AddBuildMiddleware(_with_frame_limit)  # noqa: F821
