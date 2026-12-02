#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Stage local SD-PRONTO-V0.8/ directory for physical Old 3DS / 2DS testing.
# SD-PRONTO*/ is gitignored; NEVER commit or redistribute ROMs, firmware, or built binaries.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${1:-$ROOT/SD-PRONTO-V0.8}"
APP_DIR="$OUT/3ds/CadillacsDinosaurs-Old3DS"
CIA_DIR="$OUT/cias"

if [[ ! -f "$ROOT/dist/CadillacsDinosaurs-Old3DS.3dsx" ]] || [[ ! -f "$ROOT/dist/CadillacsDinosaurs-Old3DS.cia" ]]; then
    echo "ERROR: Build dist/CadillacsDinosaurs-Old3DS.3dsx and .cia first (cmake --build build/3ds)." >&2
    exit 1
fi

if [[ ! -f "$ROOT/roms/dino.zip" ]] || [[ ! -f "$ROOT/roms/qsound.zip" ]]; then
    echo "ERROR: Local authorized roms/dino.zip and roms/qsound.zip are required." >&2
    exit 1
fi

python3 "$ROOT/tools/validate_roms.py" "$ROOT/roms"

rm -rf "$OUT"
mkdir -p "$APP_DIR/roms" "$CIA_DIR"

cp "$ROOT/dist/CadillacsDinosaurs-Old3DS.3dsx" "$APP_DIR/CadillacsDinosaurs-Old3DS.3dsx"
cp "$ROOT/dist/CadillacsDinosaurs-Old3DS.cia" "$CIA_DIR/CadillacsDinosaurs-Old3DS.cia"
cp "$ROOT/roms/dino.zip" "$APP_DIR/roms/dino.zip"
cp "$ROOT/roms/qsound.zip" "$APP_DIR/roms/qsound.zip"

cat > "$OUT/LEIA-ME_HARDWARE.txt" <<'EOF'
Cadillacs & Dinos V0.8 — Old 3DS Final Optimization Edition (Static Recomp)
===========================================================================

1. Instalacao no Cartao SD do Nintendo Old 3DS / 2DS:
   - Copie o conteudo desta pasta SD-PRONTO-V0.8/ para a raiz do cartao SD (sdmc:/),
     preservando seu dino.eeprom e kabuki_fe050922.key caso ja existam no cartao.
   - Para abrir pelo Homebrew Launcher: execute sdmc:/3ds/CadillacsDinosaurs-Old3DS/CadillacsDinosaurs-Old3DS.3dsx
   - Para instalar no Menu HOME (.cia via FBI): desinstale a versao anterior do titulo
     (UniqueId 0xD35C1) no FBI caso ja estivesse instalada (limpa o cache de icone/banner do HOME)
     e entao instale sdmc:/cias/CadillacsDinosaurs-Old3DS.cia
     (as ROMs dino.zip e qsound.zip permanecem em sdmc:/3ds/CadillacsDinosaurs-Old3DS/roms/).

2. Novidades V0.8 Final Optimization Edition:
   - QSound Core 1 (sound/qsound.h/.cpp + audio_3ds.cpp/.h): eliminacao do array firHist na pilha
     (reduzindo stack de 1836 B -> 116 B e removendo 4 memcpys/amostra), alinhamento 4B em Fir::taps
     e delayLine para SMLAD, inlining completo dos helpers no loop Normal1 (0 chamadas bl no hot loop),
     buffers NDSP de 256 samples e priming de 8 buffers de silencio sob demanda.
   - Z80 extremo (sound/z80.h + runtime/recomp_z80.cpp + machine/machine.cpp): tabelas de paginas
     readPages[16]/writePages[16] de 4 KiB, inlining de Rd/Wr/Read16/Write16/Push/Pop/Alu/Add16/
     Inc/Dec/Pair/SetPair/Condition/ExchangeAF/Exx, remocao de guarda static em GetTables(),
     remocao de SyncZ80FastMem por scanline e salto seguro de m_sampleAt com batching exato em Write(0xD002).
   - M68K extremo (machine/m68k.h + runtime/native.h + runtime/recomp.cpp): Add/Sub/Logic em
     aritmetica pura de 32 bits (sem uint64_t), Shift sem laco para LSL/LSR/ASR/ROL/ROR, inlining
     forcado de Condition/Logic/Add/Sub/R8/R16/R32/P8/P16/P32 com hints __builtin_expect e
     remocao de guarda static em GetTables().
   - Carregamento de ROMs e Frame Pacing (machine/kabuki.cpp + machine/romset.cpp + src/3ds/main_3ds.cpp):
     busca Kabuki acelerada com bitset 8 KiB validDT e buffers planos (-66,6% em kabuki_solve_ms no boot frio),
     telemetria rom_breakdown_ms e margem de wakeup de 300 us em svcSleepThread para cadencia 59,64 Hz.

3. Controles padrao (remapeaveis no menu):
   - Movimento: D-Pad ou Circle Pad
   - Ataque: Y / B
   - Salto: A / X
   - Especial (Ataque + Salto): L
   - Start: START | Credito: SELECT
   - Menu de Pausa e Configuracao: Toque na tela inferior ou L + R
   - Saida rapida de emergencia: SELECT + START + L + R

4. Diagnostico opcional sem recompilar (arquivos em sdmc:/3ds/CadillacsDinosaurs-Old3DS/):
   - bench-frames.txt: quantidade de quadros (ex.: 1800) para encerrar automaticamente com port.log.
   - diag-mode.txt: full, prof, paced, legacy-sync, no-render, no-present, no-audio-out, software.
     (Use "paced,prof" junto com bench-frames.txt=1800 para medir FPS real travado a 59,64 Hz e underruns!)
   - Sem bench-frames.txt e diag-mode.txt o jogo roda travado a 59,64 Hz com custo minimo de telemetria.
   - Logs gerados em sdmc:/3ds/CadillacsDinosaurs-Old3DS/port.log
   - EEPROM salva em sdmc:/3ds/CadillacsDinosaurs-Old3DS/dino.eeprom

5. Checklist de validacao em hardware fisico Old 3DS:
   [ ] Boot frio (1o boot gera kabuki_fe050922.key em ~6-8s) e boot quente (~2,4-4s)
   [ ] Gameplay normal SEM bench-frames.txt (ou teste paced,prof): confirmar 59,64 FPS sustentados, 0 underruns, vb_miss minimo e p95/p99 < 16,77 ms
   [ ] Teste A/B opcional com bench-frames.txt=1800 e diag-mode.txt=full: anotar m68k, z80, qsound_core1, swz_ms, build_ms, gpuw_ms e hit_rate
   [ ] Fases pesadas (estagios 2-8), chefes e cenas com muitos inimigos simultaneos + 4 personagens
   [ ] Verificar se sdmc:/3ds/CadillacsDinosaurs-Old3DS/new_entries.txt foi gerado (esperado: ausente / 0 interp)
   [ ] Suspender/retomar pelo botao HOME e fechar tampa (sleep/wake) mantendo audio sincronizado
   [ ] Anexar sdmc:/3ds/CadillacsDinosaurs-Old3DS/port.log apos o teste real
EOF

echo "Staged local SD-PRONTO-V0.8 at $OUT:"
find "$OUT" -maxdepth 4 -ls
