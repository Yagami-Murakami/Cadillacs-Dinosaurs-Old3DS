# Status do Projeto — Cadillacs & Dinosaurs Recomp (Old 3DS)

**Última atualização:** 2026-12-01  
**Base escolhida:** `cps2recomp` (`c3cecd95`) + QSound HLE com firmware local `dl-1425.bin` (MAME BSD-3-Clause `qsoundhle.cpp`) — ver [ADR-001](ADR-001.md).

## Progresso por Marco

| Versão | Escopo | Estado | Evidência principal |
|---|---|---|---|
| **V0.1** | Validação de ROMs, Kabuki, QSound HLE (`dl-1425.bin`), recompilação estática 68000+Z80 e baseline PC | **Concluído e validado** | `native` == `blocks` == `check` em 3.600 frames (attract + autoplay), **0 instruções interpretadas** (68000 e Z80), 15.422.030 + 15.899.743 blocos validados sem divergência |
| **V0.2** | Runtime mínimo Old 3DS (ARMv6K/ARM11, `.3dsx`, logs, sem SDL/JIT) | **Concluído e validado no Azahar (pendente hardware físico)** | `.3dsx` (4,7 MB) executando 480f no Azahar Old 3DS (`m68k_int=0`, `z80_int=0`), `pic_stream=c43f4874b4982587` idêntico ao PC, EEPROM + cache Kabuki (`3,37 s` warm boot) |
| **V0.3** | Vídeo CPS-1.5 (384×224 em 400×240 1:1) e controles remapeáveis | **Concluído e validado no PC e Azahar (pendente hardware físico)** | Renderizador CPS-1.5 whole-frame + corte mid-frame (`100%` bit-exato no PC em 480f e 3600f), apresentação **Citro2D/PICA200 RGB565** (`0,97 ms`), controles D-Pad/Circle Pad remapeáveis + menu tela inferior (`config.ini`), `video` caiu `46,35 -> 5,13 ms` (`38,24 FPS` no Azahar ainda com QSound no Core 0) |
| **V0.4** | Áudio QSound via NDSP/OpenDSP + profiling e otimização ARM11 | **Concluído no PC e Azahar (pendente hardware físico)** | QSound HLE (`24038 Hz` estéreo, `dl-1425.bin`) em Core 1 via **OpenDSP/NDSP** (`qsound_core0=0,000 ms`, `qsound_core1=4,38 ms`), **0 instruções interpretadas** em 14.400f PC + 1.200f Azahar, `-O2 + LTO` atingindo `70,43 FPS` (`sim_ms=13,17`, `present_ms=0,97`, `steady_p95=14,95 ms` < `16,77 ms`) |
| **V0.5** | Estabilização (4 personagens, estágios/chefes, continues, EEPROM, sleep/HOME, 0 interp) | **Concluído no PC e Azahar (aguardando validação em hardware físico)** | Emissão nativa de `DIVU`/`DIVS` em `tools/m68k.py` + `machine/m68k.h`; `2.368` entries (`51.399` instrs); **0 instruções interpretadas** em 43.200 frames PC (`attract` 7.200f + Jack/Mustapha/Hannah/Mess 9.000f cada) + `check` 3.600f; hook APT sleep/suspend/restore com flush EEPROM |
| **V1.0** | Empacotamento standalone (`.3dsx` + `.cia` + `SD-PRONTO` local) | **Concluído localmente (validação hardware físico pendente)** | `tools/make_assets.py` (ícone/banner/som originais), `3ds/CadillacsDinosaurs-Old3DS.rsf` (`0xD35C1`, 64MB, Core 0/1), `dist/CadillacsDinosaurs-Old3DS.3dsx` (`7,7M`) e `.cia` (`3,9M`), `SD-PRONTO/` preparado via `tools/prepare_sd.sh` |
| **V0.6** | **Performance Edition** (PICA200 HW + 68K/Z80/QSound/ROM + Diag) | **Medido no console físico (`41,63 FPS`, `sim_fps=69,34`)** | `avg_fps=41,63` em `54.168f` reais (gargalo de espera VBlank pré-submissão + `4.038.981` interp em estágios 2+); preservada em `v0.6-perf` |
| **V0.7** | **Extreme Performance Edition** (`--guess` + Async Triple PICA200 + Scene Build + Z80/QSound) | **Medido no console físico (`58,10 FPS`, `0` interp)** | `avg_fps=58,10` em hardware físico (`M68K=7,294 ms`, `Z80=4,074 ms`, `QSound=7,978 ms`, `underruns=194`, `vb_miss=1.780`, `ROM=17,79 s`, `hit=99,7%`, `0` interp); preservada em `v0.7-extreme` |
| **V0.8** | **Final Optimization Edition** (QSound FIR/Stack + Z80 Pages/Inline + M68K 32-bit/Inline + Kabuki/Pacing) | **Validado no PC e Azahar (aguardando medição no console físico)** | `QSound` sem `firHist` em pilha (`1836 B -> 116 B`, 0 `bl`), Z80 `readPages[16]`+inline (`-14,8%` Azahar), M68K 32-bit+inline (`R*`/`P*`/`Add`/`Sub`/`Condition`), Kabuki `validDT` (`10,97 s -> 3,66 s`), `avg_fps=156,77` Azahar (`sim_ms=5,69`), `0` interp em 43.200f PC, `SD-PRONTO-V0.8/` |

