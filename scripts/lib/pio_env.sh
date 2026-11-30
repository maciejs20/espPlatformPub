# shellcheck shell=bash
# Isolated PlatformIO environment of a product's build scripts, sourced by them (bash). The IDE extension (VS Code
# PlatformIO) keeps ~/.platformio and its pio to itself: it installs other projects' packages into the shared core and
# upgrades its own pio, which once replaced the Arduino 3.3.8 framework of a running build with an Arduino 2.x one
# (seen 2026-11-15). Every script build therefore runs on its own core, its own pinned pio and a single-run lock.
#
#   PIO_PRODUCT=<product> source platform/scripts/lib/pio_env.sh   (then `take_lock` before a pio run)
#
# Variables read:
#   PIO_PRODUCT           required, product name [a-z0-9-]: home of the environment $HOME/pio-build/<product>
#   PLATFORMIO_CORE_DIR   optional; an explicit value wins over <home>/core
#   PIO_WORKSPACE=1       optional; exports PLATFORMIO_WORKSPACE_DIR=<home>/workspace (otherwise the project's own
#                         workspace_dir stays)
# Sets: kPioHome, kPioVenv, kPio (readonly; the venv pio), PLATFORMIO_CORE_DIR; defines take_lock.
# First use creates the venv <home>/penv with pio (log: <home>/penv-install.log); the first build downloads the
# packages (several GB) into the core.
# Exit codes (of the sourcing script): 2 missing or invalid PIO_PRODUCT, python3/venv missing, pio install failed,
# lock busy (take_lock).

# pio version of the venv: the one in use when the isolation was introduced (2026-11-15, ~/.platformio/penv); pinned
# so an IDE upgrade never changes the build.
readonly kPioVersion="6.1.19"

if ! [[ "${PIO_PRODUCT:-}" =~ ^[a-z0-9][a-z0-9-]*$ ]]; then
  echo "$(basename "$0"): PIO_PRODUCT not set or invalid (expected e.g. PIO_PRODUCT=myproduct)" >&2
  exit 2
fi
readonly kPioHome="$HOME/pio-build/$PIO_PRODUCT"
readonly kPioVenv="$kPioHome/penv"
export PLATFORMIO_CORE_DIR="${PLATFORMIO_CORE_DIR:-$kPioHome/core}"
if [ "${PIO_WORKSPACE:-}" = 1 ]; then
  export PLATFORMIO_WORKSPACE_DIR="$kPioHome/workspace"
fi

# Creates the venv with the pinned pio when it has none; exits 2 when python3, venv or the install fails.
pio_env_install()
{
  [ -x "$kPioVenv/bin/pio" ] && return 0
  local log="$kPioHome/penv-install.log"
  mkdir -p "$kPioHome"
  if ! command -v python3 > /dev/null; then
    echo "$(basename "$0"): python3 not found (needed for the PlatformIO venv)" >&2
    exit 2
  fi
  if ! python3 -m venv "$kPioVenv" > "$log" 2>&1 \
      || ! "$kPioVenv/bin/pip" install -q "platformio==$kPioVersion" >> "$log" 2>&1 \
      || [ ! -x "$kPioVenv/bin/pio" ]; then
    echo "$(basename "$0"): PlatformIO $kPioVersion install into $kPioVenv failed – see $log" >&2
    exit 2
  fi
}

# Takes the lock of this product's environment for the whole script; another run means exit 2. Two runs on one
# build directory corrupt the SCons database (esp32-cpp.md).
take_lock()
{
  mkdir -p "$kPioHome"
  exec 9> "$kPioHome/lock"
  if ! flock -n 9; then
    echo "$(basename "$0"): another PlatformIO run of $PIO_PRODUCT is active" >&2
    exit 2
  fi
}

pio_env_install
# shellcheck disable=SC2034  # used by the sourcing script
readonly kPio="$kPioVenv/bin/pio"
