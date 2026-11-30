#!/usr/bin/env python3
# Flashing of every build target (multi-board): USB through the product's own esptool (its PlatformIO core, then PATH;
# esp32-cpp.md section Flash set, scripts.md build isolation) or HTTP
# /api/ota (and /api/ota/assets when the panel's assets differ from the set), from the set copy_bins.py writes to
# bin/<variant>/<env>/<version>/ (platform/scripts/build/bin_layout.py): --version, else the `current` link, else the
# highest
# version present; --dir names a set directory directly. All checks are in flash_lib.py (tested by test_flash.py),
# the device login and upload in device_http.py (tested by test_device_http.py);
# this file runs esptool, reads the device and streams the OTA uploads. Run from the project root.
"""Wgranie firmware panelu na dowolny cel (bin/<lite|full|tfbus>/<env>/<wersja>/).

    flash.py <env> [--version X.Y.Z] --port /dev/ttyUSB0 [--erase-all | --move-storage] [--no-assets] [--baud 921600]
             [--new-board] [--dry-run]
    flash.py <env> [--version X.Y.Z] --ota <host> [--password …] [--force] [--switch] [--no-assets] [--dry-run]
    flash.py --list                                                                    # cele i wersje w bin/

Bez --version wgrywana jest wersja z dowiązania current (najwyższa), a bez niego najwyższa obecna.

Bez --erase-all ustawienia (nvs) i pliki użytkownika (storage) zostają. Gdy nowa tablica przenosi partycję
storage (np. KC868-A8 w 0.5.10), wymagane jest --move-storage: skrypt czyści nową partycję storage, ustawienia
zostają, pliki trzeba przywrócić z kopii. --ota wgrywa też assets.bin, gdy panel ma
inną grafikę niż zestaw (wersja formatu i suma kontrolna z /api/status); --no-assets to pomija. Logowanie OTA
według SCRIPT_AUTH z project_config.py produktu (Basic albo sesja); hasło z --password albo zmiennej, którą tam
podano. --switch zgadza się na zmianę produktu (switch=1).
USB czyta pierwsze 4096 B obrazu z partycji aplikacji, z której urządzenie startuje (według otadata), i odmawia, gdy
jego znacznik wskazuje inną płytkę albo wariant niż zestaw (--new-board to potwierdza); obraz sprzed espPlatform
0.30.0 bez znacznika na początku jest czytany raz w całości; przed zapisem wypisuje env, płytkę i wariant.
--dry-run wypisuje kontrole i dokładne
polecenia, nie łącząc się z urządzeniem. Opcje zapisu (tryb, częstotliwość, rozmiar pamięci) z pierwszego wiersza
flash_args. Kody wyjścia: 0 = wgrane i sprawdzone, 1 = odmowa lub błąd esptool, 2 = błędne argumenty, brak --port,
brak portu albo brak esptool. Komunikaty „Błąd:” idą na stdout, wyjście esptool bez zmian.
"""

import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import device_http  # noqa: E402
import flash_lib  # noqa: E402
from flash_lib import FlashError, SetupError  # noqa: E402

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build"))
import bin_layout  # noqa: E402

CHUNK = 16 * 1024
# Wait for the panel after the firmware restart before the assets upload, and the poll step of that wait [s].
RESTART_WAIT_S = 120
RESTART_POLL_S = 3
# esptool outside the product's PlatformIO core: names on PATH, then the Homebrew place on the operator's Mac (core §3).
ESPTOOL_NAMES = ("esptool", "esptool.py")
ESPTOOL_HOMEBREW = "/opt/homebrew/bin/esptool"


