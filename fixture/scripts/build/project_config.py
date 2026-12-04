# Product data of the build scripts for the fixture product (docs/contract.md, "Product data of the scripts"): the same
# names a real product's scripts/build/project_config.py holds, with paths relative to the root of the shared tree,
# which is the project directory of the fixture.  Read when PLATFORM_FIXTURE=1 or when no product is found above the
# scripts (project_paths.py).

import os
import re
import sys

# Root of the shared tree and its scripts.
_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
SHARED_SCRIPTS_DIR = os.path.join(_ROOT, "scripts", "build")
if SHARED_SCRIPTS_DIR not in sys.path:
    sys.path.insert(0, SHARED_SCRIPTS_DIR)

import features_base  # noqa: E402


def _here(path):
    """A path of the shared feature table as seen from the root of the shared tree."""
    return path.removeprefix("platform/")


# Feature table: only the shared entries, whose paths name the tree as a product sees it (platform/...).
FEATURES = {name: {**entry, "dirs": [_here(d) for d in entry["dirs"]],
                   **({"headers": [_here(h) for h in entry["headers"]]} if "headers" in entry else {})}
            for name, entry in features_base.BASE_FEATURES.items()}

# --- Board specs ---
# Name of the isolated PlatformIO environment $HOME/pio-build/<name> (scripts/lib/pio_env.sh).
PIO_PRODUCT = "espplatform"
BOARDS_DIR = "fixture/src/bsp/boards"
BOARD_MACRO = "FIXTURE_BOARD"
VARIANT_MACRO = "FIXTURE_VARIANT"
ENV_MACRO = "FIXTURE_ENV"
SRC_ONLY_MACROS = (BOARD_MACRO, VARIANT_MACRO)
TYPES_H = os.path.join("fixture", "lib", "board_spec", "src", "board_types.h")
MEMORY_H = TYPES_H
VARIANT_CLASS_ENUM = None
FIRMWARE_CLASSES = ("full",)
BOOL_BLOCKS = {"Features": "kFeatures"}
CLASS_FLAG_PREFIXES = {}
TFBUS_BLOCK = None
TFBUS_TYPES_STRUCT = None
TFBUS_TYPES_MEMBER = None
TFBUS_TYPES_PREFIX = None
RTC_CHIP_ENUM = None
RTC_CHIP_PREFIX = None
SPEC_BLOCKS = {"Limits": ("kLimits_", TYPES_H, False)}
PSRAM_CLASSES = ("full",)
TFBUS_CLASS = None

# --- Source trees ---
SOURCE_ROOTS = ("src", "lib", "fixture/src", "fixture/lib")
LIB_ROOTS = ("lib", "fixture/lib")
INCLUDE_ROOTS = ("src", "fixture/src")
VENDOR_PREFIXES = ("lib/vendor/",)
EXTRA_SRC_FILTER = ("+<../fixture/src/>",)
BOARD_HEADER = "fixture/src/bsp/board.h"
TARGET_DIRS = ("fixture/src/bsp/boards/", "fixture/lib/board_spec/", "lib/core/board_base/")
TARGET_TEST_ALLOWED = {}
PSRAM_CAPS_ALLOWED = {
    "src/core/psram.h": "the block and heap capabilities of the board (psram::kCaps, psram::kHeapCaps)",
    "src/core/psram.cpp": "the PSRAM-first allocation and the PSRAM heap figures",
}
FLASH_MAP_ALLOWED = {
    "src/web/": "httpd task (internal stack) and the server start",
    "src/core/supervisor/ota.cpp": "image check at boot (setup) and confirmation in the app loop",
    "src/core/supervisor/coredump.cpp": "core dump read at boot (setup) and erased from the httpd task",
}
# Fixture files allowed to call the flash driver directly (check_targets.py check_flash_direct), with their context.
FLASH_DIRECT_ALLOWED = {
    "fixture/src/core/board_status.cpp": "flash size read once in setup() (loopTask, internal stack)",
}
TCP_CONNECT_ALLOWED = {}
BOARD_NAME_ALLOWED = {
    "fixture/src/bsp/board.h": "the fixture's only board, chosen here instead of by build flags",
}
# Optional product exceptions of the environment rule (contract section 11, since 0.57.0): check_targets.py
# ENV_LITERAL_ALLOWED ("path:literal" -> why) and scan_release.py RELEASE_PATTERN_ALLOWED ("kind:value" -> why).
# The fixture holds no operator environment, so it sets neither.

