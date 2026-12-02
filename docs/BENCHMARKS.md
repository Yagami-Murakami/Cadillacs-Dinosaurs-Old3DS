# Benchmarks e Medições

> [!NOTE]
> Apenas medições executadas e observadas diretamente neste ambiente são registradas aqui. Números de Old 3DS só serão preenchidos a partir da V0.2+ com execução real ou em hardware físico.

## V0.1 — Baseline Linux x86_64 (Host PC)

**Data:** 2026-12-01  
**Build:** `Release` (`g++ 14.2.0`, C++20, AOT 68000 + Z80)

| Modo | Rota (3.600 frames) | Tempo (s) | FPS Simulado | 68000 Nativas / Interp | Z80 Nativas / Interp |
|---|---|---:|---:|---:|---:|
| `interp` | Autoplay | 9,1028 | 395,48 | `0` / `39.591.031` | `0` / `51.561.507` |
| `blocks` | Autoplay | 8,9678 | 401,44 | `0` / `39.591.032` | `0` / `51.561.081` |
| `native` | Autoplay | 6,7670 | 532,00 | `49.539.122` / `0` | `65.920.460` / `0` |
| `check` | Autoplay | 11,3890 | 316,09 | `49.539.122` / `0` (`15.422.030` blocos checados) | `65.920.460` / `0` |
| `check` | Attract | 11,0952 | 324,46 | `47.065.884` / `0` (`15.899.743` blocos checados) | `72.590.275` / `0` |

*Observação:* No host x86_64 com renderização por linha em software (`video/video.cpp`) + síntese QSound FIR de 95 taps (`dl-1425.bin`), o tempo de parede inclui rasterização e DSP (`m68k=0,155 ms`, `z80=0,096 ms`, `qsound=0,205 ms`, `video=1,325 ms` na média de 480 frames).

## V0.2 — Baseline Old 3DS (Azahar `is_new_3ds=false`, ARMv6K `-O2`)

> [!WARNING]
> Medições coletadas no emulador Azahar com perfil Old 3DS (`is_new_3ds=false`). Hardware físico Old 3DS pode apresentar variações de banda/PICA200/DSP e será medido separadamente.

- **ELF:** `text=4.819.992 B`, `data=10.240 B`, `bss=164.508 B`, `dec=4.994.740 B` (`.3dsx` `4,7 MB`).
- **Heap disponível pós-boot:** `89.324.200 B` livres (`~85,2 MiB`), `linearFree=5.216.256 B` (`~5,0 MiB`), `APT_SetAppCpuTimeLimit(75)`.
- **Tempo de carga de ROMs (`dino.zip` + `qsound.zip`):** boot frio `14.364,1 ms` (inclui `FindKabukiKey` ARM11); boot quente com `kabuki_fe050922.key` em SD: `3.366,5 ms`.
- **Rota 480 frames attract (`sim_ms` total médio `66,31 ms/frame`, `blit_ms=3,36 ms`, `avg_fps=11,91` com hash de stream habilitado):**
  - **68000 (AOT ARMv6K):** `5,188 ms/frame` (`6.818.282` nativas, `0` interpretadas)
  - **Z80 (AOT ARMv6K):** `3,347 ms/frame` (`9.579.365` nativas, `0` interpretadas)
  - **QSound HLE (Core 0, antes do offload V0.4):** `8,615 ms/frame`
  - **Vídeo software por scanline (`video/video.cpp`):** **`46,354 ms/frame` (~70% do tempo de Core 0)**

**Conclusão diagnóstica para V0.3/V0.4:** Os dois processadores recompilados (`m68k + z80`) consomem juntos apenas `8,535 ms/frame` no perfil ARM11 do Azahar. O gargalo principal é o renderizador de vídeo em software linha-a-linha (`46,35 ms/frame`), seguido pelo QSound no Core 0 (`8,62 ms/frame`).

## V0.3 — Otimização de Vídeo CPS-1.5 + Citro2D/PICA200 (PC e Azahar Old 3DS)

