#!/bin/sh
# Run inside Alpine as documented in README.md, with /src read-only.
set -eu
cd /build
# Dynamic Huffman tables need more than musl's default worker stack.
cmake -S /src -B . -DCMAKE_BUILD_TYPE=Release -DZLIB_USE_STATIC_LIBS=ON \
  -DCMAKE_EXE_LINKER_FLAGS="-static -Wl,-z,stack-size=1048576"
cmake --build . --parallel 4
strip gzcrc32
readelf -lW -d gzcrc32 > elf.txt
if grep -E 'INTERP|NEEDED' elf.txt; then
  echo "Unexpected dynamic dependency" >&2
  exit 1
fi
ctest --output-on-failure
awk '{print} index($0,"*/") {exit}' /usr/include/zlib.h > zlib-LICENSE
grep -q 'Copyright' zlib-LICENSE