# Per-library coverage baseline of coverage.sh --ratchet (relative to the project root; X-01, since 0.9.29).
COVERAGE_BASELINE = "test/coverage_baseline.json"

# --- Web page ---
WEB_DIRS = ("web", "fixture/web")
# Pages the tests of web_strip.py check, with the number of script elements of each.
WEB_STRIP_PAGES = {"index.html": 10}
# Samples the tests of bin_layout.py read: env -> firmware class; (board dir, module variant, class); a variant the
# board does not have.
LAYOUT_SAMPLES = {
    "envs": {"fixture-s3-n16r8": "full"},
    "boards": (("fixture_s3", "n16r8", "full"),),
    "unknown_variant": ("fixture_s3", "n4"),
}
SNIFF_MACRO = None
SNIFF_ENTRY = None
SNIFF_WEB_DIR = "sniff"
WEB_FEATURE_FILES = {}
PREVIEW_FIXTURES_DIR = "fixture/test/web/fixtures"
PREVIEW_PASSWORD = "mock"

# --- Build flags per source ---
JSON_OS_SOURCES = frozenset()
STACK_FRAME_CHECKED = re.compile(r"^fixture/src/")

# --- Steps only this product has ---
SDK_VARIANT_SOURCES = ("platformio.ini|esp32s3_base|board_build.arduino.memory_type|qio_opi",)


def asset_builder():
    """The fixture has no asset image."""
    return None


def extra_target_errors(root):
    """The fixture has no target checks of its own."""
    return []


def preview_product():
    """The fixture's routes of the preview server."""
    sys.path.insert(0, os.path.join(_ROOT, "fixture", "scripts", "web"))
    import preview_routes
    return preview_routes


# --- Operator scripts ---
# Login of flash.py --ota and coredump.py --ota (scripts/flash/device_http.py): the fixture uses the session style with
# every key, as the shape a session product copies; a Basic product sets only "style", "user" and "password_env".
SCRIPT_AUTH = {
    "style": "session",
    "user": "admin",
    "password_env": "FIXTURE_ADMIN_PASSWORD",
    "login_path": "/api/login",
    "logout_path": "/api/logout",
    "password_field": "password",
    "headers": {"X-Requested-With": "fetch"},
}

# --- Version and coverage ---
SOURCE_DIRS = ("src", "lib", "web", "fixture")
SOURCE_FILES = ("CHANGELOG.md", "platformio.ini")
COVERAGE_PREFIXES = ("lib/",)

# --- Symbol check ---
# Forbidden symbols of a linked image: (spec flag that must be off, what is left out, regex).  The flags are the
# fixture's own switched-off features, with made-up driver names as the shape of a product's rules.
SYMBOL_RULES = (
    ("mqtt_tls", "TLS client", re.compile(r"^(tlsc_|tlscL_|tlscopen_)|tlsc_State")),
    ("rtc", "RTC driver", re.compile(r"^_?rtcdrv_")),
    ("usb_console", "USB console",
     re.compile(r"^_Z(N|ZN|TVN|TIN)K?\d+(alpha|modules|driver_model|sensors_model)"
                r"|s_alpha_last|3app12_GLOBAL__N_17s_startE")),
    ("wifi", "Wi-Fi client", re.compile(r"^_Z(N|ZN|TVN|TIN)K?\d+(wifi_model|net_broker)")),
)
# Self-test fixtures of the rules, and its rule cases on the names of that firmware.map: (spec flags, expected errors).
SYMBOL_FIXTURE_DIR = "fixture/test/scripts/check_symbols"
SYMBOL_RULE_CASES = (
    ({"mqtt_tls": True, "rtc": True, "usb_console": True, "wifi": True}, []),
    ({"mqtt_tls": False, "rtc": True, "usb_console": True, "wifi": True},
     ["5 TLS client symbol(s) linked without the mqtt_tls feature: _ZN3abc4bindEP9tlsc_State, tlscL_checkinteger, "
      "tlsc_pushnil, tlsc_settop, tlscopen_base"]),
    ({"mqtt_tls": True, "rtc": False, "usb_console": True, "wifi": True},
     ["2 RTC driver symbol(s) linked without the rtc feature: _rtcdrv_area_intersect, rtcdrv_obj_create"]),
)

if __name__ == "__main__":
    print("\n".join(SDK_VARIANT_SOURCES))
