#!/bin/sh
# Build the browser simulator: the module's C files + sim/host.c -> WebAssembly, put into sim/page.html.
#   tools/mksim.sh        -> build/stampf-simulator.html  (needs clang with the wasm32 target, e.g. Homebrew's llvm)
set -e
cd "$(dirname "$0")/.."
mkdir -p build
CLANG="${CLANG:-clang}"
command -v "$CLANG" >/dev/null || CLANG=/opt/homebrew/opt/llvm/bin/clang
"$CLANG" --target=wasm32 -O2 -std=gnu99 -nostdlib -fno-builtin -ffreestanding \
    -Wall -Wdouble-promotion -Werror=double-promotion -Wno-unused-parameter \
    -Isim -Imodules/stampf -Wl,--no-entry -Wl,--initial-memory=1048576 -Wl,-z,stack-size=65536 \
    -Wl,--allow-undefined -o build/stampf.wasm modules/stampf/*.c sim/host.c
python3 - <<'EOF'
import base64, pathlib
w = base64.b64encode(pathlib.Path("build/stampf.wasm").read_bytes()).decode()
page = pathlib.Path("sim/page.html").read_text().replace("@WASM@", w)
pathlib.Path("build/stampf-simulator.html").write_text(page)
print("build/stampf-simulator.html", len(page) // 1024, "KiB")
EOF
