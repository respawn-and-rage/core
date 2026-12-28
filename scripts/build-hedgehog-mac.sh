#!/bin/bash
# Build the optional Development presenter outside UBT. Hedgehog requires ARC.
set -euo pipefail
cd "$(dirname "$0")/.."
revision=79e38334624e1ede713ee9262ad9b7857d2b75bd
digest=4a4f2b7c4fddcede823d126909b5a177a727cf416dab743a2743859250fe2809
work="Intermediate/HedgehogWSI"
mkdir -p "$work" Binaries/Mac
archive="$work/$revision.tar.gz"
if [[ ! -f "$archive" && -n "${1:-}" && -f "$1/$revision.tar.gz" ]]; then
    cp "$1/$revision.tar.gz" "$archive"
fi
if [[ ! -f "$archive" ]]; then
    curl -fsSL "https://codeload.github.com/masterhej/HedgehogWSI/tar.gz/$revision" -o "$archive.tmp"
    mv "$archive.tmp" "$archive"
fi
echo "$digest  $archive" | shasum -a 256 -c -
tar -xzf "$archive" -C "$work" --strip-components=1 "HedgehogWSI-$revision/src" "HedgehogWSI-$revision/include" "HedgehogWSI-$revision/LICENSE"
xcrun clang++ -arch arm64 -std=c++20 -O3 -fobjc-arc -dynamiclib -mmacosx-version-min=13.0 \
    -I"$work/include" -I"$work/src" Source/HedgehogWSI/ERHedgehogPresenter.mm \
    "$work"/src/presenter/hwsi_ring_state.cpp "$work"/src/presenter/hwsi_presenter_metal.mm \
    "$work"/src/input/hwsi_input_macos.mm "$work"/src/pacer/*.cpp \
    -framework Foundation -framework Metal -framework QuartzCore -framework AppKit \
    -framework CoreGraphics -framework GameController \
    -install_name @rpath/libERHedgehog.dylib -o "$work/libERHedgehog.dylib"
cp "$work/LICENSE" Binaries/Mac/HedgehogWSI-LICENSE.txt
mv "$work/libERHedgehog.dylib" Binaries/Mac/
