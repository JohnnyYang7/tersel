#!/usr/bin/env bash
# Runs the programs in tests/programs in the VM and as native binaries; both must pass every embedded test.
# The programs were written by AI models for benchmark tasks and picked to cover many pairs of operations.
#
# Usage: tools/aot_check.sh <path/to/tersel> [parallel jobs]
set -euo pipefail
export TERSEL="$1"
export BIN_DIR=".aot_check_bin"; rm -rf "$BIN_DIR"; mkdir -p "$BIN_DIR"  # not mktemp: see fmt_roundtrip.sh

check() {
  local f="$1" exe out
  exe="$BIN_DIR/$(basename "$f" .ail)"
  out="$("$TERSEL" test "$f" 2>&1)" || { echo "VM FAIL $f"; echo "$out"; return 1; }
  out="$("$TERSEL" build "$f" "$exe" 2>&1)" || { echo "BUILD FAIL $f"; echo "$out" | head -n 20; return 1; }
  [ -e "$exe.exe" ] && exe="$exe.exe"
  out="$("$exe" 2>&1)" || { echo "AOT FAIL $f"; echo "$out" | head -n 20; return 1; }
  if echo "$out" | grep -q "FAIL"; then echo "AOT FAIL $f"; echo "$out"; return 1; fi
}
export -f check

n="$(ls tests/programs/*.ail | wc -l)"
ls tests/programs/*.ail | xargs -P "${2:-2}" -I{} bash -c 'check "$1"' _ {}
rm -rf "$BIN_DIR"
echo "AOT check: $n programs agree with the VM"
