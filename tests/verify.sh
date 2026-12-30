#!/bin/sh
set -eu
cd "$(dirname "$0")"
CLANG_BIN=${CLANG:-clang}
for target in \
  x86_64-linux-gnu i686-linux-gnu \
  aarch64-linux-gnu armv7-linux-gnueabihf \
  mips-linux-gnu mipsel-linux-gnu \
  aarch64-linux-android24 armv7a-linux-androideabi21 \
  x86_64-pc-windows-msvc i686-pc-windows-msvc \
  aarch64-pc-windows-msvc
 do
  "$CLANG_BIN" -target "$target" -ffreestanding -std=c99 \
    -Wall -Wextra -Werror -I../include -fsyntax-only packet_layout.c ../core/metadata.c
  echo "PASS $target"
done