## Matriz de Testes (V0.8 Final Optimization Edition)

| Teste | Comando | Resultado | Evidência |
|---|---|---|---|
| Paridade PC V0.8 (`3.600f` `--cpu check` attract + autoplay) | `./build/pc/dino_pc_check --cpu check --frames 3600 [--auto-play] --headless --stats` | PASS (`15.962.011` e `15.422.587` blocos sem divergência, `interp_instrs=0`) | Attract `audio=771fd5fd799fc1d5`; Autoplay `audio=16581e6ddb70f46d`, `pic_stream=218922818d0df117` |
| Soak estendido PC V0.8 (`43.200f`: `7.200f` attract + 4×`9.000f`) | `./build/pc/dino_pc --cpu native --frames 7200\|9000 [--input work/dino/soak_*.txt] --headless --stats` | PASS (**`interp_instrs=0`** 68K e Z80 nas 5 rotas) | `attract` `1067,49`, `jack` `775,23`, `mustapha` `768,43`, `hannah` `800,66`, `mess` `795,18 sim_fps` |
| Build Produção V0.8 (`.3dsx` + `.cia`, `-O2 + LTO`, `BLOCK_STATS=OFF`) | `cmake -S 3ds -B build/3ds && cmake --build build/3ds -j$(nproc)` | PASS (`text=15.467.792 B`, `.3dsx` `15.617.236 B`, `.cia` `7.733.696 B`) | `StepBlock` stack `116 B` (0 `bl`); símbolos inline OK; SMDH **`Cadillacs & Dinos V0.8`** + banner `CBMD` + ícone customizado verificados dentro de `.3dsx` e `.cia` (`RemasterVersion: 1`) |
| Azahar Old 3DS V0.8 `full` (`1.200f` frio + smoke pós-ícone `120f`) | `DIAG_MODE=full ./tools/run_azahar_test.sh dist/CadillacsDinosaurs-Old3DS.3dsx 1200` | PASS (`avg_fps=156,77`, `steady_p50=5,37`, `steady_p95=5,52 ms`, `hash=978fe24613ebb9ce`) | `ROMs=6.096,1 ms` (`kabuki=3.658,2 ms`), `m68k=2,590 ms`, `z80=0,789 ms`, `qsound_c1=2,965 ms`, `hit=99,9%`, `m68k_int=0`, `z80_int=0` (smoke pós-rebuild `120f`: `exit=0`, `m68k_int=0`, `z80_int=0`) |
| Azahar Old 3DS V0.8 `paced,prof` (`600f` quente) | `boot quente` + `diag-mode=paced,prof` + `bench-frames=600` | PASS (`ROMs=2.428,2 ms`, `Loaded dino.eeprom`, `59,64 FPS` pós-boot) | `avg_fps=57,88` total (`59,64` estável após f=60), `steady_p95=5,56 ms`, `underruns=20` (boot), `hash=54f8eaa8e86a4ace` |
| Azahar Old 3DS regressão (`software` e `legacy-sync`, `300f`) | `DIAG_MODE=software\|legacy-sync ./tools/run_azahar_test.sh ... 300` | PASS (`hash=65472027d4097e12` em ambos) | `software`: `avg_fps=94,99`, `pic565_hash=99021ceefe2d2407`; `legacy-sync`: `avg_fps=122,57` |
| Pacote `SD-PRONTO-V0.8/` | `./tools/prepare_sd.sh SD-PRONTO-V0.8` | PASS (ROMs validadas, `.3dsx`, `.cia`, `LEIA-ME_HARDWARE.txt`) | Medição final em hardware físico Old 3DS pendente |

