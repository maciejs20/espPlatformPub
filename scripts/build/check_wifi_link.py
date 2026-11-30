#!/usr/bin/env python3
# Wi-Fi link check of a built image (0.37.2): an env whose board has the feature `wifi` off must not link the Wi-Fi
# driver.  A file built on every board once called the station API outside `if constexpr (board::kFeatures.wifi)`
# (src/net/wifi_trial.cpp, 0.31.0-0.37.1); the global constructor of the Arduino WiFi object kept the whole stack
# (about 370 KB: net80211, pp, wpa_supplicant, phy, WiFi) in an Ethernet-only image.  The check reads the ELF symbol
# table for the markers kMarkers.  Called by build_all.sh for every env; also usable by hand:
#
#   python3 platform/scripts/build/check_wifi_link.py <env> bin/<lite|full|tfbus>/<env>/<version>/firmware.elf
#   python3 platform/scripts/build/check_wifi_link.py --expect-wifi 0|1 <firmware.elf>
#
# The first form reads the env's board features (board_features.py); the second states them.  A board with Wi-Fi is
# only reported (its image links the driver by design).
#
# Exit code 0 when the image matches its board, 1 when a board without Wi-Fi links the driver, 2 on a usage error or
# an unreadable ELF, env or board spec.

import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import project_paths  # noqa: E402  (puts the product's scripts/build on sys.path)
import board_features  # noqa: E402
import check_stack_frames as csf  # noqa: E402  ELF section and string helpers
import project_config  # noqa: E402

# The Arduino WiFi object (WiFi.cpp, its constructor pulls the stack in) and the ESP-IDF driver entry: either one in
# the symbol table means the Wi-Fi driver is linked.
kMarkers = ("WiFi", "esp_wifi_init")
# ELF symbol entry (System V gABI, ELF32): 16 bytes.
kSymSize = 16

kUsage = ("usage: check_wifi_link.py <env> <firmware.elf>\n"
          "       check_wifi_link.py --expect-wifi 0|1 <firmware.elf>")


def symbol_names(data):
    """Returns the set of every named symbol of the ELF image `data`; raises csf.FrameError without a symbol table."""
    secs = csf._sections(data)
    symtab = [s for s in secs if s[0] == csf.kShtSymtab]
    if not symtab:
        raise csf.FrameError("no symbol table")
    _, _, off, size, link = symtab[0]
    stroff = secs[link][2]
    names = set()
    for pos in range(off, off + size, kSymSize):
        name_off, = struct.unpack_from("<I", data, pos)
        if name_off:
            names.add(csf._cstr(data, stroff + name_off))
    return names


def wifi_markers(names):
    """Returns the markers of kMarkers found in `names`, in kMarkers order."""
    return [m for m in kMarkers if m in names]


def env_has_wifi(root, env):
    """True when the board of env `env` of project `root` has the feature `wifi`; raises board_features.SpecError or
    KeyError when the env or its board is unknown."""
    ini = board_features.Ini(root)
    if env not in ini.envs():
        raise KeyError(f"unknown env {env}")
    flags = ini.flags(env)
    board = board_features.flag_value(flags, project_config.BOARD_MACRO)
    if board is None:
        raise KeyError(f"{env}: no -D{project_config.BOARD_MACRO}")
    return bool(board_features.parse_flags(root, board, flags).get("wifi", False))


def check(elf, wifi, label):
    """Checks the image `elf` against `wifi` (the board's feature); prints one line; returns the exit code."""
    with open(elf, "rb") as f:
        found = wifi_markers(symbol_names(f.read()))
    if not wifi and found:
        print(f"FAIL  {label}: board without Wi-Fi links the Wi-Fi driver ({', '.join(found)}) in {elf}")
        return 1
    state = "linked" if found else "not linked"
    print(f"wifi ok: {label} Wi-Fi {'on' if wifi else 'off'}, driver {state}")
    return 0


def main(argv):
    """Parses argv, checks the image; returns the exit code."""
    expect = len(argv) == 3 and argv[0] == "--expect-wifi"
    if not expect and (len(argv) != 2 or argv[0].startswith("-")):
        print(kUsage, file=sys.stderr)
        return 2
    try:
        if expect:
            if argv[1] not in ("0", "1"):
                print(kUsage, file=sys.stderr)
                return 2
            wifi, label = argv[1] == "1", os.path.basename(argv[2])
        else:
            wifi, label = env_has_wifi(project_paths.PROJECT_DIR, argv[0]), argv[0]
        return check(argv[-1], wifi, label)
    except (OSError, KeyError, csf.FrameError, board_features.SpecError, struct.error, ValueError) as e:
        print(f"check_wifi_link: {e}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