- **Validação bit-exata no PC pós-otimização (`whole-frame` + `FlushMidFrameVideo`):**
  - 480f attract: `wall_s=0,4517` (`1062,73 sim_fps`), `pic_stream=c43f4874b4982587` (**idêntico à V0.1/V0.2**), `video=0,147 ms/frame`.
  - 3600f autoplay: `wall_s=5,1350` (`701,07 sim_fps`), `pic_stream=218922818d0df117` (**idêntico à V0.1/V0.2**), `video=0,555 ms/frame`.
- **Azahar Old 3DS (`is_new_3ds=false`, `-O2`/`-O3`, 480f attract, RGB565 + Citro2D):**
  - `avg_fps`: `38,24 FPS` (subiu de `11,91 FPS` na V0.2 — ganho de **3,2×**, ainda com QSound no Core 0)
  - `sim_ms`: `25,03 ms` (`m68k=6,908 ms`, `z80=3,340 ms`, `qsound=8,606 ms`, **`video=5,125 ms`** vs `46,354 ms` na V0.2)
  - `present_ms` (Citro2D double-buffered Morton RGB565 `512×256`): **`0,97 ms`** (`swz_ms=0,50 ms`, `gpu_ms=0,25 ms`) vs `3,36 ms` na V0.2
  - `final_pic565=b485652b085ac188`, `m68k_int=0`, `z80_int=0`
  - Nota: Soma atual sem QSound no Core 0 (`m68k + z80 + video + present`) = `16,34 ms/frame` (~próximo ao limite de `16,77 ms`); na V0.4 faremos offload de áudio para o Core 1 e otimizaremos 68000/video/QSound para ganhar folga real de CPU.

## V0.4 — Offload QSound Core 1 (OpenDSP/NDSP) & Matriz de Otimização ARM11

### Comparativo de Compilação ARMv6K (Azahar `is_new_3ds=false`, `480f` / `1200f`)

| Config (68000/Z80 + LTO) | Frames | ELF `.text` | `.3dsx` | `avg_fps` | `sim_ms` | `present_ms` | `m68k` (ms) | `z80` (ms) | `video` (ms) | `qsound_c1` (ms) | `p50` / `steady_p95` (ms) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `-Os` (sem LTO) | 480 | — | 4,8 MB | 62,52 | 14,89 | 0,97 | 6,992 | 3,099 | 5,196 | 4,365 | `12,79` / — |
| `-O2` (sem LTO) | 480 | `6.778.480` | — | 67,31 | 13,75 | 0,97 | 5,858 | 3,104 | 5,196 | 4,383 | `11,79` / — |
| **`-O2` + LTO (escolhido)** | 480 | `7.690.048` | `7,5 MB` | **71,19** | **12,95** | **0,97** | 5,611 | 2,588 | 5,042 | 4,371 | `11,16` / — |
| **`-O2` + LTO (estendido)** | 1200 | `7.690.048` | `7,5 MB` | **70,43** | **13,17** | **0,97** | **4,560** | **2,594** | **5,436** | **4,383** | `14,44` / **`14,95`** |
| `-O3` + LTO | 480 | `8.113.400` | `7,9 MB` | 71,14 | 12,96 | 0,97 | 5,626 | 2,585 | 5,036 | 4,373 | `11,18` / `27,05` |

### Detalhes de Execução V0.4 (`-O2 + LTO`, 1.200 frames Azahar Old 3DS)
- **Decisão:** `-O2 + LTO` empatou/superou `-O3 + LTO` em desempenho (`12,95` vs `12,96 ms`) com `423 KB` a menos de `.text` na L1 I-cache ARM11 (`7,5 MB` `.3dsx`, `86,4 MB` heap livre).
- **Orçamento 16,77 ms:** `sim_ms + present_ms = 14,14 ms` médio (`steady_p95 = 14,95 ms`, `steady_p99 = 29,01 ms` devido a quadros raros de boot/transição).
- **Áudio:** `OpenDSP` ativo (`24038 Hz` estéreo, buffers `256` frames, `ev_drop=0`, `dsp_drop=0`, `submitted=1586`, `discarded=309` por exceder 60 Hz no benchmark sem VSync, `underruns=15` concentrados no arranque inicial; validação contínua em hardware real pendente para V0.5).
- **Cobertura nativa (1.200f):** `m68k_nat=15.871.214` (`m68k_int=0`), `z80_nat=24.121.302` (`z80_int=0`).