def _parse_args(argv, auth=None):
    """Returns the parsed command line (`auth`: login settings of device_http.auth_config(), read when None);
    argparse exits with status 2 on bad arguments."""
    auth = auth or device_http.auth_config()
    p = argparse.ArgumentParser(description="Wgranie firmware z bin/<lite|full|tfbus>/<env>/<wersja>/ przez USB albo "
                                "/api/ota")
    p.add_argument("env", nargs="?", help="środowisko (np. waveshare-s3-lcd43-n16r8)")
    p.add_argument("--version", help="wersja zestawu (domyślnie current, a bez niego najwyższa)")
    p.add_argument("--list", action="store_true", help="wypisz cele i wersje obecne w bin/")
    p.add_argument("--dir", help="katalog zestawu zamiast bin/<wariant>/<env>/<wersja> (np. skopiowany zestaw)")
    p.add_argument("--port", help="port szeregowy (USB)")
    p.add_argument("--baud", type=int, default=921600)
    p.add_argument("--erase-all", action="store_true", help="skasuj całą pamięć (także nvs i storage)")
    p.add_argument("--new-board", action="store_true",
                   help="USB: zgoda na obraz innej płytki niż ta, której obraz jest na urządzeniu")
    p.add_argument("--move-storage", action="store_true",
                   help="zgoda na przeniesienie partycji storage (jej pliki przepadają, nvs zostaje)")
    p.add_argument("--no-assets", action="store_true", help="bez assets.bin (USB i OTA)")
    p.add_argument("--ota", metavar="HOST", help="adres panelu – wgranie przez /api/ota")
    p.add_argument("--http-port", type=int, default=80)
    p.add_argument("--password", default=os.environ.get(auth["password_env"], ""),
                   help="hasło administratora (domyślnie zmienna %s)" % auth["password_env"])
    p.add_argument("--force", action="store_true", help="OTA: pomiń kontrolę nazwy projektu w obrazie")
    p.add_argument("--switch", action="store_true", help="OTA: zgoda na obraz innego produktu (switch=1)")
    p.add_argument("--timeout", type=float, default=120.0, help="OTA: limit czasu połączenia [s]")
    p.add_argument("--firmware", help="OTA: inny plik obrazu (bez kontroli target.json)")
    p.add_argument("--dry-run", action="store_true", help="tylko kontrole i polecenia, bez urządzenia")
    return p.parse_args(argv)


def list_envs():
    """Prints every version set of bin/<variant>/<env>/ with a target.json (variant/env, version, chip, flash size,
    OTA); "*" marks the set used without --version (current, else the highest)."""
    found = 0
    for variant, env, env_dir in bin_layout.all_envs(os.getcwd()):
        try:
            default = bin_layout.resolve_version(env_dir)
        except bin_layout.LayoutError:
            default = None
        for version in bin_layout.versions(env_dir):
            d = os.path.join(env_dir, version)
            name = "%s/%s" % (variant, env)
            if not os.path.isfile(os.path.join(d, "target.json")):
                continue
            try:
                t = flash_lib.load_target(d)
            except FlashError as e:
                print("  %-38s %-9s %s" % (name, version, e))
                continue
            found += 1
            print("  %-38s %-9s %s %-8s %3d MB  OTA %-3s" % (name, version, "*" if version == default else " ",
                                                             t.get("chip"), int(t.get("flash_bytes", 0)) >> 20,
                                                             "tak" if t.get("ota") else "nie"))
    if not found:
        print("Brak celów w %s/ – skompiluj firmware (build.sh --env <env>)" % bin_layout.BIN_DIR)
    else:
        print("* = wersja wgrywana bez --version")


def resolve_set(env, version=None, directory=None):
    """Directory of the set to flash: `directory` as given, else bin/<variant>/<env>/<version> (version, current,
    highest; bin_layout.resolve_set). Raises FlashError when there is no such set."""
    if directory:
        if version:
            raise FlashError("--dir i --version wykluczają się")
        return directory
    try:
        return bin_layout.resolve_set(os.getcwd(), env, version)
    except bin_layout.LayoutError as e:
        raise FlashError("brak zestawu %s (%s) – skompiluj środowisko albo sprawdź --list" % (env, e)) from None


def _read(path):
    """Returns the bytes of path; raises FlashError when it is missing."""
    try:
        with open(path, "rb") as f:
            return f.read()
    except OSError:
        raise FlashError("brak pliku %s" % path) from None


def _pio_core(environ):
    """Returns the product's PlatformIO core directory: PLATFORMIO_CORE_DIR, else ~/pio-build/<PIO_PRODUCT>/core
    (scripts/lib/pio_env.sh); None when neither is known."""
    core = environ.get("PLATFORMIO_CORE_DIR")
    if core:
        return core
    product = getattr(device_http._project_config(), "PIO_PRODUCT", "")
    return os.path.join(os.path.expanduser("~"), "pio-build", product, "core") if product else None


