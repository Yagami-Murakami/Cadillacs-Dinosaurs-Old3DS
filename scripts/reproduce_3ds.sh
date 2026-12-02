#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Reproduce the Old 3DS V0.8 (.3dsx and .cia) build locally from generated C++ units.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

if [[ -z "${DEVKITPRO:-}" ]] || [[ ! -f "$DEVKITPRO/cmake/3DS.cmake" ]]; then
    echo "ERROR: Set DEVKITPRO to a valid devkitPro installation containing cmake/3DS.cmake." >&2
    exit 1
fi

if [[ ! -f work/dino/gen/native_table.cpp ]] || [[ ! -f work/dino/gen/z80_table.cpp ]]; then
    echo "[prep] work/dino/gen/ not found; running scripts/reproduce_pc.sh first..."
    "$ROOT/scripts/reproduce_pc.sh"
fi

echo "[1/2] Configuring Old 3DS ARMv6K (-O2 + LTO) build..."
cmake -S 3ds -B build/3ds -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/3DS.cmake"

echo "[2/2] Building .elf, assets, .3dsx, and .cia packages..."
cmake --build build/3ds -j"$(nproc)"

echo "Done:"
ls -lh dist/CadillacsDinosaurs-Old3DS.3dsx dist/CadillacsDinosaurs-Old3DS.cia
echo "Run ./tools/prepare_sd.sh SD-PRONTO-V0.8 to stage files for your local 3DS SD card."
