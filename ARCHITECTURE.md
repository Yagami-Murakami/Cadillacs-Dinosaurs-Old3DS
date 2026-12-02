# Architecture — Cadillacs & Dinosaurs Recomp (Nintendo Old 3DS)

This document describes the actual architecture implemented in **V0.8 Final Optimization Edition**, verified directly against the C++, Python, and PICA200 shader sources in this repository.

---

## 1. Static Recompilation vs. Traditional Emulation

| Aspect | Traditional Emulator (Interpreter / JIT) | Static AOT Recompilation (`Cadillacs-Dinosaurs-Old3DS`) |
|---|---|---|
| **3DS Execution Model** | Fetches and decodes 68K/Z80 opcodes at runtime (or needs dynamic codegen RWX pages disallowed under stock 3DS Horizon OS). | `tools/recomp.py` and `tools/recompz80.py` translate reachable 68000 and Z80 routines ahead-of-time (AOT) into standard C++, compiled by `devkitARM` (`arm-none-eabi-gcc`) into native ARMv6K machine code. |
| **Instruction Dispatch** | Per-instruction decode switch / indirect dispatch overhead on every guest opcode. | Basic blocks grouped into C++ functions (`fn_XXXXXX(M68K&)` / `zfn_XXXX(Z80&)`), branching natively via C++ `goto` within routines and direct block table lookup (`kEntries` / `kZ80Entries`) at routine boundaries. |
| **Memory & Byte-Order** | Virtual bus callbacks and multi-step helpers per read/write. | Inline fast-paths checking 68K ROM/RAM ranges (`std::memcpy` + `__builtin_bswap16/32` → ARMv6K `ldrh`+`rev16` / `ldr`+`rev`) and 4 KiB Z80 page pointer tables (`readPages[16]` / `writePages[16]`). |
| **Hardware Portability** | Bound to host JIT backend architecture. | Pure C++20 runtime + portable ARMv6K target (`-march=armv6k -mtune=mpcore -mfloat-abi=hard -mfpu=vfp`), zero NEON or ARMv7 instructions. |

> **Interpreter Fallback:** An exact 68000/Z80 interpreter (`M68K::Interpret`, `Z80::Interpret`) remains present solely as a safety fallback and parity checker (`--cpu check`). In verified V0.7 and V0.8 tests (including `33,382` physical Old 3DS frames and `43,200` PC multi-character soak frames), `0` M68K and `0` Z80 instructions fell back to interpretation.

---

## 2. System Pipeline Overview

```mermaid
flowchart TB
    subgraph HOST["Host Build Pipeline (Generated Locally, Never Distributed)"]
        ROMS["User ROMs<br/>dino.zip + qsound.zip"] --> DUMP["dino_pc --dump-program<br/>Kabuki Key Solve + ROM Map"]
        DUMP --> RECOMP68["tools/recomp.py + guess.py<br/>M68K -> native_000..061.cpp"]
        DUMP --> RECOMPZ80["tools/recompz80.py<br/>Z80 -> z80_000..001.cpp"]
        ART["3ds/banner_art.jpg<br/>tools/make_assets.py"] --> BNR["SMDH + CBMD Banner + WAV"]
    end

    subgraph CORE0["Old 3DS ARM11 Core 0 (Simulation + PICA200 Command Submission)"]
        M68K["AOT M68K (12 MHz)<br/>runtime/native.h + machine/m68k.cpp"] --> BUS["CPS-1.5 Bus / CPS-A & CPS-B<br/>DMA Wait Timing + Video Slices"]
        Z80["AOT Z80 (8 MHz)<br/>sound/z80.h 4 KiB Pages + Z_IDLE_SPIN"] --> RING["Lock-Free SPSC Event Ring<br/>alignas(32) Cache-Isolated"]
        BUS --> PICA["PICA200 Scene Builder (video_3ds.cpp)<br/>1024x512 + 512x256 VRAM Atlases"]
        PICA --> TARGETS["Dual C3D_RenderTarget + 3x Linear VBO<br/>384x224 Centered 1:1 in 400x240"]
    end

    subgraph CORE1["Old 3DS ARM11 Core 1 (Dedicated Audio Thread)"]
        RING --> QS["QSound DSP16 HLE (dl-1425.bin)<br/>SMLAD 95-Tap FIR (116 B stack)"]
        QS --> NDSP["256-Sample Wavebufs x32<br/>OpenDSP / ndspInit() @ 24,038 Hz Stereo"]
    end

    RECOMP68 --> M68K
    RECOMPZ80 --> Z80
```