def _esptool(environ=None):
    """Returns the esptool command prefix: <core>/penv/bin/esptool of the product, else esptool or esptool.py on
    PATH, else the Homebrew esptool; never the IDE's ~/.platformio. Raises SetupError when none exists."""
    environ = os.environ if environ is None else environ
    core = _pio_core(environ)
    if core and os.access(os.path.join(core, "penv", "bin", "esptool"), os.X_OK):
        return [os.path.join(core, "penv", "bin", "esptool")]
    for name in ESPTOOL_NAMES:
        found = shutil.which(name, path=environ.get("PATH"))
        if found:
            return [found]
    if os.access(ESPTOOL_HOMEBREW, os.X_OK):
        return [ESPTOOL_HOMEBREW]
    raise SetupError("brak esptool – zbuduj projekt skryptem (tworzy własne PlatformIO) albo zainstaluj esptool")


def _run(cmd, dry_run, capture=False):
    """Prints cmd; without dry_run runs it. With capture every output line is passed to stdout as it comes and the
    whole text is returned, so a failure has already shown esptool's own message. Raises FlashError on a failure."""
    print("$ " + " ".join(cmd), flush=True)
    if dry_run:
        return ""
    if not capture:
        r = subprocess.run(cmd)
        if r.returncode != 0:
            raise FlashError("esptool zakończył się kodem %d" % r.returncode)
        return ""
    lines = []
    with subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True) as proc:
        for line in proc.stdout:
            lines.append(line)
            print(line, end="", flush=True)
    if proc.returncode != 0:
        raise FlashError("esptool zakończył się kodem %d" % proc.returncode)
    return "".join(lines)


def check_set(env, env_dir):
    """Checks the set: target.json against firmware.bin and partitions.csv. Returns (target, local partitions)."""
    target = flash_lib.load_target(env_dir)
    flash_lib.check_image(target, _read(os.path.join(env_dir, "firmware.bin")))
    print("ok: firmware.bin – %s/%s (%s), wersja %s" % (target["board"], target["variant"], target["chip"],
                                                        target["firmware_version"]))
    csv_sha = hashlib.sha256(_read(os.path.join(env_dir, "partitions.csv"))).hexdigest()
    if csv_sha != target.get("partitions_sha256"):
        raise FlashError("partitions.csv nie pasuje do target.json (%s) – zestaw z różnych kompilacji" % env)
    parts = flash_lib.parse_partitions(_read(os.path.join(env_dir, "partitions.bin")))
    print("ok: tablica partycji (%d partycji)" % len(parts))
    return target, parts


def _images(env_dir, target, parts, with_assets):
    """Returns the write_flash arguments: the options of the first flash_args line, then [offset, path] pairs after
    the offset/asset/nvs checks."""
    options, images = flash_lib.parse_flash_set(_read(os.path.join(env_dir, "flash_args")).decode())
    args = list(options)
    for offset, name in images:
        path = os.path.join(env_dir, name)
        data = _read(path)
        if name == "firmware.bin" and parts.get("app0", parts.get("factory", (0, 0, -1)))[2] != offset:
            raise FlashError("firmware.bin pod 0x%x nie jest na początku partycji aplikacji" % offset)
        if name == "assets.bin":
            if parts.get("assets", (0, 0, -1))[2] != offset:
                raise FlashError("assets.bin pod 0x%x, a partycja assets jest gdzie indziej" % offset)
            expected = _read(os.path.join(env_dir, "assets_version")).decode().strip()
            flash_lib.check_assets(data[:6], expected)
            print("ok: assets.bin (PGAS, wersja %s)" % expected)
            if not with_assets:
                print("bez assets.bin (--no-assets): partycja assets zostaje bez zmian")
                continue
        flash_lib.check_not_protected(offset, len(data), name, parts)
        args += ["0x%x" % offset, path]
    return args


def _check_device_table(esptool, parts, erase_all, move_storage, dry_run):
    """Reads the device partition table and compares it; raises FlashError when nvs moved without --erase-all or
    storage without --erase-all / --move-storage (flash_lib.table_change_plan).  Returns the [(offset, size)] regions
    to erase before the write (the moved storage) and the device table ({} in dry_run, which only prints the
    read command)."""
    fd, tmp = tempfile.mkstemp(suffix=".bin")
    os.close(fd)
    try:
        _run(esptool + ["read_flash", "0x%x" % flash_lib.PARTITION_TABLE_OFFSET,
                        "0x%x" % flash_lib.PARTITION_TABLE_SIZE, tmp], dry_run)
        if dry_run:
            print("(dry-run) porównanie tablicy partycji urządzenia z partitions.bin%s"
                  % (" – przeniesiona partycja storage zostałaby wyczyszczona (--move-storage)" if move_storage
                     else ""))
            return [], {}
        device = flash_lib.parse_partitions(_read(tmp))
    finally:
        os.remove(tmp)
    changes = flash_lib.diff_partitions(device, parts)
    if not changes:
        print("ok: tablica partycji na urządzeniu bez zmian")
        return [], device
    for label, old, new in changes:
        print("  partycja %-9s %s -> %s" % (label, _fmt(old), _fmt(new)))
    regions = flash_lib.table_change_plan(changes, erase_all, move_storage)
    for offset, size in regions:
        print("Uwaga: partycja storage przeniesiona (--move-storage) – czyszczę 0x%x+0x%x, pliki z niej przepadają, "
              "ustawienia (nvs) zostają; pierwszy start formatuje LittleFS" % (offset, size))
    return regions, device


