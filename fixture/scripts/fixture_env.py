# PlatformIO pre script, first in the fixture env: the shared build scripts read the product's project_config.py, which
# for the fixture lives in fixture/scripts/build/.  Loading it here keeps it in sys.modules for every later script.
Import("env")  # noqa: F821
import os  # noqa: E402
import sys  # noqa: E402

PROJECT_DIR = env.subst("$PROJECT_DIR")  # noqa: F821
os.environ["PLATFORM_FIXTURE"] = "1"
sys.path.insert(0, os.path.join(PROJECT_DIR, "fixture", "scripts", "build"))
sys.path.insert(0, os.path.join(PROJECT_DIR, "scripts", "build"))
import project_config  # noqa: E402,F401
