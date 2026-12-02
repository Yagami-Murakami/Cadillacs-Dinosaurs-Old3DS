# Third-Party Notices & Licensing

This repository is released under the **GNU General Public License v3.0 (`GPL-3.0-only`)** (see [`LICENSE`](LICENSE)), preserving full license compatibility with upstream **cps2recomp** and all incorporated third-party components listed below.

> **No Game Assets Included:** No Capcom ROMs (`dino.zip`), QSound firmware (`dl-1425.bin`), Kabuki keys, extracted graphics/audio, or ROM-derived recompiled C++ binaries/files are distributed in this repository.

---

## 1. Upstream & Directly Included Components

### cps2recomp (`GPL-3.0-only`)
- **Upstream:** [`tmcleroy/cps2recomp`](https://github.com/tmcleroy/cps2recomp) (commit `c3cecd95`)
- **Copyright:** Copyright (C) 2026 Tommy McLeroy
- **Scope:** Core 68000/Z80 static recompiler toolchains (`tools/recomp.py`, `tools/m68k.py`, `tools/guess.py`, `tools/recompz80.py`, `tools/z80.py`, `tools/places.py`, `tools/portmap.py`, `tools/gamecfg.py`, `tools/merge_entries.sh`), `games/dino/` configuration & entry maps, `machine/`, `runtime/`, `video/`, `sound/z80.*`, and `sound/okim6295.*`.

### recomp-common (`GPL-3.0-only`)
- **Upstream:** [`tmcleroy/recomp-common`](https://github.com/tmcleroy/recomp-common)
- **Copyright:** Copyright (C) 2026 Tommy McLeroy
- **Scope:** Archive loader & settings parser (`recomp-common/archive.cpp/.h`, `recomp-common/archive.cmake`, `recomp-common/settings.cpp/.h`).

### LZMA SDK 26.06 (`Public Domain`)
- **Upstream:** [7-Zip / LZMA SDK](https://www.7-zip.org/sdk.html) (`lzma2606.7z`, [`ip7z/7zip`](https://github.com/ip7z/7zip/releases/tag/26.06))
- **Author:** Igor Pavlov
- **Scope:** Decompression helpers in `recomp-common/lzma/*.c` and `recomp-common/lzma/*.h` (public domain, compiled with `Z7_PPMD_SUPPORT` and `Z7_EXTRACT_ONLY`).

### ymfm (`BSD-3-Clause`)
- **Upstream:** [`aaronsgiles/ymfm`](https://github.com/aaronsgiles/ymfm) (revision `81aec25`)
- **Copyright:** Copyright (c) 2021, Aaron Giles
- **Scope:** Unmodified OPM synthesis files `third_party/ymfm.h`, `third_party/ymfm_fm.h`, `third_party/ymfm_fm.ipp`, `third_party/ymfm_opm.h`, `third_party/ymfm_opm.cpp`.

### MAME Hardware Models & Cipher Implementations (`BSD-3-Clause`)
Three subsystems follow MAME's BSD-3-Clause source models cleanly with original notices preserved:
1. **`machine/cps2crypt.cpp`:** CPS-2 cipher tables and Feistel networks from MAME `src/mame/capcom/cps2crypt.cpp` (Copyright (c) Paul Leaman, Andreas Naive, Nicola Salmoria, Charles MacDonald).
2. **`sound/qsound.cpp`, `sound/qsound.h`:** QSound DSP16 high-level model adapted from MAME `src/devices/sound/qsoundhle.cpp` (Copyright superctr, Valley Bell). At runtime, this model operates strictly against the user's locally supplied `dl-1425.bin` firmware inside `qsound.zip` / `qsound_hle.zip`.
3. **`machine/romset.cpp` (`Unshuffle`, `DecodeKey`):** Graphics ROM address deinterleaving logic derived from MAME `src/mame/capcom/cps2.cpp`.

```text
BSD-3-Clause Summary Notice (MAME / Aaron Giles):
Redistribution and use in source and binary forms, with or without modification, are permitted
provided that the following conditions are met:
1. Redistributions of source code must retain the above copyright notice, this list of conditions
   and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice, this list of
   conditions and the following disclaimer in the documentation and/or other materials provided
   with the distribution.
3. Neither the name of the copyright holder nor the names of its contributors may be used to
   endorse or promote products derived from this software without specific prior written
   permission.
```

### Arcade Timing Rules Reference (No External Code Copied)
- Bus wait states and CPS-A DMA timings in `machine/machine.cpp` and `machine/m68k.h` model hardware behaviors documented in Loic Petit's DL-1827 research and [`jotego/jtcores`](https://github.com/jotego/jtcores) (`jtcps1`/`jtcps2`, `GPL-3.0-or-later`). No HDL/Verilog or external C++ code is copied here.

---

## 2. Nintendo Old 3DS Port & Performance Additions (`GPL-3.0-only`)
- **Maintainer / Contributors:** `Yagami-Murakami` and contributors (`Cadillacs-Dinosaurs-Old3DS`)
- **Scope:**
  - Old 3DS ARMv6K / ARM11 runtime frontend (`src/3ds/main_3ds.cpp`, `src/3ds/video_3ds.cpp/.h`, `src/3ds/input_3ds.cpp/.h`, `src/3ds/audio_3ds.cpp/.h`, `src/3ds/dino_video.v.pica`),
  - Hardware PICA200 VRAM texture atlas renderer, selective palette cache, triple-buffered linear VBOs, dual render targets, and frame-pacing engine,
  - ARMv6K optimization passes across M68K/Z80/QSound (`smlad` 95-tap FIR filter, 4 KiB Z80 page tables, 32-bit M68K inline fast-paths, accelerated `validDT` Kabuki key solver),
  - Local PC verification wrapper (`src/pc/main_pc.cpp`), ROM checksum validator (`tools/validate_roms.py`), SD staging script (`tools/prepare_sd.sh`), reproduction scripts (`scripts/`), benchmark charts (`benchmarks/`), and original HOME icon/banner key art (`3ds/banner_art.jpg` + `tools/make_assets.py`).

---

## 3. Build-Time System & Toolchain Libraries (Not Distributed in Repository)

| Component | License | Role |
|---|---|---|
| [**devkitARM**](https://devkitpro.org/) (GCC ARM EABI toolchain) | `GPL-3.0-or-later` + GCC Runtime Library Exception | Cross-compiles C/C++ to ARMv6K (`-march=armv6k -mtune=mpcore`) |
| [**libctru**](https://github.com/devkitPro/libctru) | `zlib License` | Nintendo 3DS system services (GSPGPU, NDSP, HID, APT, FS) |
| [**citro3d**](https://github.com/devkitPro/citro3d) | `zlib License` | PICA200 GPU command lists, shaders, render targets & textures |
| **devkitPro Tools** (`picasso`, `bannertool`, `3dsxtool`) | `zlib License` | Assembles `.shbin`, `.bnr`, `.smdh`, and `.3dsx` packages |
| **makerom** ([`jakcron/Project_CTR`](https://github.com/jakcron/Project_CTR)) | `MIT License` | Packages local `.cia` images from `.rsf` + `.elf` + `.bnr` + `.smdh` |
| [**OpenDSP**](https://github.com/Cellenseres/OpenDSP) v1.2.2 *(optional)* | `BSD-2-Clause` (Copyright (c) 2026, Cellenseres) | Optional open-source DSP audio firmware (`libopendsp.a`); builds fall back cleanly to `ndspInit()` (`dspfirm.cdc`) when absent |
| [**zlib**](https://zlib.net/) | `zlib License` (Jean-loup Gailly, Mark Adler) | DEFLATE decompression and CRC32 validation |
| [**SDL2**](https://www.libsdl.org/) *(optional PC desktop)* | `zlib License` | Optional interactive desktop window for `dino_pc` |

---

## 4. Intentionally Excluded From Public Releases
1. **`sound/driver.cpp` (CPS-2 QSound 2.01b HLE driver):** Upstream `cps2recomp` includes a handwritten CPS-2 sound driver containing CPS-2 Z80 driver version-detection text. Because *Cadillacs and Dinosaurs* (CPS-1.5) executes its Kabuki Z80 sound program directly and never uses `SoundDriver`, it has been replaced in public source releases with a clean-room no-op stub [`sound/driver.h`](sound/driver.h).
2. **ROM archives, QSound firmware, and generated C++:** `dino.zip`, `qsound.zip`, `qsound_hle.zip`, `dl-1425.bin`, `kabuki_*.key`, `work/dino/gen/*`, `.elf`, `.3dsx`, `.cia`, and `SD-PRONTO*/` must never be committed or uploaded. Users generate them locally from legally obtained data using [`BUILD.md`](BUILD.md).