## V0.5 / V1.0 — Soak Multi-Personagem PC (43.200 frames) & Validação Final Old 3DS

### Soak PC Linux x86_64 (`2.368` entries, `51.399` instruções 68000, emissão nativa `DIVU`/`DIVS`)

| Rota | Frames | Tempo (s) | FPS Simulado | 68000 Nativas / Interp | Z80 Nativas / Interp | `pic_stream` | `audio` |
|---|---:|---:|---:|---:|---:|---|---|
| `attract` | 7.200 | 8,3179 | 865,60 | `95.200.320` / **`0`** | `145.295.842` / **`0`** | `dbf8865755032dff` | `a5da221a28a85225` |
| `jack` (`soak_jack.txt`) | 9.000 | 13,6349 | 660,07 | `129.699.313` / **`0`** | `163.796.981` / **`0`** | `ee6887dba854348a` | `203cf0aab53d98c2` |
| `mustapha` (`soak_mustapha.txt`) | 9.000 | 14,0157 | 642,14 | `128.243.578` / **`0`** | `163.869.484` / **`0`** | `217585c69ba8900b` | `29e553b54f8bf44f` |
| `hannah` (`soak_hannah.txt`) | 9.000 | 13,6484 | 659,42 | `130.700.516` / **`0`** | `164.197.838` / **`0`** | `577137ebe9ff61e4` | `c6f1b8742466f716` |
| `mess` (`soak_mess.txt`) | 9.000 | 13,8679 | 648,98 | `131.019.884` / **`0`** | `164.011.888` / **`0`** | `1126789571a57478` | `40fcb5eec5a35eed` |

- `dino_pc_check --cpu check` (`3.600` frames): `15.422.047` blocos verificados sem divergência (`interp_instrs=0`), `audio=16581e6ddb70f46d`, `pic_stream=218922818d0df117`.

### Build V1.0 Old 3DS (`.3dsx` + `.cia`) no Azahar (`is_new_3ds=false`, `-O2 + LTO`)
- **Artefatos:** `CadillacsDinosaurs-Old3DS.elf` (`text=7.874.100 B`, `data=10.256 B`, `bss=178.380 B`, `dec=8.062.736 B`), `.3dsx` (`7,7 MB`), `.cia` (`3,9 MB`, `header=8224`, `content=4.009.984 B`, UniqueId `0xD35C1`).
- **Boot frio (1.200 frames):** `ROMs loaded in 14.330,7 ms`, `avg_fps=70,43`, `sim_ms=13,17`, `present_ms=0,97` (`swz_ms=0,50`, `gpu_ms=0,25`), `steady_p50=14,45 ms`, `steady_p95=14,95 ms`, `steady_p99=29,00 ms`, `m68k=4,560 ms`, `z80=2,596 ms`, `qsound_core0=0,000 ms`, `video=5,434 ms`, `qsound_core1=4,371 ms`, `OpenDSP`, `ev_drop=0`, `dsp_drop=0`, `m68k_int=0`, `z80_int=0`, `dino.eeprom` salva.
- **Boot quente (300 frames reutilizando SDMC):** `ROMs loaded in 3.333,1 ms` (hit em `kabuki_fe050922.key`), `[v0.3] Loaded dino.eeprom`, `avg_fps=76,35`, `sim_ms=12,08 ms`, `final_pic565=99021ceefe2d2407`, `m68k_int=0`, `z80_int=0`.
- **Hardware físico Old 3DS / 2DS:** Pendente de medição real no console via `SD-PRONTO/LEIA-ME_HARDWARE.txt` (números de Azahar não substituem hardware real).

