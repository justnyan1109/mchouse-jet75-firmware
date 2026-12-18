#!/bin/bash
# Download xPack GNU RISC-V Embedded GCC 15.2 (linux-x64) into ~/.local/tools/riscv-xpack
# so that `make -C firmware` finds it at the default TOOLCHAIN path.
set -euo pipefail
DEST="${HOME}/.local/tools"
VER="15.2.0-1"
URL="https://github.com/xpack-dev-tools/riscv-none-elf-gcc-xpack/releases/download/v${VER}/xpack-riscv-none-elf-gcc-${VER}-linux-x64.tar.gz"
mkdir -p "$DEST"
if [ -x "$DEST/riscv-xpack/bin/riscv-none-elf-gcc" ]; then
  echo "toolchain already present: $DEST/riscv-xpack"
  "$DEST/riscv-xpack/bin/riscv-none-elf-gcc" --version | head -1
  exit 0
fi
TMP="$(mktemp -d)"
echo "downloading $URL"
curl -fL "$URL" -o "$TMP/xpack.tar.gz"
tar -xzf "$TMP/xpack.tar.gz" -C "$TMP"
rm -rf "$DEST/riscv-xpack"
mv "$TMP/xpack-riscv-none-elf-gcc-${VER}" "$DEST/riscv-xpack"
rm -rf "$TMP"
"$DEST/riscv-xpack/bin/riscv-none-elf-gcc" --version | head -1
