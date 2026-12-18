#!/bin/bash
# Build the Jet75-II custom firmware (WCH CH32V307).
# Requires xPack riscv-none-elf-gcc 15.2 in ~/.local/tools/riscv-xpack/bin
# (override with TOOLCHAIN=/path/to/bin). Run from anywhere.
set -e
cd "$(dirname "$0")"
make -j4 "$@"
