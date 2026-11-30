# Flash set writer of copy_bins.py (esp32-cpp.md section Flash set, docs/contract.md section 1): flash_args with the
# write options line, the per-set upload.sh that runs platform/scripts/flash/flash.py on the set's own directory, the
# operator text FLASH_USB.txt, and the completeness check of a written set. No SCons here, so
# platform/scripts/build/test_flash_set.py and test/scripts/flash_set/run.sh test it with the standard library.
"""Flash set files: flash_args, upload.sh, FLASH_USB.txt and the set check."""

import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "flash"))
import flash_lib  # noqa: E402  (the one flash_args parser)

UPLOAD = "upload.sh"
FLASH_ARGS = "flash_args"
FLASH_USB = "FLASH_USB.txt"
# Default baud rate of upload.sh and of the manual command: flash.py's default, reliable on the USB-serial bridges
# and the native USB of the supported boards.
DEFAULT_BAUD = 921600


class SetError(Exception):
    """A flash set that cannot be written (invalid options, image list or flash.py path)."""


def flash_args_text(options, images):
    """Returns the flash_args text: the options line when options is not empty, then '<offset> <file>' per image."""
    lines = [" ".join(options)] if options else []
    lines += ["%s %s" % (off, name) for off, name in images]
    return "".join(line + "\n" for line in lines)


def upload_sh_text(env, version, flash_py_rel):
    """Returns the text of upload.sh for the set of env/version; flash_py_rel is the path of flash.py relative to the
    set directory. Raises SetError on a path that cannot be quoted safely or is absolute."""
    if os.path.isabs(flash_py_rel) or any(c in flash_py_rel for c in "'\\\n"):
        raise SetError("flash.py path not usable in upload.sh: %r" % flash_py_rel)
    return """#!/bin/sh
# USB flash of this set: env %(env)s, version %(version)s (esp32-cpp.md section Flash set). Every check and the write
# are done by flash.py of the shared tree; this file passes it the set directory, the port and the baud rate.
# Usage: upload.sh --port <dev> [--baud <rate>]
#        upload.sh -h | --help
# Runs from any directory. Log: none - esptool output on stdout.
# Exit codes: 0 written and verified; 1 refused or esptool failed; 2 usage error, python3 or flash.py missing, port
# missing or esptool not found.
set -u

readonly kFlash='%(rel)s'
readonly kDefaultBaud=%(baud)d

# Prints the usage line.
usage() {
  echo "Usage: upload.sh --port <dev> [--baud <rate>]"
}

port=""
baud="$kDefaultBaud"
while [ $# -gt 0 ]; do
  case "$1" in
    --port)
      [ $# -ge 2 ] || { usage >&2; exit 2; }
      port="$2"
      shift 2
      ;;
    --baud)
      [ $# -ge 2 ] || { usage >&2; exit 2; }
      case "$2" in
        '' | *[!0-9]*) usage >&2; exit 2 ;;
      esac
      baud="$2"
      shift 2
      ;;
    -h | --help)
      usage
      exit 0
      ;;
    *)
      usage >&2
      exit 2
      ;;
  esac
done
[ -n "$port" ] || { echo "upload.sh: podaj --port" >&2; usage >&2; exit 2; }
dir="$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)" || exit 2
command -v python3 > /dev/null || { echo "upload.sh: brak python3" >&2; exit 2; }
[ -f "$dir/$kFlash" ] || { echo "upload.sh: brak $dir/$kFlash" >&2; exit 2; }
exec python3 -u "$dir/$kFlash" --dir "$dir" --port "$port" --baud "$baud"
""" % {"env": env, "version": version, "rel": flash_py_rel, "baud": DEFAULT_BAUD}


def flash_usb_text(rel, chip, options, images, flash_cmd, with_assets, note):
    """Returns the Polish operator text FLASH_USB.txt of the set in rel (relative to the project): the board note
    first, upload.sh, the flash_mac.sh line, the manual esptool command; the assets paragraph only with_assets.
    options and images are only checked here: the manual command reads them from flash_args."""
    flash_lib.parse_flash_set(flash_args_text(options, images))
    parts = [note.strip() + "\n\n"] if note and note.strip() else []
    parts.append(
        "Wgranie przez USB (zestaw %s/) – wymagane przy zmianie tablicy partycji albo bootloadera; OTA wymienia\n"
        "tylko firmware.bin.\n\n"
        "Zalecane (z dowolnego katalogu):\n"
        "  %s/upload.sh --port <PORT> [--baud %d]\n"
        "  sprawdza zestaw, chip, pamięć, tablicę partycji i płytkę obrazu na urządzeniu, potem wgrywa obrazy\n"
        "  z flash_args z opcjami zapisu z jego pierwszego wiersza; kod 0 = wgrane i sprawdzone, 1 = odmowa lub błąd\n"
        "  esptool, 2 = błędne argumenty, brak portu albo esptool.\n\n"
        "macOS (z katalogu projektu): %s --port <PORT>\n\n"
        "Ręcznie (z katalogu zestawu, bez kontroli):\n"
        "  esptool --chip %s --port <PORT> --baud %d write_flash -z @flash_args\n\n"
        % (rel, rel, DEFAULT_BAUD, flash_cmd, chip, DEFAULT_BAUD))
    if with_assets:
        parts.append(
            "assets.bin idzie na partycję assets (wersja formatu w assets_version); --no-assets pomija go, gdy\n"
            "partycja assets ma już obraz tej samej wersji.\n\n")
    parts.append(
        "Samo write_flash (bez erase-flash) zachowuje ustawienia i pliki użytkownika. Nie używaj erase-flash –\n"
        "kasuje także ustawienia i pliki użytkownika.\n")
    return "".join(parts)


def write_file(path, text, mode=0o644):
    """Writes text to path through a temporary file and a rename, with the given mode (LF line ends)."""
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    os.chmod(tmp, mode)
    os.replace(tmp, path)


def write_flash_set(out_dir, options, images, flash_py, env, version):
    """Writes flash_args and upload.sh (mode 0755) of the set in out_dir; flash_py is the absolute path of the shared
    flash.py, referenced relative to out_dir. Raises SetError when the text would not parse back."""
    text = flash_args_text(options, images)
    try:
        flash_lib.parse_flash_set(text)
    except flash_lib.FlashError as exc:
        raise SetError("flash_args: %s" % exc) from None
    upload = upload_sh_text(env, version, os.path.relpath(flash_py, out_dir).replace(os.sep, "/"))
    os.makedirs(out_dir, exist_ok=True)
    write_file(os.path.join(out_dir, FLASH_ARGS), text)
    write_file(os.path.join(out_dir, UPLOAD), upload, 0o755)


def check_set(out_dir):
    """Returns the problems of the set in out_dir (empty = complete): flash_args parses, every listed image exists
    and is not empty, upload.sh is executable."""
    problems = []
    try:
        with open(os.path.join(out_dir, FLASH_ARGS), encoding="utf-8") as f:
            _options, images = flash_lib.parse_flash_set(f.read())
    except OSError:
        problems.append("flash_args missing")
        images = []
    except flash_lib.FlashError as exc:
        problems.append("flash_args: %s" % exc)
        images = []
    for _off, name in images:
        path = os.path.join(out_dir, name)
        if not os.path.isfile(path):
            problems.append("%s missing" % name)
        elif os.path.getsize(path) == 0:
            problems.append("%s empty" % name)
    upload = os.path.join(out_dir, UPLOAD)
    if not (os.path.isfile(upload) and os.access(upload, os.X_OK)):
        problems.append("%s missing or not executable" % UPLOAD)
    return problems
