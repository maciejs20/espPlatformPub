#!/usr/bin/env python3
# Thin wrapper kept for its callers (upload_command of the <board>-<variant>-ota envs, docs): uploads one firmware
# file over /api/ota through flash.py, which holds the upload code.
"""Wgranie firmware na panel przez WWW (POST /api/ota) – wrapper flash.py.

    python platform/scripts/flash/ota_upload.py --host <address> --password <hasło> \
        bin/full/waveshare-s3-lcd43-n16r8/current/firmware.bin
Kody wyjścia: 0 = sukces, 1 = błąd połączenia/HTTP, 2 = błędne argumenty.
"""

import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import flash  # noqa: E402


def main(argv):
    """Parses the old options and calls flash.py --ota <host> --firmware <file>; returns its exit code."""
    p = argparse.ArgumentParser(description="Wgranie firmware.bin przez /api/ota")
    p.add_argument("--host", required=True, help="adres IP lub nazwa hosta panelu")
    p.add_argument("--port", default="80")
    p.add_argument("--password", default=None, help="hasło administratora (domyślnie zmienna z SCRIPT_AUTH produktu)")
    p.add_argument("--force", action="store_true", help="pomiń kontrolę nazwy projektu w obrazie")
    p.add_argument("--switch", action="store_true", help="zgoda na obraz innego produktu (switch=1)")
    p.add_argument("--timeout", default="120")
    p.add_argument("firmware", help="ścieżka do firmware.bin")
    a = p.parse_args(argv)
    out = ["--ota", a.host, "--http-port", a.port, "--timeout", a.timeout, "--firmware", a.firmware]
    if a.password is not None:
        out += ["--password", a.password]
    if a.force:
        out.append("--force")
    if a.switch:
        out.append("--switch")
    return flash.main(out)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
