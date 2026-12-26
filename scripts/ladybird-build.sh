#!/bin/sh
# Only "fetch" accesses the network. Keep Ladybird outside the guest tree.
set -eu
cd "$(dirname "$0")/.."
revision=6e83f826ac7abfa17e8ae58b740fa85a51389170
src=${LADYBIRD_SRC:-build/ladybird-src}
mode=${1:-}
case "$mode" in
    fetch|host|entities) ;;
    *) echo "usage: $0 fetch | host [dir] | entities output.o" >&2; exit 2 ;;
esac
if [ "$mode" = fetch ] && [ ! -e "$src" ]; then
    git clone --no-recurse-submodules --depth 1 --revision="$revision" \
        https://github.com/LadybirdBrowser/ladybird.git "$src"
fi
if [ ! -f "$src/Libraries/LibWeb/HTML/Parser/Rust/src/entities.rs" ] ||
   [ "$(git -C "$src" rev-parse HEAD)" != "$revision" ]; then
    echo "Expected Ladybird $revision in $src. Run scripts/ladybird-build.sh fetch in a fresh build tree." >&2
    exit 1
fi
src=$(realpath "$src")
export CARGO_NET_OFFLINE=true PIP_NO_INDEX=1 RUSTUP_AUTO_INSTALL=0
case "$mode" in
    fetch) printf '%s %s\n' "$src" "$revision"; exit 0 ;;
    host)
        # No presets, vcpkg toolchain, submodules or dependency downloads.
        out=${2:-build/ladybird-host}
        cmake -G Ninja -S "$src" -B "$out" -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
            -DENABLE_NETWORK_DOWNLOADS=OFF -DBUILD_TESTING=OFF \
            -DFETCHCONTENT_FULLY_DISCONNECTED=ON -DLADYBIRD_ENABLE_UPDATE_CHECK=OFF
        cmake --build "$out" --target ladybird --parallel "${JOBS:-8}"
        exit 0 ;;
esac

dest=${2:?expected object file path}
mkdir -p "$(dirname "$dest")"
OUT_DIR=$(mktemp -d "$(dirname "$(realpath "$dest")")/entities.XXXXXX")
trap 'rm -rf "$OUT_DIR"' EXIT
export OUT_DIR CARGO_MANIFEST_DIR="$src/Libraries/LibWeb/HTML/Parser/Rust"
rustc --edition=2024 "$CARGO_MANIFEST_DIR/build.rs" -o "$OUT_DIR/generate"
"$OUT_DIR/generate" >/dev/null
ln -s "$CARGO_MANIFEST_DIR/src/entities.rs" "$OUT_DIR/entities.rs"
cp kernel/net/ladybird.rs "$OUT_DIR/lib.rs"

# This module uses only integer/pointer operations, with a 32-bit, little-endian
# C interface. Prefer native i686 Rust. If only the wasm32 core library is
# installed, lower its 32-bit LLVM IR to i386. No Wasm runtime goes in the VM.
target=i686-unknown-linux-gnu
if [ ! -d "$(rustc --print target-libdir --target "$target")" ]; then
    target=wasm32-unknown-unknown
fi
rustc --edition=2024 --crate-type lib --target "$target" -Cpanic=abort \
    --remap-path-prefix="$OUT_DIR=LibWeb/HTML/Parser" \
    -Copt-level=s --emit=llvm-ir "$OUT_DIR/lib.rs" -o "$OUT_DIR/lib.ll"
clang -m32 -ffreestanding -fno-pic -fno-pie -mno-sse -mno-mmx -Os -Wno-override-module \
    -c -x ir "$OUT_DIR/lib.ll" -o "$OUT_DIR/lib.o"
# Keep all array bounds checks. A broken generated table trips the kernel's
# invalid-opcode handler. Fail the build if any other Rust runtime is needed.
undefined=$(nm -u "$OUT_DIR/lib.o" | awk '{print $NF}')
case "$undefined" in
    '') ;;
    _*panic_bounds_check*)
        test "$(printf '%s\n' "$undefined" | wc -l)" -eq 1
        objcopy --redefine-sym "$undefined=vibe_ladybird_bounds_fault" "$OUT_DIR/lib.o" ;;
    *) echo "Unexpected Rust runtime dependencies: $undefined" >&2; exit 1 ;;
esac
mv "$OUT_DIR/lib.o" "$dest"
