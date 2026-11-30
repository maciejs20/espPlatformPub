# Shared part of the feature table of the multi-board build: the entries of the features every product has (network
# links, USB console) and the functions that read a table. A product's scripts/build/features.py adds its own entries
# to BASE_FEATURES; the entry format is described there. Data and pure functions, no command line; read through
# scripts/build/project_config.py (FEATURES) by board_features.py and check_targets.py.

import re

# The startupPortal switch: its feature entry and the source-flag macro that turns it on (op. 2026-11-02).
STARTUP_PORTAL_ENTRY = "startup_portal"
STARTUP_PORTAL_MACRO = "PLATFORM_STARTUP_PORTAL"

# Base entries: name -> entry (format in the product's features.py).
BASE_FEATURES = {
    "wifi": {
        "requires": ["wifi"],
        # The Wi-Fi station and configuration AP drivers (with the captive portal DNS).  The rest of src/net/ keeps
        # its Wi-Fi calls under `if constexpr (board::kFeatures.wifi)`, so a board without Wi-Fi links no Wi-Fi code.
        "dirs": ["platform/src/net/link/wifi_sta.cpp", "platform/src/net/link/wifi_ap.cpp",
                 "platform/src/net/link/wifi_scan.cpp", "platform/src/net/link/wifi_roam.cpp",
                 "platform/src/net/link/wifi_ap_log.cpp", "platform/src/net/link/wifi_mode.cpp",
                 "platform/src/net/link/wifi_ap_map.cpp", "platform/src/net/link/wifi_ap_stats.cpp",
                 "platform/src/net/link/wifi_stack_diag.cpp"],
        # The AP map library is used only by wifi_ap_map.cpp (0.37.1): gated here, so check_targets.py refuses a header
        # of it in a file every board builds (net.h included it until 0.37.1 and broke a board without Wi-Fi).
        "libs": ["net_ap_map"],
        "planned": set(),
    },
    "ethernet": {
        "requires": ["ethernet"],
        # The part of the Ethernet driver both chip drivers share (events, start retries, poll, PHY register reads).
        "dirs": ["platform/src/net/link/eth_common.cpp"],
        "libs": [],
        "planned": set(),
    },
    "eth_rmii": {
        "requires": ["ethernet"],
        "requires_off": ["eth_spi"],
        # The Ethernet driver of NetKind::EthRmii: the ESP32 EMAC with an RMII PHY.
        "dirs": ["platform/src/net/link/eth_rmii.cpp"],
        "libs": [],
        "planned": set(),
    },
    "eth_spi": {
        "requires": ["ethernet", "eth_spi"],
        # The Ethernet driver of NetKind::EthSpiW5500: a W5500 on SPI2 (operator 2026-10-23, Z-790).
        "dirs": ["platform/src/net/link/eth_w5500.cpp"],
        "libs": [],
        "planned": set(),
    },
    "usb_console": {
        "requires": ["usb_console"],
        # The log console on the native USB-Serial-JTAG port (operator 2026-10-27, Z-792): the driver calls of
        # core/log; core/log.cpp calls them under `if constexpr (board::kConsole == Console::UsbJtag)`.
        "dirs": ["platform/src/core/log_usb.cpp"],
        "libs": [],
        "headers": ["platform/src/core/log_usb.h"],
        "planned": set(),
    },
    STARTUP_PORTAL_ENTRY: {
        "requires": ["build." + STARTUP_PORTAL_MACRO],
        # The startupPortal self-registration (op. 2026-11-02: an image released to the public has it off and its
        # code not compiled in): only a build whose source flags set -DPLATFORM_STARTUP_PORTAL=1 (from the environment
        # of a private build, never a tracked ini file: check_targets.py) builds these files; the code that calls
        # them reads build_switch::kStartupPortal (src/core/build_switch.h) under `if constexpr`.  The library
        # net_portal_reg stays in every build: net/net.h and the products' settings take its types and sizes, and
        # the linker drops its functions when nothing calls them.
        "dirs": ["platform/src/net/startup_portal/startup_portal.cpp", "platform/src/net/startup_portal/portal_dns.cpp",
                 "platform/src/net/startup_portal/portal_http.cpp", "platform/src/net/startup_portal/portal_mdns.cpp",
                 "platform/src/net/startup_portal/portal_task.cpp"],
        "libs": [],
        "headers": ["platform/src/net/startup_portal/startup_portal.h"],
        "planned": set(),
    },
}

# Prefix of a test env switch in `requires`: "build.<MACRO>" is on only when the env's build_flags define -D<MACRO>=1.
BUILD_FLAG_PREFIX = "build."


def build_flag_macros(table):
    """The macros of every "build.<MACRO>" name of the feature table `table`, sorted."""
    return sorted({n[len(BUILD_FLAG_PREFIX):] for e in table.values() for n in names(e)
                   if n.startswith(BUILD_FLAG_PREFIX)})


def names(entry):
    """Every feature or module family name an entry depends on (`requires` and `requires_off`)."""
    return list(entry["requires"]) + list(entry.get("requires_off", []))


def active(entry, flags):
    """True when every name of `requires` is on and every name of `requires_off` is off in `flags` (dict name ->
    bool: the Features fields and the "module_types.<field>" families of a board)."""
    return (all(flags.get(name, False) for name in entry["requires"])
            and not any(flags.get(name, False) for name in entry.get("requires_off", [])))


def excluded(flags, table):
    """(dirs, libs) of the entries of the feature table `table` switched off by `flags`, without planned paths and
    libraries; sorted.  A `libs_any` library is excluded when no entry that lists it under `libs_any` is on."""
    dirs, libs, any_on, any_all = set(), set(), set(), set()
    for entry in table.values():
        shared = [lib for lib in entry.get("libs_any", []) if lib not in entry["planned"]]
        any_all.update(shared)
        if active(entry, flags):
            any_on.update(shared)
            continue
        dirs.update(d for d in entry["dirs"] if d not in entry["planned"])
        libs.update(lib for lib in entry["libs"] if lib not in entry["planned"])
    return sorted(dirs), sorted(libs | (any_all - any_on))


def startup_portal_errors(table, env_flags):
    """Errors of the startupPortal switch (op. 2026-11-02: an image released to the public has the registration off
    and its code not compiled in): the entry STARTUP_PORTAL_ENTRY of the feature table `table` requires exactly
    build.<STARTUP_PORTAL_MACRO>, and no env of a tracked ini file turns it on (`env_flags`: dict env name -> its
    resolved -D flags as text).  A private build turns it on from its own environment (PLATFORMIO_BUILD_SRC_FLAGS),
    which no tracked file holds."""
    entry = table.get(STARTUP_PORTAL_ENTRY)
    if entry is None or entry["requires"] != [BUILD_FLAG_PREFIX + STARTUP_PORTAL_MACRO] or entry.get("requires_off"):
        return ["features.py: entry %s must require exactly build.%s" % (STARTUP_PORTAL_ENTRY, STARTUP_PORTAL_MACRO)]
    pattern = re.compile(r"-D%s(?:=(?!0\b)\S*|\s|$)" % STARTUP_PORTAL_MACRO)
    return ["%s: sets -D%s in a tracked ini file; a public image has the startupPortal registration off "
            "(op. 2026-11-02), a private build sets it from its environment" % (env, STARTUP_PORTAL_MACRO)
            for env, flags in sorted(env_flags.items()) if pattern.search(flags)]
