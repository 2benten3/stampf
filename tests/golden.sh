#!/bin/sh
# tests/golden.sh OUT.f32 [extra cflags]: builds tests/golden.c against the module and runs it
set -e
cd "$(dirname "$0")/.."
mkdir -p out/golden_o
CF="-O2 -std=gnu99 -ffp-contract=off -Isim -Imodules/stampf $2"
for f in modules/stampf/*.c sim/host.c; do
    b=$(basename "$f" .c)
    if [ "$b" = dsp ]; then gcc $CF -Ddsp_render=dsp_render_real -c "$f" -o out/golden_o/$b.o
    else gcc $CF -c "$f" -o out/golden_o/$b.o; fi
done
gcc $CF -c tests/golden.c -o out/golden_o/golden.o
gcc out/golden_o/*.o -lm -o out/golden
./out/golden "$1"
