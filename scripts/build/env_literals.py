#!/usr/bin/env python3
# Patterns of the operator's environment in text (no image may hold it, op. 2026-11-02): an #include of the gitignored
# app/secrets.h, IPv4 literals of the private ranges of RFC 1918 (10/8, 172.16/12, 192.168/16) and host names of a
# home network (a ".lan." label, or ending in ".lan" / ".local"), absolute machine paths (/mnt/<dir>,
# /home/<user>) and NAS metadata directory names (@eaDir).  internal_ids() finds backlog and decision IDs (Z-nn, L-nn, D-nn, ...);
# it is not part of findings(): only the public scan of scan_release.py asks for it.  Pure functions, Python standard library only; used
# by check_targets.py (sources) and scan_release.py (images), never copied.
#
# Not hits: the configuration AP subnet 192.168.4.x (a fixed fact of the firmware), a range text (an address followed
# by a prefix length "/n"), one-character first labels (code such as s.local), and DNS-SD service names (a label
# starting with "_", e.g. _startup-portal._tcp.local).
#
# Import only; no command line.  Tests: python3 scripts/build/test_env_literals.py

import re

# An #include of the product's gitignored secrets header, in any quoting.
_SECRETS_INCLUDE = re.compile(r'#\s*include\s*[<"]app/secrets\.h[>"]')
# A dotted quad not inside a longer dotted number; the group after it catches a prefix length.
_IPV4 = re.compile(r"(?<![\d.])(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})(?![\d.])(/\d)?")
# A run of host name characters (labels with letters, digits, "-" and "_", separated by dots).
_NAME = re.compile(r"[A-Za-z0-9_.-]+")
# An absolute machine path: a directory below /mnt or a user's home directory.
_ABS_PATH = re.compile(r"/mnt/[A-Za-z0-9_.-]+|/home/[a-z_][a-z0-9_-]*")
# The metadata directory a Synology NAS writes beside shared files.
_NAS_META = re.compile(r"@eaDir")
# An internal backlog, decision or fact ID of the products (Z-, L-, D-, F-, W-, R-, CR-, NL-, NW-, two or more
# digits), not inside a longer word or number.
_INTERNAL_ID = re.compile(r"(?<![A-Za-z0-9-])(Z|L|D|F|W|R|CR|NL|NW)-\d{2,}(?!\d)")
# The third octet of the configuration AP subnet (its address is in docs/contract.md).
_AP_SUBNET = (192, 168, 4)


def is_private(octets):
    """True when the four ints `octets` lie in one of the RFC 1918 ranges."""
    a, b = octets[0], octets[1]
    return a == 10 or (a == 172 and 16 <= b <= 31) or (a == 192 and b == 168)


def private_ips(text):
    """(offset, address) of every private IPv4 literal of `text` that is no range text and not in the AP subnet."""
    found = []
    for m in _IPV4.finditer(text):
        octets = tuple(int(g) for g in m.groups()[:4])
        if m.group(5) or any(o > 255 for o in octets) or not is_private(octets) or octets[:3] == _AP_SUBNET:
            continue
        found.append((m.start(), ".".join(m.groups()[:4])))
    return found


def is_home_host(name):
    """True when `name` (one host name, any case) has a ".lan." label or ends in ".lan" / ".local", has a label before
    that suffix, and is no DNS-SD service name (no label starts with "_"); a one-character first label is a member
    access or a format argument ("s.local" of `s.local` or "%s.local"), not a host."""
    labels = name.lower().strip(".").split(".")
    if len(labels) < 2 or len(labels[0]) < 2 or any(not label or label.startswith("_") for label in labels):
        return False
    return labels[-1] in ("lan", "local") or "lan" in labels[1:-1]


def home_hosts(text):
    """(offset, name) of every home network host name of `text`."""
    return [(m.start(), m.group(0).strip(".")) for m in _NAME.finditer(text) if is_home_host(m.group(0))]


def secrets_includes(text):
    """Offsets of every #include of app/secrets.h in `text`."""
    return [m.start() for m in _SECRETS_INCLUDE.finditer(text)]


def abs_paths(text):
    """(offset, path) of every absolute machine path (/mnt/<dir>, /home/<user>) of `text`."""
    return [(m.start(), m.group(0)) for m in _ABS_PATH.finditer(text)]


def nas_metadata(text):
    """Offsets of every NAS metadata directory name (@eaDir) of `text`."""
    return [m.start() for m in _NAS_META.finditer(text)]


def internal_ids(text):
    """(offset, id) of every internal backlog or decision ID of `text` (e.g. Z-747, CR-12); not part of findings()."""
    return [(m.start(), m.group(0)) for m in _INTERNAL_ID.finditer(text)]


def findings(text):
    """(offset, kind, value) of every pattern of this module in `text`, sorted by offset; kind is one of
    "secrets include", "private address", "home host", "absolute path", "nas metadata"."""
    result = [(o, "secrets include", "app/secrets.h") for o in secrets_includes(text)]
    result += [(o, "private address", v) for o, v in private_ips(text)]
    result += [(o, "home host", v) for o, v in home_hosts(text)]
    result += [(o, "absolute path", v) for o, v in abs_paths(text)]
    result += [(o, "nas metadata", "@eaDir") for o in nas_metadata(text)]
    return sorted(result)
