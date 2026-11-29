#!/bin/sh
# tools/gpusim/build.sh <shader.cl> <out dir> [-D...]: the simulator with that kernel set (out/sim, out/kernels.bin)
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$HERE/../..
CL=$1; OUT=$2; shift 2
mkdir -p "$OUT"
python3 "$HERE/cl2c.py" "$CL" "$OUT/kernels_sim.c" "$OUT/kernels.bin" "$@"
clang-18 -O2 -march=native -w -c "$OUT/kernels_sim.c" -o "$OUT/kernels_sim.o"
clang-18 -O2 -g -w -DGARLIC_SPEC -I "$HERE/include" -c "$ROOT/chat/engine.c" -o "$OUT/engine.o"
clang-18 -O2 -g -w -c "$HERE/sim_rt.c" -o "$OUT/sim_rt.o"
clang-18 -O2 -g -w -c "$HERE/sim_main.c" -o "$OUT/sim_main.o"
clang-18 "$OUT"/*.o -lm -lpthread -o "$OUT/sim"
echo "built $OUT/sim"
