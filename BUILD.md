# Build & Reproduction Guide — Cadillacs & Dinosaurs Recomp V0.8

> **Legal Requirement:** This repository contains zero ROM files, QSound firmware (`dl-1425.bin`), Kabuki keys, or game-derived C++ sources. You must provide your own legally obtained **`dino.zip`** and **`qsound.zip`** *(or `qsound_hle.zip`)* locally to generate the native C++ files and build binaries.

---

## 1. Prerequisites (Linux `x86_64`)

Install host build dependencies:
- **Debian / Ubuntu:**
  ```bash
  sudo apt update
  sudo apt install -y build-essential cmake python3 python3-pil zlib1g-dev
  # Optional: SDL2 interactive PC window + Pillow for regenerating assets/icon/banner
  sudo apt install -y libsdl2-dev
  ```

### Nintendo 3DS Toolchain (`devkitPro` / `devkitARM`)
Install [devkitPro pacman](https://devkitpro.org/wiki/Getting_Started) and the `3ds-dev` package group (`devkitARM`, `libctru`, `citro3d`, `3ds-zlib`, `picasso`, `bannertool`, `3dsxtool`, `makerom`), then ensure `DEVKITPRO` and `DEVKITARM` are exported in your environment:

```bash
export DEVKITPRO=/opt/devkitpro
export DEVKITARM=$DEVKITPRO/devkitARM
export PATH="$DEVKITPRO/tools/bin:$DEVKITARM/bin:$PATH"
```

*(Optional)* **OpenDSP:** If you wish to link `libopendsp.a` (`BSD-2-Clause`), set `OPENDSP_ROOT` or pass `-DCADILLAC_OPENDSP_INCLUDE_DIR=... -DCADILLAC_OPENDSP_LIBRARY=...`. If omitted, `3ds/CMakeLists.txt` automatically falls back to standard `ndspInit()` (`sdmc:/3ds/dspfirm.cdc`).

---

## 2. Supply & Verify Local ROMs

Copy your local archives into `roms/` (see [`roms/README.md`](roms/README.md) for full CRC32 / SHA-1 hashes) and run the validator:

```bash
python3 tools/validate_roms.py roms
```

Expected result:
```text
Validation PASSED: all 16 dino chips + QSound dl-1425.bin verified (note: does not certify a full MAME PLD set).
```

---

## 3. Automated Local Reproduction (`scripts/`)

### Step A — Generate Host C++ Units & Verify PC Baseline
```bash
./scripts/reproduce_pc.sh --verify
```
What this runs under the hood:
1. Configures and builds the Stage 1 host interpreter (`build/pc/dino_pc`).
2. Decodes Kabuki Z80 (`cd_q.5k`) and extracts `work/dino/program.bin`, `program.bin.z80`, `.data`, and `.z80ops`.
3. Runs `tools/recomp.py --limit 180000 --guess work/dino/guess.txt` (emitting `native_000..061.cpp`, `native_table.cpp`) and `tools/recompz80.py` (`z80_000..001.cpp`, `z80_table.cpp`).
4. Builds `dino_pc` + `dino_pc_check` and runs a 3,600-frame block-by-block parity check (`--cpu check --auto-play`).

### Step B — Build Old 3DS `.3dsx` and `.cia` Packages
```bash
./scripts/reproduce_3ds.sh
```
Outputs (all gitignored):
- `build/3ds/CadillacsDinosaurs-Old3DS.elf`
- `dist/CadillacsDinosaurs-Old3DS.3dsx`
- `dist/CadillacsDinosaurs-Old3DS.cia`

Useful CMake overrides for `3ds/CMakeLists.txt`:
- `-DCADILLAC_3DS_LTO=ON|OFF` (default `ON`, recommended for ARM11)
- `-DCADILLAC_M68K_OPT=-O2` (`-Os`, `-O2`, `-O3`) / `-DCADILLAC_Z80_OPT=-O2`
- `-DCADILLAC_ENABLE_BLOCK_STATS=OFF|ON` (`OFF` in production; `m68k_calls`/`z80_calls` dispatch counters stay active)

---

## 4. Manual Step-by-Step Commands

If you prefer executing each command directly:

```bash
# 1. Stage 1 PC build + ROM image extraction
cmake -S . -B build/pc -DCMAKE_BUILD_TYPE=Release
cmake --build build/pc -j"$(nproc)" --target dino_pc
mkdir -p work/dino/gen
./build/pc/dino_pc --rom roms --dump-program work/dino/program.bin

# 2. Static recompilation (68000 with --guess + Z80)
cp games/dino/entries.txt work/dino/entries.txt
cp games/dino/entries.txt.z80 work/dino/entries.txt.z80
python3 tools/recomp.py --program work/dino/program.bin --entries work/dino/entries.txt \
    --out work/dino/gen --limit 180000 --data work/dino/program.bin.data --guess work/dino/guess.txt
python3 tools/recompz80.py --program work/dino/program.bin.z80 --entries work/dino/entries.txt.z80 \
    --out work/dino/gen --opcodes work/dino/program.bin.z80ops

# 3. Rebuild PC targets & run parity check
cmake -S . -B build/pc -DCMAKE_BUILD_TYPE=Release
cmake --build build/pc -j"$(nproc)" --target dino_pc dino_pc_check
./build/pc/dino_pc_check --rom roms --headless --cpu check --auto-play --frames 3600 --stats

# 4. Cross-compile Old 3DS (.3dsx & .cia)
cmake -S 3ds -B build/3ds -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/3DS.cmake"
cmake --build build/3ds -j"$(nproc)"
```

---

## 5. Preparing Your Local 3DS SD Card

Stage your local SD tree (`SD-PRONTO-V0.8/`, gitignored):
```bash
./tools/prepare_sd.sh SD-PRONTO-V0.8
```

This creates:
- `SD-PRONTO-V0.8/3ds/CadillacsDinosaurs-Old3DS/CadillacsDinosaurs-Old3DS.3dsx`
- `SD-PRONTO-V0.8/3ds/CadillacsDinosaurs-Old3DS/roms/dino.zip` & `qsound.zip`
- `SD-PRONTO-V0.8/cias/CadillacsDinosaurs-Old3DS.cia`
- `SD-PRONTO-V0.8/LEIA-ME_HARDWARE.txt`

### Hardware Installation (Old 3DS / 2DS with CFW / Homebrew Launcher)
1. Copy the contents of `SD-PRONTO-V0.8/` onto your SD card root (`sdmc:/`), preserving existing `dino.eeprom` and `kabuki_fe050922.key` files if upgrading.
2. **Homebrew Launcher:** Run `sdmc:/3ds/CadillacsDinosaurs-Old3DS/CadillacsDinosaurs-Old3DS.3dsx`.
3. **HOME Menu (`.cia`):** Open **FBI** → if upgrading an earlier `0xD35C1` build, uninstall the old title first so HOME Menu flushes any cached icon/banner → install `sdmc:/cias/CadillacsDinosaurs-Old3DS.cia`. Ensure `sdmc:/3ds/CadillacsDinosaurs-Old3DS/roms/{dino,qsound}.zip` remain on the SD card!
4. *(If built without OpenDSP)* Ensure `sdmc:/3ds/dspfirm.cdc` is dumped via DSP1 on your console for audio output.
