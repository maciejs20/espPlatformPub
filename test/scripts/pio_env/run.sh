#!/bin/bash
# shellcheck disable=SC2016  # commands passed to run_env expand in the sourcing shell
# Self-test of scripts/lib/pio_env.sh (isolated PlatformIO environment) with a fake python3/pip in a temp HOME:
# core dir default and caller override, missing or invalid product -> exit 2, venv created once, lock busy -> exit 2,
# workspace only with PIO_WORKSPACE=1, failed install -> exit 2.
# Usage: test/scripts/pio_env/run.sh (any directory). Log: none, one line per case and a total.
# Exit codes: 0 all passed; 1 a case failed; 2 flock missing.
set -u

command -v flock > /dev/null || { echo "pio_env: flock not found" >&2; exit 2; }
helper="$(cd "$(dirname "$0")/../../../scripts/lib" && pwd)/pio_env.sh"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
fail=0
total=0

# Fake python3: `-m venv <dir>` creates <dir>/bin/pip, which counts installs in $tmp/installs and creates pio
# (unless FAKE_PIP_FAIL=1).
mkdir -p "$tmp/bin"
cat > "$tmp/bin/python3" << 'EOF'
#!/bin/bash
[ "$1 $2" = "-m venv" ] || exit 1
mkdir -p "$3/bin"
cat > "$3/bin/pip" << 'PIP'
#!/bin/bash
echo "$*" >> "$FAKE_LOG"
[ "${FAKE_PIP_FAIL:-}" = 1 ] && exit 1
printf '#!/bin/sh\n' > "$(dirname "$0")/pio" && chmod +x "$(dirname "$0")/pio"
PIP
chmod +x "$3/bin/pip"
EOF
chmod +x "$tmp/bin/python3"

# Sources the helper in a clean bash with HOME=$tmp/home and the given extra environment, then runs "$1" (a command
# string evaluated after sourcing). Prints its output; exit code of the subshell.
run_env()
{
  local cmd="$1"; shift
  env -i PATH="$tmp/bin:/usr/bin:/bin" HOME="$tmp/home" FAKE_LOG="$tmp/installs" "$@" \
    bash -c "source '$helper'; $cmd" 2>&1
}

# Compares exit code and output of one case.
check()
{
  local name="$1" want_rc="$2" want_out="$3" rc="$4" out="$5"
  total=$((total + 1))
  if [ "$rc" != "$want_rc" ] || [ "$out" != "$want_out" ]; then
    echo "FAIL $name: rc $rc (want $want_rc), output: $out (want: $want_out)"
    fail=1
  else
    echo "ok   $name"
  fi
}

out="$(run_env 'echo "$PLATFORMIO_CORE_DIR $kPio"' PIO_PRODUCT=prod)"; rc=$?
check "core dir default" 0 "$tmp/home/pio-build/prod/core $tmp/home/pio-build/prod/penv/bin/pio" "$rc" "$out"

out="$(run_env 'echo "$PLATFORMIO_CORE_DIR"' PIO_PRODUCT=prod PLATFORMIO_CORE_DIR=/x/core)"; rc=$?
check "core dir caller override" 0 "/x/core" "$rc" "$out"

out="$(run_env 'echo reached')"; rc=$?
check "missing product" 2 "bash: PIO_PRODUCT not set or invalid (expected e.g. PIO_PRODUCT=myproduct)" "$rc" "$out"

out="$(run_env 'echo reached' PIO_PRODUCT=Bad/x)"; rc=$?
check "invalid product" 2 "bash: PIO_PRODUCT not set or invalid (expected e.g. PIO_PRODUCT=myproduct)" "$rc" "$out"

check "venv created once" 0 "install -q platformio==6.1.19" 0 "$(cat "$tmp/installs")"

out="$(run_env 'echo "${PLATFORMIO_WORKSPACE_DIR:-none}"' PIO_PRODUCT=prod)"; rc=$?
check "no workspace by default" 0 "none" "$rc" "$out"

out="$(run_env 'echo "$PLATFORMIO_WORKSPACE_DIR"' PIO_PRODUCT=prod PIO_WORKSPACE=1)"; rc=$?
check "workspace with PIO_WORKSPACE=1" 0 "$tmp/home/pio-build/prod/workspace" "$rc" "$out"

out="$(run_env 'take_lock; echo locked' PIO_PRODUCT=prod)"; rc=$?
check "lock free" 0 "locked" "$rc" "$out"

exec 8> "$tmp/home/pio-build/prod/lock"
flock -n 8
out="$(run_env 'take_lock; echo reached' PIO_PRODUCT=prod)"; rc=$?
check "lock busy" 2 "bash: another PlatformIO run of prod is active" "$rc" "$out"
exec 8>&-

out="$(run_env 'echo reached' PIO_PRODUCT=other FAKE_PIP_FAIL=1)"; rc=$?
other="$tmp/home/pio-build/other"
check "install failure" 2 "bash: PlatformIO 6.1.19 install into $other/penv failed – see $other/penv-install.log" \
  "$rc" "$out"

echo "$total cases, $([ "$fail" = 0 ] && echo 0 || echo some) failed"
exit "$fail"