## V0.6 Performance Edition — PICA200 HW + 68K/Z80/QSound/Memória (Azahar & PC)

> [!WARNING]
> Baseline de hardware físico anterior à V0.6 (3.907 frames): `19,74 FPS`, `sim_ms=42,84 ms`, `m68k=17,682 ms` (com sobreposição de ~5,14 ms do vídeo mid-frame), `z80=6,195 ms`, `video=24,099 ms`, `qsound_c1=9,574 ms`, `underruns=3.624`. Os números abaixo medem a V0.6 no PC e no Azahar Old 3DS (`is_new_3ds=false`); o FPS no Old 3DS físico será registrado somente após teste real do pacote `SD-PRONTO-V0.6/`.

### Matriz de Compilação ARMv6K V0.6 (`1.200` frames Azahar Old 3DS, `CADILLAC_ENABLE_BLOCK_STATS=OFF`)

| Config (`cadillac_recompiled_3ds`) | ELF `.text` | Heap Livre Pós-Init | `avg_fps` | `sim_ms` | `steady_p50` / `steady_p95` | `m68k` (ms) | `z80` (ms) | `video` (ms) | `qsound_c1` (ms) |
|---|---:|---:|---:|---:|---|---:|---:|---:|---:|
| **`-O2 -marm` + LTO (Produção)** | `7.185.320 B` | `74,8 MB` | `147,59` | `6,08` | `5,73` / `5,92` | `2,549` | `0,932` | `1,554` | `2,985` |
| `-O3 -marm` + LTO | `7.782.024 B` | — | `148,96` | `6,03` | `5,67` / `5,86` | `2,515` | `0,912` | `1,556` | `2,987` |
| `-Os -marm` + LTO | `4.933.580 B` | `77,1 MB` | `139,29` | `6,50` | `6,14` / `6,33` | `2,857` | `1,037` | `1,556` | `2,987` |
| `-O2 -marm` sem LTO | `7.339.572 B` | `74,7 MB` | `141,93` | `6,36` | `6,01` / `6,20` | `2,748` | `0,977` | `1,570` | `2,998` |
| `-O2`/`-Os -mthumb` | N/A | — | — | — | — | — | — | — | Incompatível (`Thumb-1 hard-float VFP ABI`) |

### Execução Final V0.6 e Modos Diagnósticos (`-O2 -marm + LTO`, `CADILLAC_ENABLE_BLOCK_STATS=OFF`)

| Modo (`1.200` frames Azahar) | `avg_fps` | `sim_ms` | `present_ms` | `steady_p50` / `steady_p95` / `steady_p99` | `dc` / `quads` / `dma_B` | `qsound_c1` / `underruns` | Hash Estado |
|---|---:|---:|---:|---|---|---|---|
| **`full` (`PICA200`)** | `147,80` | `6,08` | `0,64` | `5,73` / `5,91` / `28,02` | `11` / `436` / `1.140` (`hit=99,9%`) | `2,989 ms` / `22` | `978fe24613ebb9ce` |
| `no-render` | `191,52` | `5,17` | `0,00` | `5,05` / `5,13` / `7,01` | `0` / `0` / `0` | `3,002 ms` / `0` | `978fe24613ebb9ce` |
| `no-present` | `163,26` | `6,08` | `0,01` | `5,22` / `5,40` / `24,27` | `11` / `436` / `0` | `2,991 ms` / `8` | `978fe24613ebb9ce` |
| `no-audio-out` | `147,77` | `6,08` | `0,64` | `5,73` / `5,92` / `28,04` | `11` / `436` / `1.140` | `3,020 ms` / `0` | `978fe24613ebb9ce` |
| `software` (ref. legado) | `87,60` | `10,31` | `1,05` | `11,62` / `12,15` / `26,28` | `1` / `1` / `229.376` | `2,958 ms` / `17` | `978fe24613ebb9ce` (`pic565=f7861f3a41241bb1`) |

