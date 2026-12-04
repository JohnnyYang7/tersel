#!/usr/bin/env bash
# fmt round-trip gate (v0.7.3)
#
# For every example program, checks that `tersel fmt`:
#   1. produces source that passes `tersel check`,
#   2. is idempotent (fmt of the formatted source is byte-identical),
#   3. preserves meaning: `tersel test` and `tersel run` print the same
#      results before and after formatting (VM-runnable modules only).
#
# Usage: tools/fmt_roundtrip.sh [path/to/tersel] [files...]
#   Defaults: ./tersel (or ./tersel.exe) and examples/*.ail
set -u

TERSEL="${1:-}"
if [ -z "$TERSEL" ]; then
  if [ -x ./tersel ]; then TERSEL=./tersel; else TERSEL=./tersel.exe; fi
fi
shift || true
if [ "$#" -gt 0 ]; then FILES=("$@"); else FILES=(examples/*.ail); fi

# Negative tests (*_reject.ail) are expected to fail `check`: skipped.
# Modules that use extern (AOT-only): fmt + check + idempotence only.
AOT_ONLY="test_v07_ffi.ail"

# A work folder inside the checkout: under MSYS2 with an inherited PATH, mktemp may
# come from another MSYS installation whose /tmp is a different folder.
WORK=".fmtrt_work"
rm -rf "$WORK"; mkdir -p "$WORK"
CLEAN=()
trap 'rm -rf "$WORK" "${CLEAN[@]}"' EXIT
fail=0

# Drop lines that name the source file (e.g. "[CHECK] OK: <path>").
normalize() { grep -v '^\[CHECK\] OK:' | tr -d '\r'; }

for f in "${FILES[@]}"; do
  b="$(basename "$f")"
  case "$b" in *_reject.ail) echo "SKIP  $b (negative test)"; continue;; esac

  # Keep the formatted copy next to the original so `use` paths resolve the same way.
  a="$(dirname "$f")/.fmtrt_$b"
  CLEAN+=("$a")
  if ! "$TERSEL" fmt "$f" > "$a" 2> "$WORK/err"; then
    echo "FAIL  $b: fmt failed: $(head -c 300 "$WORK/err")"; fail=1; continue
  fi
  if ! "$TERSEL" check "$a" > "$WORK/err" 2>&1; then
    echo "FAIL  $b: formatted source does not pass check: $(head -c 300 "$WORK/err")"; fail=1; continue
  fi
  a2="$(dirname "$f")/.fmtrt2_$b"
  CLEAN+=("$a2")
  if ! "$TERSEL" fmt "$a" > "$a2" 2> "$WORK/err"; then
    echo "FAIL  $b: fmt of the formatted source failed: $(head -c 300 "$WORK/err")"; fail=1; continue
  fi
  if ! cmp -s "$a" "$a2"; then
    echo "FAIL  $b: fmt is not idempotent"
    diff "$a" "$a2" | head -20
    fail=1; continue
  fi

  case " $AOT_ONLY " in *" $b "*) echo "OK    $b (fmt/check/idempotent; AOT-only, no VM compare)"; continue;; esac

  for cmd in test run; do
    "$TERSEL" "$cmd" "$f" 2>&1 | normalize > "$WORK/orig.$cmd"
    "$TERSEL" "$cmd" "$a" 2>&1 | normalize > "$WORK/fmt.$cmd"
    if ! cmp -s "$WORK/orig.$cmd" "$WORK/fmt.$cmd"; then
      echo "FAIL  $b: '$cmd' output differs after fmt"
      diff "$WORK/orig.$cmd" "$WORK/fmt.$cmd" | head -20
      fail=1; continue 2
    fi
  done
  echo "OK    $b"
done

rm -f tmp_v06_test.txt
exit $fail
