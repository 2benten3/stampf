#!/bin/sh
# tests/icount.sh: instructions the sound takes over the golden run (dsp_render), and the screen (ui_draw)
set -e
cd "$(dirname "$0")/.."
mkdir -p out/cg
CF="-O2 -g -std=gnu99 -ffp-contract=off -Isim -Imodules/stampf"
for f in modules/stampf/*.c sim/host.c; do
    b=$(basename "$f" .c)
    if [ "$b" = dsp ]; then gcc $CF -Ddsp_render=dsp_render_real -c "$f" -o out/cg/$b.o
    else gcc $CF -c "$f" -o out/cg/$b.o; fi
done
gcc $CF -c tests/golden.c -o out/cg/golden.o
gcc out/cg/*.o -lm -o out/golden_cg
for fn in dsp_render_real ui_draw; do
    valgrind --tool=callgrind --toggle-collect=$fn --callgrind-out-file=/tmp/cg_$fn.out ./out/golden_cg /tmp/cg_run.f32 >/dev/null 2>&1
    echo "$fn: $(callgrind_annotate /tmp/cg_$fn.out 2>/dev/null | awk '/PROGRAM TOTALS/{print $1}') instructions"
done