def _fmt(entry):
    """Returns 'offset+size' of a partition entry or '-' when absent."""
    return "-" if entry is None else "0x%x+0x%x" % (entry[2], entry[3])


def _read_device(esptool, offset, size):
    """Reads `size` bytes at `offset` of the device flash through a temporary file; returns the bytes."""
    fd, tmp = tempfile.mkstemp(suffix=".bin")
    os.close(fd)
    try:
        _run(esptool + ["read_flash", "0x%x" % offset, "0x%x" % size, tmp], False)
        return _read(tmp)
    finally:
        os.remove(tmp)


def _device_boot_app(esptool, device):
    """Returns (label, entry) of the app partition the device boots (flash_lib.boot_app after reading its otadata),
    or None without an app partition."""
    otadata = flash_lib.otadata_partition(device)
    data = None
    if otadata is not None and flash_lib.ota_apps(device):
        data = _read_device(esptool, otadata[2], min(flash_lib.OTADATA_SIZE, otadata[3]))
    return flash_lib.boot_app(device, data)


_PLAN_LINES = {
    "marker": "płytka (%s): znacznik w pierwszych %d B obrazu na urządzeniu",
    "none": "płytka (%s): brak obrazu aplikacji na urządzeniu – nie ma czego porównać",
    "full": "płytka (%s): brak znacznika w pierwszych %d B (starsze firmware) – czytam cały obraz",
}


def _check_device_board(esptool, device, target, length, args):
    """Reads the first MARKER_HEAD_BYTES of the app partition the device boots (table `device`, its otadata), and the
    whole image once only for an image without an early marker (flash_lib.board_check_plan); refuses an image of
    another board/variant unless --new-board (flash_lib.board_mismatch, R10-09).  Prints the slot, the path and the
    result."""
    if args.dry_run:
        print("(dry-run) kontrola płytki obrazu na urządzeniu")
        return
    boot = _device_boot_app(esptool, device)
    if boot is None:
        print("Uwaga: brak partycji aplikacji na urządzeniu – płytki nie da się sprawdzić")
        return
    label, app = boot
    image = _read_device(esptool, app[2], min(flash_lib.MARKER_HEAD_BYTES, app[3]))
    plan = flash_lib.board_check_plan(image)
    line = _PLAN_LINES[plan]
    print(line % ((label, flash_lib.MARKER_HEAD_BYTES) if "%d" in line else label))
    if plan == "full":
        image = _read_device(esptool, app[2], min(length, app[3]))
    problem = flash_lib.board_mismatch(target, image)
    if problem and not args.new_board:
        raise FlashError(problem)
    print("Uwaga: %s (potwierdzone)" % problem if problem else "ok: płytka obrazu na urządzeniu")


