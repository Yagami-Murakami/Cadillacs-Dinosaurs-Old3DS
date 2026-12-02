# Performance & Hardware Telemetry — V0.4 to V0.8

All physical console figures below come directly from execution logs captured on **stock Nintendo Old 3DS hardware** (no overclock, zero frameskip). PC Linux parity runs and Azahar emulator regressions are labeled explicitly and kept separate from physical hardware measurements.

![FPS & Simulation Capacity Evolution](benchmarks/fps_evolution.png)

![Frame Time & Subsystem Breakdown](benchmarks/frame_time_breakdown.png)

---

## 1. Understanding the Metrics

Because the PICA200 pipeline submits frames asynchronously and locks presentation to the arcade refresh rate (`59.6374 Hz` / `16.768 ms`), three distinct throughput metrics are reported:

1. **Effective Active FPS (`avg_fps`):** Real frames rendered & presented divided by active gameplay seconds (`total_s`, excluding pause menu & HOME sleep).
2. **Wall FPS (`wall_fps`):** Total frames divided by complete wall-clock session duration (`wall_s = total_s + pause_s`).
3. **Simulation Capacity (`sim_fps` = `1000 / sim_ms`):** Maximum frame rate Core 0 could theoretically achieve without VSync/pacing waits (`sim_ms` covers M68K, Z80, CPS-A/B logic, and PICA200 scene construction). Keeping `sim_fps > 59.64` (`sim_ms < 16.77 ms`) gives Core 0 headroom for complex scenes and OS jitter.

---

## 2. Physical Old 3DS Progression (V0.4 → V0.8 FINAL)

| Release | Active FPS | Wall FPS | Sim Capacity | `sim_ms` | M68K (ms) | Z80 (ms) | Video (ms) | QSound C1 (ms) | Swizzle (ms) | GPU Wait (ms) | Cache Hit | Frames | M68K / Z80 Interp | Underruns |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| **V0.4** *(SW baseline)* | **19.74** | — | — | 42.84 | 17.682 *(1)* | 6.195 | 24.099 | 9.574 | 2.28 | — | — | 3,907 | 8,546 / 0 | 3,624 |
| **V0.6** *(PICA200 HW)* | **41.63** | — | 69.34 FPS | 14.42 | — | — | — | 6.516 | 2.65 *(2)* | 3.32 | 99.5% | 54,168 | 4,038,981 / 0 | 1,252 |
| **V0.7** *(Async + Guess)* | **58.10** | — | 73.87 FPS | — | 7.294 | 4.074 | — | 7.978 | 0.05 | 0.01 | 99.7% | — | **0 / 0** | 194 |
| **V0.8 FINAL** | **58.91** | **57.75** | **83.13 FPS** | **12.03** | **6.708** | **3.130** | **2.077** | **6.168** | **0.05** | **0.01** | **99.6%** | **33,382** | **0 / 0** | **231** |

- **Overall Speedup (V0.4 → V0.8):** `+198.4%` (`2.98×` effective frame rate: `19.74 FPS → 58.91 FPS`).
- **Frame Simulation Time:** Dropped `-71.9%` (`42.84 ms → 12.03 ms`).

*(1) V0.4 M68K telemetry included `~5.14 ms` of mid-frame video rendering inside `FlushMidFrameVideo()`; separated cleanly from V0.6 onward.*  
*(2) V0.6 `swz_ms` timed all of `EmitGpuSlice()` (scene building + encoding); split cleanly into `swz_ms` (`0.05 ms`) vs `build_ms` (`1.90 ms` in V0.8) from V0.7 onward.*

---

## 3. Full V0.8 Physical Old 3DS Log Audit

Recorded from [`benchmarks/port_v0.8_old3ds.log`](benchmarks/port_v0.8_old3ds.log):

- **Session Duration:** `33,382` frames (`33,382` simulated / `33,382` rendered / `33,382` presented, **0 frameskip**) over `566.643 s` active gameplay (`578.038 s` wall, `11.395 s` pause).
- **Frame Latency Percentiles (steady state):** `steady_p50 = 14.67 ms`, `steady_p95 = 17.95 ms`, `steady_p99 = 22.01 ms`.
- **Frame Time Histogram (`hist_ms`):**
  - `< 10 ms`: `211` frames (`0.6%`)
  - `10–14 ms`: `10,371` frames (`31.1%`)
  - `14–16.77 ms`: `19,655` frames (`58.9%`) → **`90.6%` of frames under `16.77 ms` budget**
  - `16.77–20 ms`: `2,525` frames (`7.6%`)
  - `20–33.4 ms`: `503` frames (`1.5%`)
  - `> 33.4 ms`: `117` frames (`0.4%`)
- **Static Execution Coverage:** `55,691,309` M68K native routine calls (`5,776,085,430` cycles, **`0` interpreted**), `10,287,881` Z80 native calls (`4,341,757,297` cycles, **`0` interpreted**).
- **PICA200 Stats:** `11` draw calls/frame avg, `905` quads/frame, `29,960,180` atlas hits vs `109,845` misses (**`99.6%` hit rate**), `10,146 B` texture DMA/frame, `6` mid-frame slices/frame.
- **Audio & Boot:** `OpenDSP` active on Core 1 (`80%` APT CPU time granted), `52,567` NDSP buffers submitted, `231` underruns, `1,400` missed VBlanks (`33,916` elapsed), cold ROM load `9.305 s` (`5.180 s` Kabuki solve).
- **Memory (`BootMem` → `PostInitMem`):** Heap `44.76 MB` → `32.79 MB` free (`2.14 MB` linear RAM free, `4.60 MB` VRAM free).

---

## 4. PC Deterministic Parity & Azahar Pre-Validation

While PC and emulator runs never replace physical hardware metrics, they validate correctness:
- **PC Block-Parity Checker (`dino_pc_check --cpu check`, `3,600` frames):** `15,962,011` attract blocks and `15,422,587` auto-play blocks checked against the interpreter with **0 mismatches** (`audio=16581e6ddb70f46d`, `pic_stream=218922818d0df117`).
- **PC Extended Multi-Character Soak (`43,200` frames):** `attract` (`7,200f`) plus `jack`, `mustapha`, `hannah`, and `mess` (`9,000f` each) completed with **`0` interpreted M68K or Z80 instructions** (`768–1,067 sim_fps`).
- **Azahar Old 3DS (`is_new_3ds=false`, post icon/banner rebuild `120f` smoke):** `exit: 0`, `m68k_int=0`, `z80_int=0`, `hit_rate=99.9%`. Full `1,200f` V0.8 `full` Azahar run archived in [`docs/V0.8_REPORT.md`](docs/V0.8_REPORT.md).
