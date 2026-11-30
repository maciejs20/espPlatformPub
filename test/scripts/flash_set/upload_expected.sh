#!/bin/sh
# USB flash of this set: env env-x, version 1.2.3 (esp32-cpp.md section Flash set). Every check and the write
# are done by flash.py of the shared tree; this file passes it the set directory, the port and the baud rate.
# Usage: upload.sh --port <dev> [--baud <rate>]
#        upload.sh -h | --help
# Runs from any directory. Log: none - esptool output on stdout.
# Exit codes: 0 written and verified; 1 refused or esptool failed; 2 usage error, python3 or flash.py missing, port
# missing or esptool not found.
set -u

readonly kFlash='../../flash/flash.py'
readonly kDefaultBaud=921600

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