def flash_usb(env, env_dir, args):
    """USB flash (main has checked that --port is given): port present, set checks, chip/flash size, device
    partition table, optional erase (whole flash, or the moved storage with --move-storage), write_flash -z with the
    write options of flash_args."""
    if not args.dry_run and "://" not in args.port and not os.path.exists(args.port):
        raise SetupError("brak portu %s – sprawdź kabel USB i nazwę portu" % args.port)
    target, parts = check_set(env, env_dir)
    images = _images(env_dir, target, parts, not args.no_assets)
    esptool = _esptool() + ["--chip", target["chip"], "--port", args.port, "--baud", str(args.baud)]
    out = _run(esptool + ["flash_id"], args.dry_run, capture=True)
    if args.dry_run:
        print("(dry-run) kontrola chipu = %s i pamięci >= %d MB" % (target["chip"], int(target["flash_bytes"]) >> 20))
    else:
        chip, size = flash_lib.parse_flash_id(out)
        flash_lib.check_chip(target, chip)
        warning = flash_lib.check_flash_size(target, size, env)
        if warning:
            print("Uwaga: " + warning)
    regions, device = _check_device_table(esptool, parts, args.erase_all, args.move_storage, args.dry_run)
    _check_device_board(esptool, device, target, os.path.getsize(os.path.join(env_dir, "firmware.bin")), args)
    if args.erase_all:
        _run(esptool + ["erase_flash"], args.dry_run)
    for offset, size in regions:
        _run(esptool + ["erase_region", "0x%x" % offset, "0x%x" % size], args.dry_run)
    print("Wgrywam: env %s, płytka %s, wariant %s" % (env, target["board"], target["variant"]))
    _run(esptool + ["write_flash", "-z"] + images, args.dry_run)
    if not args.dry_run:
        print("Gotowe – płytka uruchamia się ponownie.")


def flash_ota(env, env_dir, args, firmware=None):
    """OTA upload of firmware.bin (or firmware) to http://host/api/ota, with assets.bin of the set `env_dir` of env
    `env` before or after it when the panel's assets differ (flash_lib.assets_plan); logs in first and out at the end
    (device_http, the product's SCRIPT_AUTH).  Returns 0 when every upload got HTTP 200, else 1."""
    assets = None
    if firmware is None:
        target, _parts = check_set(env, env_dir)
        flash_lib.check_ota(target)
        firmware = os.path.join(env_dir, "firmware.bin")
        assets = _assets_of_set(env_dir, args)
    if not os.path.isfile(firmware):
        raise FlashError("brak pliku %s" % firmware)
    if os.path.getsize(firmware) == 0:
        raise FlashError("pusty plik %s" % firmware)
    session = device_http.DeviceSession(args.ota, args.http_port, args.password, args.timeout, args.auth)
    if not args.dry_run:
        session.login()
    try:
        return _ota_uploads(session, args, firmware, assets)
    finally:
        session.logout()


def _ota_uploads(session, args, firmware, assets):
    """The uploads of flash_ota() through the logged-in `session`: assets.bin before the firmware when the plan says
    so, the firmware, assets.bin after the restart; returns 0 when every upload got HTTP 200, else 1."""
    plan = "skip"
    if assets is not None:
        plan = _assets_plan(session, args, assets)
        if plan == "before" and _post(session, args, "/api/ota/assets", assets[0]) != 0:
            return 1
    size = os.path.getsize(firmware)
    path = "/api/ota" + flash_lib.ota_query(args.force, args.switch)
    print("OTA: %s (%d B) -> POST http://%s:%d%s%s" % (firmware, size, args.ota, args.http_port, path,
                                                       " (z hasłem)" if args.password else ""))
    if args.dry_run:
        return 0
    if _post(session, args, path, firmware) != 0:
        return 1
    # The restart ends the session on the device: nothing to log out of, and a logout would wait for a device that is
    # starting.
    session.cookie = ""
    print("Urządzenie uruchamia się ponownie z nowym firmware.")
    if plan == "after":
        return _assets_after_restart(session, args, assets)
    return 0


def _assets_of_set(env_dir, args):
    """Returns (path, version, checksum) of the set's assets.bin, or None when the set has none or --no-assets."""
    images = flash_lib.parse_flash_args(_read(os.path.join(env_dir, "flash_args")).decode())
    if "assets.bin" not in [name for _offset, name in images]:
        return None
    if args.no_assets:
        print("bez assets.bin (--no-assets): grafika na panelu zostaje bez zmian")
        return None
    path = os.path.join(env_dir, "assets.bin")
    version, checksum = flash_lib.assets_identity(_read(path))
    print("ok: assets.bin (PGAS, wersja %d, suma %s)" % (version, checksum))
    return path, version, checksum


def _assets_plan(session, args, assets):
    """Reads the panel's assets from /api/status and returns flash_lib.assets_plan(); in dry_run only prints it."""
    if args.dry_run:
        print("(dry-run) GET http://%s:%d/api/status: assets.bin wgrywany przez POST /api/ota/assets, gdy panel ma "
              "inną wersję albo sumę" % (args.ota, args.http_port))
        return "skip"
    plan = flash_lib.assets_plan(_panel_assets(session), assets[1], assets[2])
    print({"skip": "assets.bin: panel ma już tę grafikę – pomijam",
           "before": "assets.bin: inna grafika na panelu – wgrywam przed firmware",
           "after": "assets.bin: obecny firmware panelu jej nie przyjmie – wgrywam po ponownym starcie"}[plan])
    return plan


