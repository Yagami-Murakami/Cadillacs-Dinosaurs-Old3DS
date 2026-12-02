# Copyright, Licensing & Security Audit Report — V0.8 Public Release

**Repository:** `Cadillacs-Dinosaurs-Old3DS`  
**Release Tag:** `v0.8` (*V0.8 Final Optimization Edition*)  
**Audit Date:** 2026-12-01  

---

## 1. Security & Copyright Boundary Summary

This public repository was assembled cleanly in a separate directory from scratch **without importing private development Git history**, ensuring that no previously ignored, intermediate, or proprietary development artifact can exist in any reachable Git object or release asset.

### Explicitly Excluded (Never Published or Distributed)

| Category | Excluded Items | Reason |
|---|---|---|
| **Original Arcade ROMs & Archives** | `roms/dino.zip` (all 16 ROM chips & 7 PLDs) | Capcom copyrighted game program, graphics, and sound data |
| **QSound Firmware & Tables** | `roms/qsound.zip`, `roms/qsound_hle.zip`, `dl-1425.bin` | Proprietary QSound DSP16 firmware binary |
| **Derived Program Images & Caches** | `work/dino/program.bin*`, `kabuki_fe050922.key`, `dino.eeprom` | Decrypted game ROM images and runtime caches derived from ROMs |
| **ROM-Derived Recompiled C++** | `work/dino/gen/native_*.cpp`, `z80_*.cpp`, `native_table.cpp`, `z80_table.cpp` | Generated ahead-of-time from proprietary 68000 & Z80 machine code |
| **Compiled Executables / Packages** | `*.elf`, `*.3dsx`, `*.cia`, `*.bnr`, `*.smdh`, `SD-PRONTO*/` | Binaries embed the compiled ROM-derived C++ routines above |
| **CPS-2 Sound HLE Source** | `sound/driver.cpp` (replaced by clean-room no-op stub [`sound/driver.h`](../sound/driver.h)) | Unused on CPS-1.5 `dino`; omitted to avoid carrying CPS-2 v2.01b version-text bytes |
| **Private Workspace & Credentials** | `AGENTS.md`, private `.git` history, `/home/<user>/` toolchain paths, local test logs (`work/azahar-*`) | Internal prompts, personal host paths, and noisy dev logs |

---

## 2. Authorized Files Included in Repository

- **Root & Documentation:** `README.md`, `README.pt-BR.md`, `ARCHITECTURE.md`, `PERFORMANCE.md`, `BUILD.md`, `CHANGELOG.md`, `THIRD_PARTY_NOTICES.md`, `LICENSE` (`GPL-3.0-only`), `.gitignore`, `roms/README.md`, `docs/*`.
- **Original Visual & Benchmark Assets:**
  - [`3ds/banner_art.jpg`](../3ds/banner_art.jpg), [`docs/images/banner.png`](images/banner.png), [`docs/images/icon.png`](images/icon.png) (100% original arcade key-art branding generated locally; zero extracted Capcom ROM graphics).
  - [`benchmarks/port_v0.8_old3ds.log`](../benchmarks/port_v0.8_old3ds.log), [`benchmarks/v04_vs_v08_metrics.json`](../benchmarks/v04_vs_v08_metrics.json), [`benchmarks/generate_charts.py`](../benchmarks/generate_charts.py), [`benchmarks/fps_evolution.png`](../benchmarks/fps_evolution.png), [`benchmarks/frame_time_breakdown.png`](../benchmarks/frame_time_breakdown.png).
- **Redistributable Core & Platform Code:**
  - `machine/`, `runtime/`, `sound/` (`z80.*`, `qsound.*`, `okim6295.*`, clean-room `driver.h` stub), `video/`
  - `src/3ds/` (`main_3ds.cpp`, `video_3ds.*`, `input_3ds.*`, `audio_3ds.*`, `dino_video.v.pica`), `src/pc/main_pc.cpp`
  - `recomp-common/` (incl. Public Domain `lzma/`), `third_party/ymfm*` (`BSD-3-Clause`)
  - `games/dino/` (`game.cfg`, `entries.txt`, `entries.txt.z80` — address/register metadata only, zero ROM bytes)
  - `tools/` & `scripts/` (`recomp.py`, `m68k.py`, `guess.py`, `recompz80.py`, `z80.py`, `validate_roms.py`, `make_assets.py`, `prepare_sd.sh`, `reproduce_pc.sh`, `reproduce_3ds.sh`, `audit_public_tree.py`, sanitized `run_azahar_test.sh`)
  - `CMakeLists.txt`, `3ds/CMakeLists.txt` (sanitized), `3ds/CadillacsDinosaurs-Old3DS.rsf`

---

## 3. Automated Checks Executed Prior to Publication

| Check | Command | Outcome | Notes |
|---|---|---|---|
| **Static Security & License Audit** | `python3 scripts/audit_public_tree.py` | **PASS** | Verifies zero ROM/binary extensions, zero `/home/` paths, zero secrets/tokens, zero CPS-2 driver text bytes, and SPDX/copyright headers on sources |
| **Markdown Relative Link Integrity** | Python link check across all `*.md` | **PASS** | `0` broken local links or image embeds |
| **Clean Isolated Build (Linux PC + Parity)** | `./scripts/reproduce_pc.sh --verify` inside isolated `/tmp/cadillac-clean-test` | **PASS** | Extracted M68K/Kabuki Z80 from user ROMs, translated `62` M68K (`--guess`) + `2` Z80 files, `3,600`-frame block parity `15,422,587` blocks checked, `0` divergences, `0` interpreted instrs (`audio=16581e6ddb70f46d`, `pic_stream=218922818d0df117`) |
| **Clean Isolated Build (Old 3DS ARMv6K)** | `./scripts/reproduce_3ds.sh` inside isolated `/tmp/cadillac-clean-test` | **PASS** | Built `.elf`, `.smdh`, `.bnr`, `dist/CadillacsDinosaurs-Old3DS.3dsx` (`15M`), and `dist/CadillacsDinosaurs-Old3DS.cia` (`7.3M`) using portable `3DS.cmake` + standard `ndspInit()` path |
| **Git History Isolation** | `git init -b main` in standalone dir | **PASS** | Single clean initial commit; `0` imported private commits or blobs |