---

## 3. Motorola 68000 Static Recompilation & ARMv6K Optimizations

Implemented in [`tools/recomp.py`](tools/recomp.py), [`tools/m68k.py`](tools/m68k.py), [`tools/guess.py`](tools/guess.py), [`machine/m68k.h`](machine/m68k.h), [`runtime/native.h`](runtime/native.h), and [`runtime/recomp.cpp`](runtime/recomp.cpp):

1. **Reachability & Heuristic Discovery (`--guess`):**
   - Starting from reset vector + observed indirect/table jump entry points (`games/dino/entries.txt`), `recomp.py` walks fixed branches/calls and PC-relative switch tables (`find_tables`).
   - `tools/guess.py` runs `after()` and `tables(2)` discovery across valid instruction bounds, expanding *Cadillacs and Dinosaurs* coverage from `51,399` instructions (`2,368` entries) to **`98,296` instructions (`386,430` bytes) across `22,903` blocks / `4,997` routines / `62` C++ files**.
2. **32-bit Native Arithmetic & Inline Fast-Paths (`runtime/native.h`):**
   - `R8`/`R16`/`R32`/`W8`/`W16`/`W32` and stack helpers `P8`/`P16`/`P32` inline direct bounds checks against `c.rom`, `c.ram`, and `c.video`, converting big-endian 68000 words with `std::memcpy` + `__builtin_bswap16/32` (`ldrh`+`rev16` / `ldr`+`rev` on ARM11 with zero strict-aliasing UB). MMIO and slow writes dispatch to `[[gnu::noinline]] Read*Slow/Write*Slow`.
   - V0.8 replaced `uint64_t` flag intermediates in `Add`/`Sub`/`Logic` with pure 32-bit arithmetic, replaced looped shifts (`LSL`/`LSR`/`ASR`/`ROL`/`ROR`) with branchless direct masks, applied `[[gnu::always_inline]]` + `__builtin_expect` on hot helpers, and removed per-entry `static` guards in `GetTables()`.
3. **Production Telemetry Without Block Bloat:**
   - With `CADILLAC_ENABLE_BLOCK_STATS=OFF` (`CADILLAC_NO_BLOCK_STATS=1`), generated blocks omit 64-bit per-block counters (-904 KB `.text`), while `M68K::Run()` counts `nativeCalls` and `nativeCycles` at the single routine dispatch boundary (`fn(*this)`). Uncovered indirect targets dynamically invoke the interpreter and record missed addresses to `new_entries.txt` upon exit.
4. **ISA Selection (`-O2 -marm` + LTO):**
   - Empirical ARM11 toolchain tests showed `devkitARM` Thumb-1 cannot target `-mfloat-abi=hard` (`libctru`/`citro3d`), and `-O2 -marm` with `-flto=auto` outperforms `-Os` (+11.1% slower M68K) while fitting comfortably within Old 3DS memory compared to `-O3`.

---

## 4. Kabuki Decryption & Z80 Static Recompilation

Implemented in [`machine/kabuki.cpp`](machine/kabuki.cpp), [`tools/recompz80.py`](tools/recompz80.py), [`tools/z80.py`](tools/z80.py), [`sound/z80.h`](sound/z80.h), [`runtime/native_z80.h`](runtime/native_z80.h), [`runtime/recomp_z80.cpp`](runtime/recomp_z80.cpp), and [`machine/machine.cpp`](machine/machine.cpp):

1. **Accelerated Key Solving & Persistent SD Cache (`machine/kabuki.cpp`):**
   - *Cadillacs and Dinosaurs* encrypts its Z80 audio program (`cd_q.5k`) with Capcom's Kabuki cipher (`0x0000–0x7FFF` M1 opcodes vs data XOR/bit-swap cipher).
   - On cold boot without cache, `FindKabukiKey()` solves the key from known QSound Z80 startup patterns using a flat 8 KiB `validDT` bitset lookup table (`-66.6%` solver time in V0.8) and persists `kabuki_fe050922.key` onto SDMC for instant warm boots (`~2.4 s` in Azahar).
