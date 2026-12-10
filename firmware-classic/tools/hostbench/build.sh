#!/bin/sh
# Builds hostbench: umac and Musashi as the board builds them, on the laptop.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
U="$HERE/../../lib/umac"
OUT=${1:-"$HERE/hostbench"}
cc -O2 -g -DDISP_WIDTH=512 -DDISP_HEIGHT=342 -DUMAC_MEMSIZE=2048 -DESP_PLATFORM -DENABLE_DASM=0 \
   '-DMUSASHI_CNF="m68kconf.h"' '-DM68K_COLD_FUNC(x)=x' $EXTRA \
   -I"$HERE" -I"$U/include" -I"$U/src/musashi" -w -std=gnu11 -Wno-implicit-function-declaration -Wno-int-conversion -Wno-incompatible-pointer-types \
   "$HERE/hostbench.c" "$U/src/main.c" "$U/src/via.c" "$U/src/scc.c" "$U/src/disc.c" "$U/src/rom.c" \
   "$U/src/musashi/m68kcpu.c" "$U/src/musashi/m68kops.c" "$U/src/musashi/m68kdasm.c" \
   "$U/src/musashi/softfloat/softfloat.c" -lm -o "$OUT"
