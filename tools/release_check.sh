#!/usr/bin/env bash
# Release smoke test, run by .github/workflows/release.yml on every platform.
#
# Usage: tools/release_check.sh <path/to/tersel> <tag, e.g. v0.7.3>
#   - the binary's version must match the tag
#   - every VM example runs with leaked=0 and every embedded test passes
#   - the fmt round-trip gate passes
#   - AOT build works with the platform's C++ compiler (TERSEL_CXX or g++)
#   - without a C++ compiler, VM commands still work and build explains why it stops
set -euo pipefail

TERSEL="$1"
TAG="$2"
want="${TAG#v}"

ver_line="$("$TERSEL" --version | tr -d '\r')"
echo "$ver_line"
got="$(echo "$ver_line" | awk '{print $2}')"
if [ "$got" != "$want" ]; then
  echo "version mismatch: binary reports $got, tag is $TAG (update TERSEL_VERSION in cpp/ast.hpp)"; exit 1
fi

[ "$("$TERSEL" guide | tr -d '\r')" = "$(tr -d '\r' < GUIDE.md)" ] || { echo "cpp/guide.hpp is not GUIDE.md: run tools/gen_guide.py"; exit 1; }

export AILANG_MEM_STATS=1
for f in examples/math_and_text.ail.json examples/primes_1000.compact.ail examples/pi_10000.compact.ail \
         examples/pi_10000_v04.ail examples/test_v04_features.ail examples/test_v05_phase2.ail \
         examples/test_v06_phase3.ail examples/test_v07_mut.ail examples/test_v072_stmt_void.ail \
         examples/test_v073_variadic.ail examples/test_v08_containers.ail examples/test_v08_shadow.ail examples/test_v081_bodies.ail examples/test_v082_use.ail examples/test_v082_vm_aot.ail examples/test_v083_str_at.ail examples/test_v083_nested_own.ail examples/test_v083_lam_body.ail examples/test_v083_vm_aot.ail examples/test_v084_jumps.ail examples/test_v084_with.ail examples/test_v085_forr_jump.ail; do
  out="$("$TERSEL" run "$f" 2>&1 | tr -d '\r')"
  if echo "$out" | grep -q "FAIL"; then echo "$out"; echo "test failure in $f"; exit 1; fi
  if echo "$out" | grep -Eq "leaked=[1-9]"; then echo "$out"; echo "leak in $f"; exit 1; fi
  echo "VM OK  $f"
done
unset AILANG_MEM_STATS

# Two modules that `use` each other
cyc=".release_check_cycle"; rm -rf "$cyc"; mkdir -p "$cyc"
echo '(mod a (use "b.ail") (fn keys ((n i64)) i64 (+ n 1)) (test t (via_b 1) 3))' > "$cyc/a.ail"
echo '(mod b (use "a.ail") (fn via_b ((n i64)) i64 (+ 1 (keys n))))' > "$cyc/b.ail"
"$TERSEL" test "$cyc/a.ail" | grep -q "PASS: t" || { echo "FAIL: modules that use each other"; exit 1; }
rm -rf "$cyc"

bash tools/fmt_roundtrip.sh "$TERSEL"
bash tools/fix_check.sh "$TERSEL"

# AOT: a pure module and the FFI module (links examples/ffi_helper.c)
bin_dir=".release_check_bin"; rm -rf "$bin_dir"; mkdir -p "$bin_dir"  # not mktemp: see fmt_roundtrip.sh
for m in test_v04_features test_v07_ffi test_v073_variadic test_v08_containers test_v081_bodies test_v082_use test_v082_vm_aot test_v083_str_at test_v083_nested_own test_v083_lam_body test_v083_vm_aot test_v084_jumps test_v084_with test_v085_forr_jump; do
  "$TERSEL" build "examples/$m.ail" "$bin_dir/$m"
  exe="$bin_dir/$m"; [ -e "$exe.exe" ] && exe="$exe.exe"
  out="$("$exe" 2>&1 | tr -d '\r')"
  if echo "$out" | grep -q "FAIL"; then echo "$out"; echo "AOT test failure in $m"; exit 1; fi
  echo "AOT OK $m"
done
rm -rf "$bin_dir"
bash tools/aot_check.sh "$TERSEL" 3

# No C++ compiler: VM still works, build stops with guidance and writes nothing
TERSEL_CXX=no-such-cxx-tersel "$TERSEL" run examples/test_v04_features.ail > /dev/null
if TERSEL_CXX=no-such-cxx-tersel "$TERSEL" build examples/test_v04_features.ail nocxx_bin 2> nocxx_err.txt; then
  echo "expected build to fail without a C++ compiler"; exit 1
fi
grep -q "requires a C++17 compiler" nocxx_err.txt
test ! -e nocxx_bin.gen.cpp
rm -f nocxx_err.txt tmp_v06_test.txt
echo "release check passed for $TAG"