2. **4 KiB Page Pointers & Spin-Loop Coalescing:**
   - `Z80` divides its 64 KiB address space into `readPages[16]` / `writePages[16]` of 4 KiB blocks, updating bank slots `8..11` only on QSound bank writes (`0xD003`) instead of resyncing every scanline.
   - `Rd`, `Wr`, `Read16`, `Write16`, `Push`, `Pop`, `Alu`, `Inc`, `Dec`, `Add16`, `Condition`, `ExchangeAF`, and `Exx` are force-inlined.
   - `recompz80.py` coalesces `cycles` and `refresh` increments across basic blocks and replaces pure busy-wait loops (`Z_IDLE_SPIN` at `0x00A1`, `0x00BE`, `0x0A14`) with `O(1)` time advancement until `budget`.
   - `Machine::RunSound()` skips unnecessary `m_sampleAt` breaks while the Z80 sits in QSound normal polling state without pending writes, flushing `AdvanceAsyncQSoundSamples()` cleanly right before register commits (`0xD002`) or ready-bit reads (`0xD007`).

---

## 5. Memory Architecture (Old 3DS `64 MiB` Budget)

Implemented in [`src/3ds/main_3ds.cpp`](src/3ds/main_3ds.cpp) and [`3ds/CadillacsDinosaurs-Old3DS.rsf`](3ds/CadillacsDinosaurs-Old3DS.rsf):

- **Application Mode:** `SystemMode: 64MB` (`MaxCpu: 0x9E`), enabling access to Core 0 and Core 1 (`AffinityMask: 0x03`, `IdealProcessor: 0`).
- **Custom Heap Split (`__system_allocateHeaps`):** Reserves **6 MiB linear RAM** (`MEMOP_ALLOC_LINEAR`) for GPU VBOs, PICA200 staging textures, and NDSP stereo sample wavebuffers, granting the entire remaining committed application RAM (`~20+ MiB` / `~44.7 MB` observed total `BootMem` heap under Luma3DS) to standard `malloc`.
- **Lazy Chunky Framebuffer Allocation:** In default PICA200 mode, the legacy 8 MiB `m_chunkyGraphics` software buffer is **not** allocated, saving `~8.4 MiB` of Old 3DS heap (`PostInitMem` leaves `~31.3 MiB` heap + `~2.04 MiB` linear + `~4.38 MiB` VRAM free on physical console `port.log`).
- **APT Core 1 Quota:** Calls `APT_SetAppCpuTimeLimit()` probing `{80, 75, 70, ...}%`, receiving **`80%`** Core 1 time in observed logs, and dynamically drops to `30%` on `APTHOOK_ONSUSPEND` / `ONSLEEP` before flushing dirty `dino.eeprom` to SDMC.

---

## 6. PICA200 Hardware Rendering Pipeline

Implemented in [`src/3ds/video_3ds.cpp`](src/3ds/video_3ds.cpp), [`src/3ds/dino_video.v.pica`](src/3ds/dino_video.v.pica), and [`video/video.cpp`](video/video.cpp):

1. **Direct Bitplane-to-Morton Texture Atlases (Zero Whole-Screen Swizzle):**
   - Two `GPU_RGBA5551` VRAM atlases hold decoded CPS-1.5 tiles in native 8×8 Morton Z-order:
     - **Atlas 16×16 (`1024×512`, `2,048` slots):** Sprites (Objects), Scroll 2, and Scroll 3 (`16×16` quadrants).
     - **Atlas 8×8 (`512×256`, `2,048` slots):** Scroll 1 (`8×8` characters).
   - Cache misses convert raw CPS-1 4bpp bitplanes directly into Morton 8×8 pixels via precomputed LUT `s_expandByte[256]` + `m_palette5551[0xC00]` using **32-bit tile+palette keys** (`MakeKey16`/`MakeKey8`), `alignas(16)` `AtlasSlotMeta` (`16 B` = 2 slots per ARM11 L1 cache line), per-subpalette dirty revisions `m_palGroupRev[192]`, and a 256-entry L0 direct cache enabled selectively for Scroll layers (`UseL0=true`).
   - Only dirty tile rows in linear staging memory flush via `GSPGPU_FlushDataCache` + `C3D_SyncTextureCopy` (~`10 KB` DMA/frame vs `229 KB` for legacy software frames), yielding a **99.6% hit rate** (`0.05 ms` swizzle).
