# Shared helpers of the build scripts (platform/scripts/build/version_info.py, copy_bins.py, embed_web.py,
# check_secrets.py):
# git output, C byte literals, write-if-changed and the firmware version of CHANGELOG.md.
#
# PlatformIO scripts (extra_scripts) have no __file__ and no scripts/ directory in sys.path: they add this module
# with sys.path.insert(PROJECT_DIR/scripts/build).

import os
import re
import subprocess


def git(project_dir, *args):
    """Wynik polecenia git (stdout bez końcowych białych znaków) albo None,
    gdy gita nie ma, katalog nie jest repozytorium lub polecenie zwróciło błąd.
    safe.directory=* – projekt leży na udziale sieciowym (inny właściciel)."""
    try:
        out = subprocess.run(
            ["git", "-c", "safe.directory=*", "-c", "core.fileMode=false", *args],
            cwd=project_dir, capture_output=True, text=True, timeout=20,
        )
        return out.stdout.strip() if out.returncode == 0 else None
    except (OSError, subprocess.SubprocessError):
        return None


def bytes_literal(data):
    """Treść inicjalizatora tablicy C: 24 bajty na wiersz, szesnastkowo."""
    lines = []
    for i in range(0, len(data), 24):
        lines.append("  " + ",".join("0x%02x" % b for b in data[i:i + 24]))
    return ",\n".join(lines)


def write_if_changed(path, content):
    """Zapisuje plik tylko przy zmianie treści – inaczej każdy build
    kompilowałby ponownie pliki, które go dołączają. Zapis przez plik
    tymczasowy i os.replace(): przerwany build (albo druga maszyna czytająca
    projekt z udziału sieciowego) nie zobaczy obciętego nagłówka.
    Zwraca True, gdy plik został przepisany."""
    old = None
    if os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            old = f.read()
    if old == content:
        return False
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="\n") as f:
        f.write(content)
    os.replace(tmp, path)
    return True


def changelog_version(project_dir):
    """Firmware version: the version of the first "## [x.y.z]" header of CHANGELOG.md (project rules).  Stops
    the build (SystemExit) when the file is missing or has no such header, so no image gets a made-up version."""
    path = os.path.join(project_dir, "CHANGELOG.md")
    try:
        with open(path, encoding="utf-8") as f:
            for line in f:
                m = re.match(r"^##\s*\[(\d+\.\d+\.\d+[^\]]*)\]", line)
                if m:
                    return m.group(1)
    except OSError as e:
        raise SystemExit("[version] %s cannot be read: %s" % (path, e)) from None
    raise SystemExit("[version] %s has no \"## [x.y.z]\" header: the firmware version is unknown" % path)