- **Boot frio / quente V0.6:** `13.425,8 ms` frio / **`2.428,2 ms` quente** (`300f` com `kabuki_fe050922.key` e `dino.eeprom`, `avg_fps=118,59`, `steady_p50=5,58 ms`).
- **PC Linux (`3.600f` `--auto-play` pós-V0.6):** `dino_pc_check` (`15.422.047` blocos, `interp_instrs=0`, `0` divergências) e `dino_pc` (`802,22 sim_fps`, `wall_s=4,4876`, `audio=16581e6ddb70f46d`, `pic_stream=218922818d0df117`).
- Veja análise detalhada de cada etapa em [V0.6_REPORT.md](V0.6_REPORT.md).

## V0.7 Extreme Performance Edition — Auditoria Real, Pipeline Assíncrono & Otimizações

> [!NOTE]
> A V0.6 alcançou `41,63 FPS` médios (`sim_fps=69,34`, `sim_ms=14,42 ms`, `54.168` frames) em hardware físico Old 3DS. As medições V0.7 abaixo são de PC Linux e Azahar (`is_new_3ds=false`); resultados reais da V0.7 no console serão adicionados após teste de `SD-PRONTO-V0.7/`.

### Comparativo `-O2` vs `-Os` (`62` arquivos M68K `--guess`, `1.200` frames Azahar Old 3DS)

| Config M68K (`-marm + LTO`) | ELF `.text` | `avg_fps` | `sim_ms` | `m68k` (ms) | `z80` (ms) | `video` (ms) | `qsound_c1` (ms) |
|---|---:|---:|---:|---:|---:|---:|---:|
| **`-O2` (Produção V0.7)** | `12.040.740 B` | **`150,74`** | **`5,93`** | **`2,678`** | `0,941` | `1,276` | **`2,964`** |
| `-Os` (descartado) | `8.184.532 B` | `144,70` | `6,23` | `2,973` | `0,939` | `1,277` | `2,982` |

### Progressão A/B V0.7 (`1.200` frames Azahar Old 3DS, `full`)

- **Stage 1 (`--guess` `98.296` instrs + telemetria separada):** `avg_fps=144,94`, `sim_ms=6,21`, `swz_ms=0,01`, `build_ms=1,50` (`s1=0,510 s2=0,296 s3=0,116 obj=0,512`), `m68k_calls=2.455.381` (`m68k_int=0`), `z80_calls=365.396` (`z80_int=0`).
- **Stage 2B + 2B2 (`AtlasSlotMeta` 16B + L0 seletivo + 32-bit key + `bswap32` + direct VBO):** `build_ms` caiu **`1,50 -> 1,25 ms`** (`s1=0,369`, `s2=0,212`, `s3=0,093`, `obj=0,511`), `avg_fps=150,46`.
- **Stage 3A (Z80 coalescing):** `z80` caiu `0,964 -> 0,940 ms`, `sim_ms=5,93`, `avg_fps=151,00`.
- **Stage 4 Final (`audio_3ds` cache-line split + `200`-sample buffers + `QSound::StepBlock` FIR contíguo duplo `SMLAD`):** `avg_fps=150,74`, `steady_p50=5,59 ms`, `steady_p95=5,75 ms`, `qsound_c1=2,964 ms`, `underruns` em turbo caiu `22 -> 15`, `hash=978fe24613ebb9ce`.
- **Modos de regressão (`300f`):** `software` (`avg_fps=92,56`, `pic565_hash=99021ceefe2d2407`, `hash=65472027d4097e12`) e `legacy-sync` (`avg_fps=118,08`, `hash=65472027d4097e12`).
- **PC Linux V0.7 (`3.600f`):** `dino_pc_check --cpu check` em attract (`15.962.011` blocos, `0` divergências) e `--auto-play` (`15.422.587` blocos, `0` divergências) + soak 4 personagens (`interp_instrs=0` em todos).
- **Hardware físico Old 3DS V0.7:** `58,10 FPS` reais (`100%` recompilação estática, `0` interp, `0` frameskip, `M68K=7,294 ms`, `Z80=4,074 ms`, `QSound=7,978 ms`, `underruns=194`, `vb_miss=1.780`, carga ROM `17,79 s`, `swz_ms=0,05 ms`, `gpuw_ms=0,01 ms`, cache `99,7%`).
- Veja relatório completo em [V0.7_REPORT.md](V0.7_REPORT.md).