2. **CPS-1.5 Layering, Priorities & Mid-Frame Slices:**
   - Preserves backdrop color, Scroll 1/2/3 (`rowScroll` scanline run coalescing, X/Y flips, empty-tile skipping), Object priority levels (`0..3`), and high-priority foreground mask replays (`HighQuad` masked redraws after sprites) across mid-frame `OnSliceThunk` callbacks triggered only when active CPS registers change (`TouchesActiveVideoCps1()`).
3. **Async Triple-Buffered Presentation:**
   - Uses **dual VRAM `C3D_RenderTarget` buffers** (`400×240`, `GPU_RB_RGB565`) alternating every frame, paired with **triple-buffered linear VBOs** (`12,288` quads max) bound to custom PICA200 vertex shader `dino_video.v.pica`.
   - Submits via `C3D_FrameBegin(C3D_FRAME_NONBLOCK)` (V0.7+ removed the synchronous VBlank spin-wait before submission, reducing `gpuw_ms` to `0.01 ms`).
   - Legacy CPU `Software` renderer remains selectable live from the bottom-screen menu or `diag-mode.txt=software` as a bit-exact verification baseline.

---

## 7. QSound DSP16 HLE & Core 1 Audio Offload

Implemented in [`sound/qsound.h`](sound/qsound.h), [`sound/qsound.cpp`](sound/qsound.cpp), and [`src/3ds/audio_3ds.cpp`](src/3ds/audio_3ds.cpp):

- **Two-Core Isolation (`alignas(32)`):** Core 0 enqueues QSound register writes (`WriteRegister`) and sample advancement targets into a lock-free `4,096`-entry ring (`m_evRing`), isolated on separate 32-byte ARM11 cache lines from Core 1's synthesis counters (`m_evRead`, `m_curSample`, `m_underruns`, `m_submitted`).
- **FIR Filter & ARMv6K `SMLAD`:** Runs QSound HLE (`24,038 Hz` stereo) against user-supplied `dl-1425.bin` tables (`16` PCM voices + `3` ADPCM voices + stereo wet/dry delay/echo + `95`-tap FIR filter). In V0.8:
  - Eliminated the `firHist` stack buffer (reducing `QSound::StepBlock` stack frame from **`1,836 B` → `116 B`** and eliminating `memcpy` calls),
  - Placed `alignas(4)` on `Fir::taps[96]` and `Fir::delayLine[96]`,
  - Force-inlined `VoiceUpdate`, `AdpcmUpdate`, `EchoApply`, `FirApply`, and `DelayApply` (`0` `bl` calls inside `kStateNormal1` in `qsound.o`), using dual-accumulator `smlad` ARMv6K SIMD pairs (`__ARM_FEATURE_SIMD32`).
- **Audio Output:** Submits `32 × 256`-sample wavebufs via `libctru` NDSP (`ndspInit`), linking **OpenDSP** optionally at CMake configure time when present, and automatically priming silence only after the first active audio target.

---

## 8. Frame Pacing, Synchronization & Old 3DS Constraints

Implemented in [`src/3ds/main_3ds.cpp`](src/3ds/main_3ds.cpp):

- **Arcade Cadence Locking:** Interactively paces each completed frame to CPS-1's exact **`59.637403 Hz`** (`kArcadeFrameTicks = SYSCLOCK_ARM11 / 59.637403`, `~16.768 ms/frame`) using `svcSleepThread(remNs - 300000)` wakeup margin and `8.0×` spiral-of-death reset guard.
- **Honest Time Separation:** Excludes time spent inside the bottom-screen pause menu (`pauseMenuTicks`) and HOME/sleep suspensions (`g_suspendTicks`) from active `avg_fps`, while still reporting full `wall_fps` separately.
- **Physical Old 3DS Limitations:**
  - Dual-core ARM11 MPCore @ `268 MHz` (no L2 cache, `16 KB` L1 I-cache / `16 KB` L1 D-cache per core, no NEON), requiring tight L1 I-cache code footprint (`-O2` chosen over `-O3`) and strict cacheline padding (`alignas(32)`).
  - Unthrottled cold Kabuki key solving + large ZIP decompression on slow Old 3DS SD card + single-core Z80 bursts (`3.130 ms`) and M68K bus-timing emulation (`6.708 ms`) still leave cold boot at `~9.3 s` (`~2.4 s` warm) and occasional spikes during heavy transitions (`p99 = 22.05 ms`, `231` audio underruns / `1,400` missed VBlanks in the `33,382`-frame hardware log).
