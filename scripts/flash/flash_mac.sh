#!/bin/bash
# Thin wrapper kept for the macOS flashing habit: USB flash through platform/scripts/flash/flash.py (all checks live
# there).
#
# Usage:   bash platform/scripts/flash/flash_mac.sh <env> --port /dev/cu.xxx [--version X.Y.Z]
#          bash platform/scripts/flash/flash_mac.sh --dir <set dir> --port /dev/cu.xxx
# [--baud N]
#                                          [--no-assets] [--erase-all | --move-storage] [--dry-run]
#   env        env name, required unless --dir names the set (no default: every ESP32-S3 board of one flash size
#              accepts every image, so a default would flash another board's image silently, R10-09); the set is
#              bin/<lite|full|tfbus>/<env>/<version>/, or below the env's custom_bin_path
#              (platform/scripts/build/bin_layout.py).
#   --version  version of the set; without it the version of bin/<variant>/<env>/CURRENT.txt (the highest built),
#              without that file the highest version directory present. CURRENT.txt is read instead of the
#              `current` symlink because the operator flashes from a Mac over a share where symlinks may not work.
#   --dir      names the set directory itself.
# Other options go to flash.py unchanged (help: python3 platform/scripts/flash/flash.py --help). Run from the project
# root. Exit codes: 2 usage (no env and no --dir), else those of flash.py.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
LAYOUT="$SCRIPT_DIR/../build/bin_layout.py"
ENV_NAME=""
# A first argument without a leading dash names the env.
if [ $# -gt 0 ] && [ "${1#-}" = "$1" ]; then
  ENV_NAME="$1"
  shift
fi
# --dir selects the set itself, so no env is passed with it; --version is passed on unchanged.
for arg in "$@"; do
  if [ "$arg" = "--dir" ]; then
    exec python3 "$SCRIPT_DIR/flash.py" "$@"
  fi
  if [ -z "$ENV_NAME" ]; then
    continue
  fi
  if [ "$arg" = "--version" ]; then
    exec python3 "$SCRIPT_DIR/flash.py" "$ENV_NAME" "$@"
  fi
done
if [ -z "$ENV_NAME" ]; then
  sed -n '5,6p' "${BASH_SOURCE[0]}" | sed 's/^# *//' >&2
  echo "flash_mac.sh: podaj środowisko (env) albo --dir" >&2
  exit 2
fi
# No version given: CURRENT.txt of the env directory, else the highest version directory (bin_layout.py).
ENV_ROOT="$(python3 "$LAYOUT" root "$ENV_NAME")"
if [ -f "$ENV_ROOT/CURRENT.txt" ]; then
  VERSION="$(tr -d '[:space:]' < "$ENV_ROOT/CURRENT.txt")"
else
  VERSION="$(python3 "$LAYOUT" highest "$ENV_NAME")"
fi
exec python3 "$SCRIPT_DIR/flash.py" "$ENV_NAME" --version "$VERSION" "$@"