## Matriz de Testes (V0.7 Extreme Performance Edition)

| Teste | Comando | Resultado | Evidência |
|---|---|---|---|
| Paridade PC V0.7 (`3.600f` `--cpu check` attract + autoplay) | `./build/pc/dino_pc_check --cpu check --frames 3600 [--auto-play] --headless --stats` | PASS (`15.962.011` e `15.422.587` blocos sem divergência, `interp_instrs=0`) | Attract `audio=771fd5fd799fc1d5`; Autoplay `audio=16581e6ddb70f46d`, `pic_stream=218922818d0df117` |
| Soak 4 personagens PC V0.7 (`3.600f` cada) | `./build/pc/dino_pc --cpu native --input work/dino/soak_*.txt --frames 3600 --headless --stats` | PASS (`interp_instrs=0` 68K e Z80 nas 4 rotas) | `jack` `744,34`, `mustapha` `771,63`, `hannah` `770,98`, `mess` `764,78 sim_fps` |
| Build Produção V0.7 (`.3dsx` + `.cia`, `-O2 + LTO`, `BLOCK_STATS=OFF`) | `cmake -S 3ds -B build/3ds ... -DCADILLAC_ENABLE_BLOCK_STATS=OFF -DCADILLAC_M68K_OPT=-O2 && cmake --build build/3ds` | PASS (`text=12.040.740 B`, `.3dsx` `12.189.516 B`, `.cia` `6.191.552 B`) | `100` `smlad` confirmadas em `qsound.o` via `objdump` |
| Azahar Old 3DS V0.7 `full` (`1.200f`) | `DIAG_MODE=full ./tools/run_azahar_test.sh dist/CadillacsDinosaurs-Old3DS.3dsx 1200` | PASS (`avg_fps=150,74`, `steady_p95=5,75 ms`, `hash=978fe24613ebb9ce`) | `m68k=2,678 ms`, `z80=0,941 ms`, `build_ms=1,25 ms`, `qsound_c1=2,964 ms`, `m68k_calls=2.455.381`, `z80_calls=365.396`, `m68k_int=0` |
| Azahar Old 3DS regressão (`software` e `legacy-sync`, `300f`) | `DIAG_MODE=software\|legacy-sync ./tools/run_azahar_test.sh ... 300` | PASS (`hash=65472027d4097e12` em ambos) | `software`: `avg_fps=92,56`, `pic565_hash=99021ceefe2d2407`; `legacy-sync`: `avg_fps=118,08` |
| Pacote `SD-PRONTO-V0.7/` | `./tools/prepare_sd.sh SD-PRONTO-V0.7` | PASS (ROMs validadas, `.3dsx`, `.cia`, `LEIA-ME_HARDWARE.txt`) | Medição final em hardware físico Old 3DS pendente |

## Matriz de Testes (V0.6 Performance Edition)

