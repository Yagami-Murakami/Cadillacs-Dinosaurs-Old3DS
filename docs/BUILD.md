# Guia de Build — Cadillacs & Dinosaurs Recomp

## Pré-requisitos (Debian 13 / Linux x86_64)

- Compilador C++20 (`g++` 14+ / `gcc`)
- `cmake` >= 3.21
- `python3`
- `zlib1g-dev`
- Opcional para janela interativa no PC: `libsdl2-dev`
- Para builds Old 3DS (V0.2+): ambiente `devkitPro` / `devkitARM` / `libctru` / `citro3d` (`DEVKITPRO` e `DEVKITARM` configurados; `$DEVKITPRO/cmake/3DS.cmake`).

## 1. Validar ROMs locais

Coloque seus arquivos autorizados `dino.zip` e `qsound.zip` (ou `qsound_hle.zip`) em `roms/` e execute:

```bash
python3 tools/validate_roms.py roms
```

## 2. Build Baseline PC (V0.1)

### Etapa 1 — Compilar o binário inicial e extrair imagens de programa (68000 + Z80 Kabuki)

```bash
cmake -S . -B build/pc -DCMAKE_BUILD_TYPE=Release
cmake --build build/pc -j"$(nproc)" --target dino_pc
./build/pc/dino_pc --rom roms --dump-program work/dino/program.bin
```

### Etapa 2 — Recompilar estaticamente 68000 e Z80 e compilar binários nativo + verificador

```bash
cp games/dino/entries.txt work/dino/entries.txt
cp games/dino/entries.txt.z80 work/dino/entries.txt.z80
python3 tools/recomp.py --program work/dino/program.bin --entries work/dino/entries.txt \
    --out work/dino/gen --limit 180000 --data work/dino/program.bin.data --guess work/dino/guess.txt
python3 tools/recompz80.py --program work/dino/program.bin.z80 --entries work/dino/entries.txt.z80 \
    --out work/dino/gen --opcodes work/dino/program.bin.z80ops
cmake -S . -B build/pc -DCMAKE_BUILD_TYPE=Release
cmake --build build/pc -j"$(nproc)" --target dino_pc dino_pc_check
```

## 3. Executar e Verificar no Linux

```bash
# Headless nativo (3.600 frames com gameplay automatizado)
./build/pc/dino_pc --rom roms --headless --cpu native --auto-play --frames 3600 --stats

# Verificação bloco a bloco contra o interpretador
./build/pc/dino_pc_check --rom roms --headless --cpu check --auto-play --frames 3600 --stats

# Janela interativa SDL2 (se libsdl2-dev estiver instalado)
./build/pc/dino_pc --rom roms
```

## 4. Build Old 3DS (ARMv6K / libctru — V0.2+ / V1.0)

Após concluir a Etapa 2 acima (geração de `work/dino/gen/`):

```bash
cmake -S 3ds -B build/3ds -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/3DS.cmake"
cmake --build build/3ds -j"$(nproc)"
```

Durante o build, `tools/make_assets.py` gera os ativos originais de homebrew (`assets/icon.png`, `assets/banner.png`, `assets/banner.wav`), `bannertool` empacota `build/3ds/CadillacsDinosaurs-Old3DS.bnr` e `makerom` gera o `.cia` usando `3ds/CadillacsDinosaurs-Old3DS.rsf` (`UniqueId 0xD35C1`, `SystemMode: 64MB`).

Saídas geradas (ignoradas pelo Git):
- `build/3ds/CadillacsDinosaurs-Old3DS.elf`
- `dist/CadillacsDinosaurs-Old3DS.3dsx`
- `dist/CadillacsDinosaurs-Old3DS.cia`

Para testar em perfil Old 3DS no Azahar com `roms/` montado em `sdmc:/3ds/CadillacsDinosaurs-Old3DS/roms`:

```bash
./tools/run_azahar_test.sh dist/CadillacsDinosaurs-Old3DS.3dsx 1200 120 work/azahar-v10
```

## 5. Preparação de Cartão SD Local para Hardware Físico (`SD-PRONTO-V0.8/`)

Para montar uma pasta local pronta para copiar para o cartão SD de um Old 3DS / 2DS (sem versionar ROMs ou binários no Git):

```bash
./tools/prepare_sd.sh SD-PRONTO-V0.8
```

Opções CMake úteis para diagnósticos no `3ds/CMakeLists.txt`:
- `-DCADILLAC_ENABLE_BLOCK_STATS=OFF` (padrão de produção: remove contadores por bloco; `m68k_calls`/`z80_calls` permanecem ativos no despacho) / `ON` (coleta contagem exata de blocos/instruções por bloco)
- `-DCADILLAC_M68K_OPT=-O2` (`-Os`, `-O2`, `-O3`) e `-DCADILLAC_3DS_LTO=ON`
- No cartão SD (`sdmc:/3ds/CadillacsDinosaurs-Old3DS/`), crie opcionalmente `bench-frames.txt` e `diag-mode.txt` (`full`, `prof`, `paced`, `legacy-sync`, `no-render`, `no-present`, `no-audio-out`, `software`) para diagnósticos sem recompilar.

O script valida `roms/dino.zip` e `roms/qsound.zip` e cria `SD-PRONTO-V0.8/` com:
- `3ds/CadillacsDinosaurs-Old3DS/CadillacsDinosaurs-Old3DS.3dsx`
- `3ds/CadillacsDinosaurs-Old3DS/roms/dino.zip` e `qsound.zip`
- `cias/CadillacsDinosaurs-Old3DS.cia`
- `LEIA-ME_HARDWARE.txt` (instruções de instalação, controles remapeáveis e checklist de teste em console real)
