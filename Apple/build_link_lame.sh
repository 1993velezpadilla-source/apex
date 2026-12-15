#!/bin/bash
set -eu
src="$1"
root="$2"
sdk="$3"
shift 3
sysroot="$(xcrun --sdk "$sdk" --show-sdk-path)"
cc="$(xcrun --sdk "$sdk" -f clang)"
archives=()
for arch in "$@"; do
    dir="$root/$arch"
    mkdir -p "$dir"
    cd "$dir"
    target="$arch-apple-ios15.0"
    if [[ "$sdk" == iphonesimulator ]]; then target="$target-simulator"; fi
    if [[ ! -f libmp3lame/.libs/libmp3lame.a ]]; then
        CC="$cc" CFLAGS="-target $target -isysroot $sysroot -O2" \
            "$src/configure" --host="$arch-apple-darwin" --disable-shared \
            --enable-static --disable-decoder --disable-frontend --disable-gtktest --disable-nasm
        make -C libmp3lame -j4
    fi
    archives+=("$dir/libmp3lame/.libs/libmp3lame.a")
done
xcrun lipo -create "${archives[@]}" -output "$root/libmp3lame.a"
