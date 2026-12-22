#!/usr/bin/env bash
# `tersel fix` gate (v0.8.1): in every example, damage one line-end ')' at a time and run `fix`.
# The result must be the original file, or `fix` must refuse; it must never write a different program.
# Also: files that pass `check` are left alone, and other errors are not touched.
# Usage: tools/fix_check.sh [path/to/tersel]
set -u
TERSEL="${1:-./tersel}"
WORK=".fixchk_work"
rm -rf "$WORK"; mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT
fail=0; same=0; refused=0
die() { echo "FAIL  $1"; fail=1; }

for f in examples/test_v081_bodies.ail examples/test_v08_containers.ail examples/test_v04_features.ail; do
  t="$WORK/t.ail"
  tr -d '\r' < "$f" > "$WORK/orig.ail"
  cp "$WORK/orig.ail" "$t"
  "$TERSEL" fix "$t" > /dev/null || die "$f: fix failed on a valid file"
  cmp -s "$t" "$WORK/orig.ail" || die "$f: fix changed a valid file"
  # every 7th line that ends with ')'
  for n in $(grep -n ')$' "$WORK/orig.ail" | cut -d: -f1 | awk 'NR % 7 == 1'); do
    for how in add drop; do
      if [ "$how" = add ]; then sed "${n}s/\$/)/" "$WORK/orig.ail" > "$t"; else sed "${n}s/)\$//" "$WORK/orig.ail" > "$t"; fi
      cp "$t" "$WORK/damaged.ail"
      if "$TERSEL" fix "$t" > /dev/null 2>&1; then
        if cmp -s "$t" "$WORK/orig.ail"; then same=$((same + 1)); else die "$f: line $n ($how): repaired to a different program"; fi
      else
        refused=$((refused + 1))
        cmp -s "$t" "$WORK/damaged.ail" || die "$f: line $n ($how): fix failed but wrote the file"
      fi
    done
  done
done

cp examples/test_v08_sort_reject.ail "$WORK/t.ail"
"$TERSEL" fix "$WORK/t.ail" > /dev/null 2>&1 && die "fix accepted a type error"
cmp -s "$WORK/t.ail" examples/test_v08_sort_reject.ail || die "fix changed a file with a type error"

printf '(mod t\r\n  (fn f () i64\r\n    (+ 1 2)\r\n  (test a (f) 3))\r\n' > "$WORK/crlf.ail"
printf '(mod t\r\n  (fn f () i64\r\n    (+ 1 2))\r\n  (test a (f) 3))\r\n' > "$WORK/crlf_want.ail"
"$TERSEL" fix "$WORK/crlf.ail" > /dev/null || die "CRLF file not repaired"
cmp -s "$WORK/crlf.ail" "$WORK/crlf_want.ail" || die "CRLF line endings not kept"

echo "fix check: $same damaged files restored exactly, $refused refused"
exit $fail
