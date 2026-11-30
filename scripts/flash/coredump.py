#!/usr/bin/env python3
# Core dump download and analysis for the operator: reads the coredump partition over USB (esptool, offset taken
# from the device's own partition table) or GET /api/coredump over the network, and decodes it with esp-coredump
# against the firmware.elf of the build set bin/<variant>/<env>/<version>/ (--version, else current, else the
# highest version; flash.resolve_set) or of --dir. Pure checks live in flash_lib.py (tested by test_flash.py).
# Run from the project root; the dump file stays out of git (.gitignore).
"""Pobranie i analiza zrzutu pamięci panelu.
    coredump.py <env> [--version X.Y.Z] --port /dev/ttyACM0 [--out coredump.bin] [--analyze] [--ignore-sha]  # USB
    coredump.py <env> [--version X.Y.Z] --ota <host> [--password …] [--analyze] [--ignore-sha]               # HTTP
    coredump.py <env> [--version X.Y.Z] --analyze-only coredump.bin [--elf firmware.elf] [--ignore-sha]
<env> i --version wskazują zestaw bin/<lite|full|tfbus>/<env>/<wersja>/ (bez --version: current, a bez niego
najwyższa;
--dir <katalog> zamiast nich): z niego chip (target.json) i firmware.elf do analizy – ELF musi być z wersji, która
była w panelu w chwili awarii. --ignore-sha analizuje mimo niezgodnej sumy ELF (np. ELF
przebudowany z tego samego commitu); adresy mogą wtedy wskazywać złe funkcje. Logowanie przez sieć według
SCRIPT_AUTH z project_config.py produktu (jak flash.py).
"""

import argparse
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import device_http  # noqa: E402
import flash  # noqa: E402  (esptool command and the set resolution)
import flash_lib  # noqa: E402
from flash_lib import FlashError  # noqa: E402

PENV = os.path.expanduser("~/.platformio/penv/bin")
# Toolchain gdb (PlatformIO package) of the core the builds use: PLATFORMIO_CORE_DIR of the isolated environment
# (scripts/lib/pio_env.sh) when set, else ~/.platformio.
_PIO_CORE = os.environ.get("PLATFORMIO_CORE_DIR", os.path.expanduser("~/.platformio"))
GDB_DIR = os.path.join(_PIO_CORE, "packages", "tool-xtensa-esp-elf-gdb", "bin")
# Limit of the network download of a dump (a few hundred kB) [s].
OTA_TIMEOUT_S = 60
# Python run by --ignore-sha: esp-coredump with the ELF SHA of the dump forced (argv[1] = the dump's SHA prefix).
_IGNORE_SHA = (
    "import sys\n"
    "import esp_coredump.corefile.loader as L\n"
    "sha = sys.argv.pop(1)\n"
    "class E(L.ElfFile):\n"
    "    def __init__(self, *a, **k):\n"
    "        super().__init__(*a, **k)\n"
    "        self.sha256 = bytes.fromhex((sha + '0' * 64)[:64])\n"
    "L.ElfFile = E\n"
    "from esp_coredump.__main__ import main\n"
    "sys.exit(main())\n"
)


def _parse_args(argv, auth):
    """Command line of the script (Polish help, like flash.py); `auth` = device_http.auth_config()."""
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("env", nargs="?", help="środowisko (np. waveshare-s3-lcd43-n16r8); zestaw: chip i firmware.elf")
    p.add_argument("--version", help="wersja zestawu (domyślnie current, a bez niego najwyższa)")
    p.add_argument("--dir", help="katalog zestawu zamiast bin/<wariant>/<env>/<wersja>")
    src = p.add_mutually_exclusive_group(required=True)
    src.add_argument("--port", help="port USB panelu")
    src.add_argument("--ota", help="adres panelu w sieci (GET /api/coredump)")
    src.add_argument("--analyze-only", metavar="PLIK", help="tylko analiza istniejącego pliku zrzutu")
    p.add_argument("--out", default="coredump.bin", help="plik zrzutu (domyślnie coredump.bin)")
    p.add_argument("--analyze", action="store_true", help="po pobraniu od razu analiza")
    p.add_argument("--elf", help="firmware.elf do analizy (domyślnie firmware.elf zestawu)")
    p.add_argument("--ignore-sha", action="store_true", help="analiza mimo niezgodnej sumy ELF")
    p.add_argument("--password", default=os.environ.get(auth["password_env"], ""),
                   help="hasło administratora (domyślnie zmienna %s)" % auth["password_env"])
    p.add_argument("--http-port", type=int, default=80)
    p.add_argument("--baud", default="921600")
    return p.parse_args(argv)