## V0.8 Final Optimization Edition — Refinamento ARM11 (QSound, Z80, M68K, Kabuki & Pacing)

> [!NOTE]
> As medições V0.8 abaixo foram coletadas no PC Linux (`43.200` frames) e no Azahar Old 3DS (`is_new_3ds=false`). Os números reais da V0.8 em hardware físico Old 3DS serão adicionados após teste de `SD-PRONTO-V0.8/`.

### Progressão A/B no Azahar Old 3DS (`is_new_3ds=false`, `1.200` frames `full`, `-O2 -marm + LTO`)

| Etapa | Boot ROM (ms) | `avg_fps` | `sim_ms` | `present_ms` | `m68k` (ms) | `z80` (ms) | `video` (ms) | `qsound_c1` (ms) | `steady_p50` / `p95` | Hash |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---|---|
| **V0.7 Final** | `13.425,8` | `150,74` | `5,93` | `0,64` | `2,678` | `0,941` | `1,276` | `2,964` | `5,59` / `5,75` | `978fe24613ebb9ce` |
| **Step 1** (QSound FIR/stack + `Audio3ds`) | `13.425,8` | `151,24` | `5,93` | `0,64` | `2,674` | `0,934` | `1,277` | `2,965` | `5,58` / `5,72` | `978fe24613ebb9ce` |
| **Step 2** (Z80 pages/inline/batch) | `13.425,8` | `154,64` | `5,78` | `0,64` | `2,670` | **`0,796`** | `1,276` | `2,971` | `5,46` / `5,61` | `978fe24613ebb9ce` |
| **Step 3** (M68K 32-bit/inline) | `13.425,8` | `156,66` | `5,69` | `0,64` | **`2,591`** | `0,788` | `1,276` | `2,964` | `5,37` / `5,50` | `978fe24613ebb9ce` |
| **V0.8 Final (`full`)** | **`6.096,1`** | **`156,77`** | **`5,69`** | **`0,64`** | **`2,590`** | **`0,789`** | **`1,276`** | **`2,965`** | **`5,37` / `5,52`** | `978fe24613ebb9ce` |

- **Boot frio vs quente V0.8 (`rom_breakdown_ms`):** frio **`6.096,1 ms`** (`kabuki_solve_ms` caiu de `10.968,3 ms` para **`3.658,2 ms`**, `-66,6%`; no PC `293,55 → 109,04 ms`); quente com `kabuki_fe050922.key` e `dino.eeprom` **`2.428,2 ms`** (`prg=773,5`, `gfx=924,6`, `snd_total=675,0 ms`).
- **Modo `paced,prof` (`600f` quente):** `avg_fps=57,88` global (`59,64` estável por janelas de 60f após boot `f=60`), `steady_p50=5,37 ms`, `steady_p95=5,56 ms`, `underruns=20` (restritos ao arranque inicial), `hash=54f8eaa8e86a4ace`.
- **Modos de regressão (`300f`):** `software` (`avg_fps=94,99`, `pic565_hash=99021ceefe2d2407`, `hash=65472027d4097e12`) e `legacy-sync` (`avg_fps=122,57`, `hash=65472027d4097e12`).
- **PC Linux V0.8 (`43.200f` + `check`):** `dino_pc_check --cpu check` (`15.962.011` e `15.422.587` blocos, `0` divergências) + soak `7.200f` attract (`1.067,49 sim_fps`) + 4 personagens `9.000f` (`768,43–800,66 sim_fps`, **`interp_instrs=0`** em todos).
- Veja relatório completo em [V0.8_REPORT.md](V0.8_REPORT.md).
