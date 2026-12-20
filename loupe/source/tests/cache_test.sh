#!/bin/sh
# The pages keep a picture of their still parts (see ui_snapshot_* in src/ui.h) so that moving the cursor is quick. This test
# walks through every page twice, once with those pictures and once without (LOUPE_NOCACHE=1), and checks that every screenshot
# is the same, pixel for pixel. Needs bin/loupe-host (make host).
set -e
cd "$(dirname "$0")/.."
ROOT=$(mktemp -d /tmp/loupe-cache-XXXXXX)
trap 'rm -rf "$ROOT"' EXIT
python3 tools/make_fake_console.py "$ROOT/console" --many=40 > /dev/null
# no work in the background: the pictures must not depend on when a check happens to finish
mkdir -p "$ROOT/console/data/loupe"
printf 'homebrew=0\nlook_at_start=0\n' > "$ROOT/console/data/loupe/settings.ini"
SCRIPT="W10 @t0 R W3 @t1 D W3 @t2 R R R W3 @t3 D D D W3 @t4 3 W3 @t5 4 4 W3 @t6 X W5 @d0 R W3 @d1 D W3 @d2 U U W3 @d3 R R R R W3 @d4 L L W3 @d5 O W3 @t7 \
 2 W3 @l0 R W3 @l1 D W3 @l2 R R R R W3 @l3 U W3 @l4 \
 2 W3 @n0 D W3 @n1 D D W3 @n2 U W3 @n4 P W3 @m0 D W3 @m1 D W3 @m2 O W3 @n5 U U U W3 @n6 X W80 @n7 1 W3 @l7 1 W3 @t8 D D W3 @t9 X W5 @d6 O W3 @t10 P D D W3 @m3 O W3 @t11 P D X W150 @q0 4 W3 @q1 4 W3 @q2 X W5 @d7 O W3 @t12 2 W3 @l8"
for v in cached uncached; do
  mkdir -p "$ROOT/$v"
  rm -rf "$ROOT/run"; cp -a "$ROOT/console" "$ROOT/run"      # each run starts from the same console, and the same path shows in the pictures
  ( cd "$ROOT/$v"
    [ $v = uncached ] && export LOUPE_NOCACHE=1
    LOUPE_ROOT="$ROOT/run" LOUPE_ASSETS="$OLDPWD/assets" LOUPE_NOW=1797600000 LOUPE_FW=0x09000000 LOUPE_SCRIPT="$SCRIPT" "$OLDPWD/bin/loupe-host" > /dev/null 2>&1 )
done
n=0; bad=0
for f in "$ROOT"/cached/*.png; do
  b=$(basename "$f"); n=$((n + 1))
  if ! cmp -s "$f" "$ROOT/uncached/$b"; then echo "DIFFERENT: $b"; bad=$((bad + 1)); fi
done
[ "$n" -ge 25 ] || { echo "only $n screenshots were made"; exit 1; }
echo "cache_test: $n pictures compared, $bad different"
[ "$bad" -eq 0 ]