| Teste | Comando | Resultado | Evidência |
|---|---|---|---|
| Paridade PC pós-V0.6 (`3.600f` `--cpu check` + `native`) | `./build/pc/dino_pc_check --rom roms --frames 3600 --auto-play --headless --cpu check --stats` | PASS (`15.422.047` blocos sem divergência, `interp_instrs=0`) | `final_pic=07bb6a9d1a7a45e0`, `pic_stream=218922818d0df117`, `audio=16581e6ddb70f46d` |
| Build Produção V0.6 (`.3dsx` + `.cia`, `BLOCK_STATS=OFF`) | `cmake -S 3ds -B build/3ds ... -DCADILLAC_ENABLE_BLOCK_STATS=OFF && cmake --build build/3ds` | PASS (`text=7.185.508 B`, `.3dsx` `7,0M`, `.cia` `3,7M`) | `-O2 -marm + LTO` (`-mthumb` inviável em hard-float ARMv6K) |
| Azahar Old 3DS V0.6 `full` (`1.200f` frio + `300f` quente) | `DIAG_MODE=full ./tools/run_azahar_test.sh dist/CadillacsDinosaurs-Old3DS.3dsx 1200` | PASS (`avg_fps=147,80`, `steady_p95=5,91 ms`, `hash=978fe24613ebb9ce`) | `m68k=2,548 ms`, `z80=0,932 ms`, `video=1,553 ms`, `qsound_c1=2,989 ms`, carga quente `2.428,2 ms` |
| Matriz Diagnóstica (`no-render`, `no-present`, `no-audio-out`, `software`) | `DIAG_MODE=<modo> ./tools/run_azahar_test.sh ... 1200` | PASS (todos os 5 modos `hash=978fe24613ebb9ce`) | `software`: `avg_fps=87,60`, `video=5,435 ms`, `pic565_hash=f7861f3a41241bb1` |
| Pacote `SD-PRONTO-V0.6/` | `./tools/prepare_sd.sh SD-PRONTO-V0.6` | PASS (`dino.zip`, `qsound.zip`, `.3dsx`, `.cia`, `LEIA-ME_HARDWARE.txt`) | Medição final em hardware físico Old 3DS pendente |

## Matriz de Testes (V0.1)

| Teste | Comando | Resultado | Cobertura Nativa |
|---|---|---|---|
| Validação ROMs & Firmware | `python3 tools/validate_roms.py roms` | PASS (16 chips `dino` + `dl-1425.bin` CRC `d6cf5ef5`) | N/A |
| Dump + Decriptação Kabuki | `./build/pc/dino_pc --rom roms --dump-program work/dino/program.bin` | PASS (68000 `1.572.864 B`, Z80 `32.768 B` + `z80ops`) | N/A |
| Autoplay 3600f (`native` vs `blocks`) | `./build/pc/dino_pc --rom roms --headless --cpu native\|blocks --auto-play --frames 3600 --stats` | PASS (hashes idênticos `final_pic=07bb6a9d1a7a45e0`, `audio=16581e6ddb70f46d`) | 68000: `49.539.122` nativas / `0` interp; Z80: `65.920.460` nativas / `0` interp |
| Verificação Bloco-a-Bloco Autoplay 3600f | `./build/pc/dino_pc_check --rom roms --headless --cpu check --auto-play --frames 3600 --stats` | PASS (`15.422.030` blocos checados, 0 divergências, 0 novos misses) | 100% nativo |
| Verificação Bloco-a-Bloco Attract 3600f | `./build/pc/dino_pc_check --rom roms --headless --cpu check --frames 3600 --stats` | PASS (`15.899.743` blocos checados, 0 divergências, 0 novos misses) | 68000: `47.065.884` / `0` interp; Z80: `72.590.275` / `0` interp |
| Auditoria de Vídeo/Áudio V0.1 | PPM `384x224` + WAV `24038 Hz` estéreo | PASS (`unique_colors=129`, `rms_l=2523.3`, `rms_r=2057.6`, `peak=23058`) | N/A |

## Matriz de Testes (V0.2 — Old 3DS / Azahar)

| Teste | Comando | Resultado | Evidência |
|---|---|---|---|
| Build ARMv6K (`.3dsx`) | `cmake --build build/3ds -j$(nproc)` | PASS (`CadillacsDinosaurs-Old3DS.elf`: `dec=4994740`, `.3dsx` `4,7 MB`) | `-march=armv6k -mtune=mpcore -mfloat-abi=hard -mfpu=vfp -O2` |
| Boot frio + 480f Azahar (`is_new_3ds=false`) | `./tools/run_azahar_test.sh dist/CadillacsDinosaurs-Old3DS.3dsx 480 120 work/azahar-v02-prof` | PASS (`exit=0`, `pic_stream=c43f4874b4982587` == PC, EEPROM salva) | 68000: `6.818.282` / `0` interp; Z80: `9.579.365` / `0` interp; heap livre `89,3 MB`, linear `5,2 MB` |
| Boot quente 60f (cache Kabuki + EEPROM) | Azahar reutilizando `kabuki_fe050922.key` e `dino.eeprom` | PASS (`ROMs loaded in 3366.5 ms`, vs `14364.1 ms` frio) | `Loaded dino.eeprom`, `m68k_int=0`, `z80_int=0` |
| Validação em hardware físico Old 3DS | — | Pendente (aguardando execução em console real) | — |