def read_usb(target, args):
    """Reads the device's partition table, then its coredump partition into args.out (esptool read_flash)."""
    esptool = flash._esptool() + ["--chip", target["chip"], "--port", args.port, "--baud", args.baud]
    with tempfile.TemporaryDirectory() as tmp:
        table = os.path.join(tmp, "table.bin")
        flash._run(esptool + ["read_flash", "0x%x" % flash_lib.PARTITION_TABLE_OFFSET,
                              "0x%x" % flash_lib.PARTITION_TABLE_SIZE, table], False)
        with open(table, "rb") as f:
            offset, size = flash_lib.find_coredump(flash_lib.parse_partitions(f.read()))
    print("partycja coredump: 0x%x, %d B" % (offset, size))
    flash._run(esptool + ["read_flash", "0x%x" % offset, "0x%x" % size, args.out], False)


def read_ota(args):
    """GET /api/coredump into args.out, logged in per the product's SCRIPT_AUTH (device_http); raises FlashError on a
    refusal (404 = no dump stored)."""
    session = device_http.DeviceSession(args.ota, args.http_port, args.password, OTA_TIMEOUT_S, args.auth)
    session.login()
    try:
        status, body = session.get("/api/coredump")
    finally:
        session.logout()
    if status == 404:
        raise FlashError("panel nie ma zapisanego zrzutu pamięci")
    if status != 200:
        raise FlashError("panel odpowiedział %d: %s" % (status, body[:200].decode("utf-8", "replace")))
    with open(args.out, "wb") as f:
        f.write(body)
    print("zapisano %s (%d B)" % (args.out, len(body)))


def analyze(target, dump, elf, ignore_sha):
    """Runs esp-coredump info_corefile; with ignore_sha repeats it with the dump's ELF SHA forced. Returns its code."""
    gdb = os.path.join(GDB_DIR, "xtensa-%s-elf-gdb" % target["chip"])
    if not os.path.isfile(elf):
        raise FlashError("brak %s – bez ELF tej wersji analiza nie poda nazw funkcji" % elf)
    tool = os.path.join(PENV, "esp-coredump")
    if not os.path.isfile(tool):
        raise FlashError("brak %s – zainstaluj esp-coredump w środowisku PlatformIO (pip install esp-coredump)" % tool)
    tail = ["info_corefile", "--core-format", "raw", "--core", dump, "--gdb", gdb, elf]
    r = subprocess.run([tool] + tail, capture_output=True, text=True)
    out = r.stdout + r.stderr
    sha = flash_lib.parse_sha_mismatch(out)
    if sha is not None and ignore_sha:
        print("UWAGA: ELF nie jest z tej kompilacji (zrzut %s) – analiza z wymuszoną sumą" % sha)
        r = subprocess.run([os.path.join(PENV, "python"), "-c", _IGNORE_SHA, sha] + tail, capture_output=True,
                           text=True)
        out = r.stdout + r.stderr
    elif sha is not None:
        print("ELF nie pasuje do zrzutu (suma %s) – podaj właściwy --elf albo użyj --ignore-sha" % sha)
    print(out)
    return r.returncode


def main(argv):
    """Downloads and/or analyses a core dump; returns 0 on success, 1 on a refused step, 2 without a set."""
    try:
        auth = device_http.auth_config()
    except FlashError as e:
        print("BŁĄD: %s" % e, file=sys.stderr)
        return 2
    args = _parse_args(argv, auth)
    args.auth = auth
    if not args.env and not args.dir:
        print("Podaj środowisko albo --dir", file=sys.stderr)
        return 2
    try:
        env_dir = flash.resolve_set(args.env, args.version, args.dir)
        print("zestaw: %s" % env_dir)
        target = flash_lib.load_target(env_dir)
        if args.port:
            read_usb(target, args)
        elif args.ota:
            read_ota(args)
        dump = args.analyze_only or args.out
        if args.analyze or args.analyze_only:
            return analyze(target, dump, args.elf or os.path.join(env_dir, "firmware.elf"), args.ignore_sha)
        return 0
    except FlashError as e:
        print("BŁĄD: %s" % e, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
