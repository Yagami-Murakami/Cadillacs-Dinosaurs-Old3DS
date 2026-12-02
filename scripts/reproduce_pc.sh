#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Reproduce the V0.8 Linux baseline and generate host AOT C++ units (work/dino/gen/)
# from the user's own locally supplied dino.zip and qsound.zip.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

VERIFY=0
if [[ "${1:-}" == "--verify" ]]; then
    VERIFY=1
fi

if [[ ! -d roms ]]; then
    echo "ERROR: Missing roms/ directory. See roms/README.md." >&2
    exit 1
fi

python3 tools/validate_roms.py roms

echo "[1/4] Building Stage 1 host interpreter (dino_pc)..."
cmake -S . -B build/pc -DCMAKE_BUILD_TYPE=Release
cmake --build build/pc -j"$(nproc)" --target dino_pc

echo "[2/4] Extracting 68000 & Kabuki-decoded Z80 images to local work/dino/..."
mkdir -p work/dino/gen
./build/pc/dino_pc --rom roms --dump-program work/dino/program.bin

echo "[3/4] Translating 68000 (--guess) & Z80 instructions to local C++..."
cp games/dino/entries.txt work/dino/entries.txt
cp games/dino/entries.txt.z80 work/dino/entries.txt.z80
python3 tools/recomp.py \
    --program work/dino/program.bin \
    --entries work/dino/entries.txt \
    --out work/dino/gen \
    --limit 180000 \
    --data work/dino/program.bin.data \
    --guess work/dino/guess.txt
python3 tools/recompz80.py \
    --program work/dino/program.bin.z80 \
    --entries work/dino/entries.txt.z80 \
    --out work/dino/gen \
    --opcodes work/dino/program.bin.z80ops

echo "[4/4] Building AOT native PC targets (dino_pc + dino_pc_check)..."
cmake -S . -B build/pc -DCMAKE_BUILD_TYPE=Release
cmake --build build/pc -j"$(nproc)" --target dino_pc dino_pc_check

if [[ "$VERIFY" -eq 1 ]]; then
    echo "[verify] Running 3,600-frame block-parity check (--cpu check)..."
    ./build/pc/dino_pc_check --rom roms --headless --cpu check --auto-play --frames 3600 --stats
fi

echo "Done. Host binaries ready in build/pc/ and generated C++ ready in work/dino/gen/."