## Matriz de Testes (V0.3 / V0.4)

| Teste | Comando | Resultado | Evidência |
|---|---|---|---|
| Varredura estendida 7200f attract + 7200f gameplay (PC) | `./build/pc/dino_pc --rom roms --headless --cpu native --frames 7200 [--auto-play] --dump-misses` | PASS (**0 interpretadas** em 14.400 frames) | `2.185` entry points 68000 (`50.065` instrs); 68000 `95,2M`+`99,6M` / `0` interp; Z80 `145,3M`+`131,3M` / `0` interp |
| Áudio QSound otimizado + Bresenham (PC 3600f) | `./build/pc/dino_pc --rom roms --headless --cpu native --auto-play --frames 3600 --stats` | PASS (`audio=16581e6ddb70f46d`, `pic_stream=218922818d0df117`) | Bit-exato vs V0.1; `sim_fps=722,38` |
| Azahar Old 3DS V0.4 (`-O2 + LTO`, 1200f) | `./tools/run_azahar_test.sh dist/CadillacsDinosaurs-Old3DS.3dsx 1200 120 work/azahar-v04-final-o2-lto` | PASS (`exit=0`, `avg_fps=70,43`, `m68k_int=0`, `z80_int=0`) | `OpenDSP`, `sim_ms=13,17`, `present_ms=0,97`, `steady_p95=14,95 ms`, `ev_drop=0`, `dsp_drop=0` |

## Matriz de Testes (V0.5 / V1.0)

| Teste | Comando | Resultado | Evidência |
|---|---|---|---|
| Emissão nativa `DIVU`/`DIVS` + Checker 3.600f | `./build/pc/dino_pc_check --rom roms --headless --cpu check --auto-play --frames 3600 --stats` | PASS (`15.422.047` blocos checados, `interp_instrs=0`) | `final_pic=07bb6a9d1a7a45e0`, `pic_stream=218922818d0df117`, `audio=16581e6ddb70f46d` |
| Soak multi-personagem PC (43.200 frames totais) | `./build/pc/dino_pc` em `attract` (7.200f) + `soak_jack`/`mustapha`/`hannah`/`mess` (9.000f cada + `--eeprom`) | PASS (**`interp_instrs=0`** 68000 e Z80 em todos os 5 cenários, `0` novos entry points) | `68000` `95,2M`+`129,7M`+`128,2M`+`130,7M`+`131,0M` nativas; `Z80` `145,3M`+`163,8M`×4 nativas |
| Build V1.0 `.3dsx` + `.cia` | `cmake -S 3ds -B build/3ds -DCMAKE_BUILD_TYPE=Release && cmake --build build/3ds -j$(nproc)` | PASS (`CadillacsDinosaurs-Old3DS.3dsx` `7,7M`, `.cia` `3,9M`) | `ELF`: `text=7.874.100`, `data=10.256`, `bss=178.380`, `dec=8.062.736`; `bannertool` + `makerom` OK |
| Azahar Old 3DS V1.0 boot frio 1.200f | `./tools/run_azahar_test.sh dist/CadillacsDinosaurs-Old3DS.3dsx 1200 120 work/azahar-v10` | PASS (`exit=0`, `avg_fps=70,43`, `m68k_int=0`, `z80_int=0`) | `sim_ms=13,17`, `present_ms=0,97`, `steady_p95=14,95 ms`, `OpenDSP`, `ev_drop=0`, `dsp_drop=0`, `dino.eeprom` salva |
| Azahar Old 3DS V1.0 boot quente 300f | Reexecução em `work/azahar-v10` com `kabuki_fe050922.key` e `dino.eeprom` | PASS (`ROMs loaded in 3333.1 ms`, `Loaded dino.eeprom`) | `avg_fps=76,35`, `sim_ms=12,08`, `final_pic565=99021ceefe2d2407`, `m68k_int=0`, `z80_int=0` |
| Staging SD hardware físico (`SD-PRONTO/`) | `./tools/prepare_sd.sh SD-PRONTO` | PASS (validação de ROMs + layout `/3ds/...` + `/cias/...` + `LEIA-ME_HARDWARE.txt`) | Validação em hardware real Old 3DS/2DS aguardando execução pelo usuário |