def _panel_assets(session):
    """Returns the "assets" object of GET /api/status (None without one); raises FlashError when the panel does not
    answer."""
    status, body = session.get("/api/status")
    if status != 200:
        raise FlashError("/api/status odpowiada HTTP %d" % status)
    try:
        return json.loads(body).get("assets")
    except ValueError:
        raise FlashError("/api/status nie zwrócił JSON") from None


def _assets_after_restart(session, args, assets):
    """Waits until the restarted panel answers, decides again and uploads assets.bin when still needed (logged in
    again: the restart ended the session); returns 0 on success, 1 when the panel did not come back, still refuses
    the format or refused the upload."""
    deadline = time.monotonic() + RESTART_WAIT_S
    time.sleep(RESTART_POLL_S)
    panel = None
    while True:
        try:
            panel = _panel_assets(session)
            break
        except FlashError:
            if time.monotonic() >= deadline:
                print("Urządzenie nie wróciło w ciągu %d s – assets.bin nie wgrano" % RESTART_WAIT_S, file=sys.stderr)
                return 1
            time.sleep(RESTART_POLL_S)
    plan = flash_lib.assets_plan(panel, assets[1], assets[2])
    if plan == "skip":
        print("assets.bin: panel ma już tę grafikę")
        return 0
    if plan == "after":
        print("assets.bin: nowy firmware nie przyjmuje tej wersji grafiki – zestaw z różnych kompilacji?",
              file=sys.stderr)
        return 1
    session.login()
    return _post(session, args, "/api/ota/assets", assets[0])


def _post(session, args, path, image):
    """Streams the file `image` to `path` in CHUNK blocks with progress every 10 %; returns 0 on HTTP 200, else 1
    (the device's answer printed, also after a connection reset)."""
    size = os.path.getsize(image)
    if size == 0:
        print("Pusty plik %s" % image, file=sys.stderr)
        return 1
    if path.startswith("/api/ota/assets"):
        print("OTA: %s (%d B) -> POST http://%s:%d%s" % (image, size, args.ota, args.http_port, path))
    started = time.monotonic()
    last_pct = [-10]

    def progress(sent, total):
        """Prints the progress only every 10 % so the console stays readable."""
        if sent * 100 // total >= last_pct[0] + 10:
            last_pct[0] = sent * 100 // total
            print("  %3d%%  %d/%d B" % (last_pct[0], sent, total))

    try:
        status, body = session.post_stream(path, image, CHUNK, progress)
    except FlashError as e:
        print("Błąd połączenia: %s" % e, file=sys.stderr)
        return 1
    if status != 200:
        print("Odrzucone (HTTP %d): %s" % (status, body), file=sys.stderr)
        return 1
    print("OK w %.1f s: %s" % (time.monotonic() - started, body))
    return 0


def main(argv):
    """Entry point; returns the exit code (0 written and verified, 1 refused or esptool failed, 2 bad arguments or a
    setup error). Every "Błąd:" line goes to stdout, next to esptool's output."""
    try:
        auth = device_http.auth_config()
    except FlashError as e:
        print("Błąd: %s" % e)
        return 2
    args = _parse_args(argv, auth)
    args.auth = auth
    if args.list:
        list_envs()
        return 0
    try:
        if args.ota and args.firmware:
            return flash_ota(None, None, args, firmware=args.firmware)
        if not args.env and not args.dir:
            print("Podaj cel (--list wypisuje dostępne)", file=sys.stderr)
            return 2
        if not args.ota and not args.port:
            raise SetupError("podaj --port")
        env_dir = resolve_set(args.env, args.version, args.dir)
        if not os.path.isdir(env_dir):
            raise FlashError("brak katalogu %s – skompiluj środowisko albo sprawdź --list" % env_dir)
        env = args.env or flash_lib.load_target(env_dir).get("env", os.path.basename(os.path.normpath(env_dir)))
        print("zestaw: %s" % env_dir)
        if args.ota:
            return flash_ota(env, env_dir, args)
        flash_usb(env, env_dir, args)
        return 0
    except SetupError as e:
        print("Błąd: %s" % e)
        return 2
    except FlashError as e:
        print("Błąd: %s" % e)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
