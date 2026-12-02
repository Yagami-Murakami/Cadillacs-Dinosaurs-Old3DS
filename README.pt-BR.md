<div align="center">

<img src="docs/images/banner.png" alt="Banner HOME Menu Cadillacs & Dinosaurs Recomp V0.8 (Arte Original)" width="512">

# Cadillacs & Dinosaurs Recomp — Nintendo Old 3DS (V0.8)

**Um projeto pioneiro de recompilação estática otimizado especificamente para o hardware original do Nintendo Old 3DS.**

[![Versão](https://img.shields.io/badge/Vers%C3%A3o-V0.8%20Final%20Optimization-2ea44f?style=for-the-badge)](CHANGELOG.md)
[![Alvo](https://img.shields.io/badge/Hardware-Nintendo%20Old%203DS%20%28ARMv6K%29-0078d7?style=for-the-badge)](ARCHITECTURE.md)
[![FPS Físico](https://img.shields.io/badge/FPS%20Old%203DS-58.91%20%2F%2059.64%20Hz-brightgreen?style=for-the-badge)](PERFORMANCE.md)
[![Capacidade Sim](https://img.shields.io/badge/Simula%C3%A7%C3%A3o-83.13%20FPS%20%2812.03%20ms%29-38bdf8?style=for-the-badge)](PERFORMANCE.md)
[![Licença](https://img.shields.io/badge/Licen%C3%A7a-GPL--3.0--only-orange?style=for-the-badge)](LICENSE)

[English](README.md) | **Português (Brasil)**

*O banner acima é uma arte original de menu HOME gerada por `tools/make_assets.py` (não é uma captura de tela do jogo).*

</div>

<div align="center">
  <h3>Gameplay no Nintendo Old 3DS físico</h3>
  <img src="docs/images/Cadillacs-Dinosaurs-Old3DS-demo.gif" width="320" alt="Gameplay real de Cadillacs and Dinosaurs no Old 3DS">
  <p><strong>V0.8 | 58,91 FPS medidos | Zero frameskip registrado</strong></p>
</div>

---

## Visão Geral

O **Cadillacs & Dinosaurs Recomp (Old 3DS)** é um projeto independente de engenharia reversa, preservação tecnológica e **recompilação estática antecipada (AOT)** da placa arcade CPS-1.5 / QSound da Capcom (*Cadillacs and Dinosaurs — World 930201*), desenvolvido especificamente para o **Nintendo Old 3DS / 2DS original** (`ARM11 MPCore` dual-core @ `268 MHz`, sem overclock obrigatório e sem frameskip).

Em vez de depender de um interpretador em tempo real ou de JIT dinâmico (inviável em userland padrão do Horizon OS), as ferramentas traduzem antecipadamente as rotinas alcançáveis de **Motorola 68000 (`12 MHz`)** e **Zilog Z80 decodificado de Kabuki (`8 MHz`)** para C++ nativo compilado via `devkitARM` (`-march=armv6k -mtune=mpcore -mfloat-abi=hard`), combinando **renderização direta em VRAM pela GPU PICA200** e **áudio QSound HLE dedicado no Core 1**.

### Principais Características Técnicas
- **Execução AOT ARM11 (`0` fallback nas rotas validadas):** Recompilação estática de `98.296` instruções 68000 em `62` unidades C++ (`--guess`) + driver Z80 completo em `4 KiB` page tables e spin-loops colapsados (`Z_IDLE_SPIN`).
- **Aceleração Gráfica PICA200:** Atlas `GPU_RGBA5551` em VRAM (`1024×512` + `512×256`) codificados diretamente dos planos de bits CPS-1 via LUT para Morton 8×8, duplo `C3D_RenderTarget` + triple-buffer de VBOs lineares, cache seletivo de subpaletas (`99,6%` de acerto em hardware), slices mid-frame e `swizzle` de apenas `0,05 ms`.
- **Áudio QSound Core 1 + OpenDSP:** Anel SPSC lock-free isolado por linha de cache `alignas(32)` alimentando o núcleo secundário ARM11 (`24.038 Hz` estéreo usando `dl-1425.bin` fornecido localmente pelo usuário), filtro FIR de 95 taps com instruções `smlad` ARMv6K e fallback transparente para `ndspInit()`.
- **Fidelidade Arcade & Controles:** Tela superior `384×224` centralizada em proporção exata `1:1` nos `400×240` do 3DS (`8 px` nas laterais), opções de escala, modo de conferência Software vs PICA200, save persistente em EEPROM (`dino.eeprom`) e cache Kabuki (`kabuki_fe050922.key`).

---

## Evolução Real no Nintendo Old 3DS Físico

> Todas as medições abaixo foram extraídas de logs reais executados em **Nintendo Old 3DS físico stock** (sem overclock e sem frameskip). Veja o log bruto em [`benchmarks/port_v0.8_old3ds.log`](benchmarks/port_v0.8_old3ds.log) e a análise completa em [`PERFORMANCE.md`](PERFORMANCE.md).

![Evolução de FPS e Capacidade de Simulação](benchmarks/fps_evolution.png)

![Tempo por Quadro e Subsistemas](benchmarks/frame_time_breakdown.png)

### Capacidade de Simulação vs. FPS Efetivamente Apresentado

- **Capacidade de Simulação (`sim_fps`):** Taxa máxima que o Core 0 alcançaria sem trava de VSync/pacing (`83,13 FPS` / `12,03 ms` na V0.8 — deixando `4,74 ms` de folga dentro da janela de `16,77 ms` dos `59,64 Hz`).
- **FPS Médio Ativo (`avg_fps`):** Quadros efetivamente apresentados por segundo ativo de jogo (`58,91 FPS`, desconsiderando pausas no menu inferior ou suspensão no menu HOME).
- **FPS Total de Parede (`wall_fps`):** Quadros divididos pelo tempo total de relógio incluindo pausas (`57,75 FPS`).

### Linha do Tempo (`V0.4` → `V0.8 FINAL`)

| Versão | FPS Ativo | Capacidade Sim | `sim_ms` | M68K (ms) | Z80 (ms) | Vídeo | QSound C1 | Swizzle | Espera GPU | Cache | Interp (68K/Z80) | Destaques |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|---|
| **V0.4** | **19,74** | — | 42,84 | 17,682 *(1)* | 6,195 | 24,099 ms | 9,574 ms | 2,28 ms | — | — | 8.546 / 0 | Primeira versão funcional no console (render em software) |
| **V0.6** | **41,63** | 69,34 FPS | 14,42 | — | — | — | 6,516 ms | 2,65 ms *(2)* | 3,32 ms | 99,5% | 4.038.981 / 0 | Renderizador PICA200; bloqueio síncrono de VBlank limitava apresentação |
| **V0.7** | **58,10** | 73,87 FPS | — | 7,294 | 4,074 | — | 7,978 ms | **0,05 ms** | **0,01 ms** | **99,7%** | **0 / 0** | Pipeline assíncrono + cobertura `--guess`; regressão FIR no QSound |
| **V0.8 FINAL** | **58,91** *(57,75 total)* | **83,13 FPS** | **12,03** | **6,708** | **3,130** | **2,077 ms** | **6,168 ms** | **0,05 ms** | **0,01 ms** | **99,6%** | **0 / 0** | **+198,4% (`2,98×`) sobre V0.4**; 33.382/33.382/33.382 quadros, zero frameskip |

*(1) Na V0.4 o contador de M68K incluía ~5,14 ms do renderizador mid-frame (separado na V0.6). (2) Na V0.6 `swz_ms` cronometrava toda a construção de cena (separada em `swz_ms` vs `build_ms` na V0.7+).*

**Resumo da Sessão Real V0.8 no Console Físico (`33.382` quadros):**
- Quadros simulados / renderizados / apresentados: **`33.382` / `33.382` / `33.382`** (**zero frameskip**, encerramento normal)
- FPS ativo: **`58,91 FPS`** | FPS considerando pausas (`11,395 s`): **`57,75 FPS`** | Simulação: **`83,13 FPS`** (`12,03 ms`)
- Ciclos interpretados: **`0` M68K** / **`0` Z80**
- Carregamento das ROMs: **`9,305 s`** | Cache gráfico: **`99,6%`**
- Áudio e VSync observados na sessão: **`231` audio underruns**, **`1.400` VBlanks perdidos**, com **`90,6%`** dos quadros abaixo de `16,77 ms` (`steady_p50 = 14,67 ms`, `steady_p95 = 17,95 ms`).

---

## Como Reproduzir e Compilar Localmente

Este repositório **não distribui executáveis `.cia`/`.3dsx`/`.elf` nem arquivos C++ gerados das ROMs** (pois contêm instruções traduzidas derivadas do código proprietário). Cada usuário valida sua cópia autorizada e compila tudo localmente:

1. Instale `cmake`, `g++`, `python3`, `python3-pil`, `zlib1g-dev` e o [devkitPro `3ds-dev`](https://devkitpro.org/wiki/Getting_Started) (`DEVKITPRO` / `DEVKITARM`).
2. Coloque suas cópias legítimas `dino.zip` e `qsound.zip` *(ou `qsound_hle.zip`)* em `roms/` (hashes detalhados em [`roms/README.md`](roms/README.md)).
3. Execute validação, recompilação local e empacotamento para cartão SD:
   ```bash
   python3 tools/validate_roms.py roms
   ./scripts/reproduce_pc.sh --verify
   export DEVKITPRO=/opt/devkitpro
   ./scripts/reproduce_3ds.sh
   ./tools/prepare_sd.sh SD-PRONTO-V0.8
   ```

Instruções completas passo a passo estão em [`BUILD.md`](BUILD.md).

---

## Controles Padrão (`src/3ds/input_3ds.h`)

Todos os botões de ação são remapeáveis no menu inferior (salvos em `sdmc:/3ds/CadillacsDinosaurs-Old3DS/config.ini`):

| Ação | Botão Padrão (Old 3DS) | Observações |
|---|---|---|
| Movimento | **D-Pad** ou **Circle Pad** | Zona morta `±48` no Circle Pad |
| Ataque | **Y** / **B** | Remapeável |
| Salto | **A** / **X** | Remapeável |
| Especial (Ataque + Salto) | **L** | Atalho em 1 botão |
| Start | **START** | |
| Inserir Crédito | **SELECT** | Também acessível pelo menu |
| Menu de Pausa e Opções | **L + R** ou **Toque na Tela Inferior** | Remap, Escala (`1:1` / `Fit` / `Full`), Filtro, Render (`PICA200` / `Software`) |
| Saída Rápida | **SELECT + START + L + R** | Encerra gravando `dino.eeprom` |

---

## Solução de Problemas & Limitações Conhecidas

- **Ícone antigo em cache no Menu HOME após instalar `.cia`:** Como builds anteriores compartilhavam `UniqueId 0xD35C1`, remova o título antigo no **FBI → Titles** antes de instalar o novo `CadillacsDinosaurs-Old3DS.cia` e reinicie o console se necessário.
- **Sem áudio em builds sem OpenDSP:** Certifique-se de que `sdmc:/3ds/dspfirm.cdc` esteja presente no cartão SD.
- **Limitações atuais:** Apesar da evolução de `19,74` para `58,91 FPS`, ainda foram registrados `231` underruns de áudio e `1.400` VBlanks perdidos em `33.382` quadros no Old 3DS (`steady_p99 = 22,05 ms`), além de carga fria das ROMs em `9,305 s`. Nem todos os estágios tardios e chefes foram validados exaustivamente no console físico além das sessões registradas.

---

## Documentação e Licenças

- [`ARCHITECTURE.md`](ARCHITECTURE.md) — Arquitetura detalhada (M68K/Z80 AOT, Kabuki, PICA200, QSound Core 1, Frame Pacing)
- [`PERFORMANCE.md`](PERFORMANCE.md) — Benchmarks completos e metodologia
- [`BUILD.md`](BUILD.md) — Guia de build reproduzível
- [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) — Créditos, referências upstream e licenças reais (`GPL-3.0-only`, BSD-3-Clause, BSD-2-Clause, Public Domain, zlib)
- [`docs/AUDIT_REPORT.md`](docs/AUDIT_REPORT.md) — Relatório da auditoria pública de copyright e segurança

O código próprio e extensões deste repositório estão sob a licença **`GPL-3.0-only`** ([`LICENSE`](LICENSE)).

---

## Aviso Legal

Este é um projeto independente e não oficial de recompilação estática e preservação tecnológica.

Este projeto não é afiliado, endossado ou patrocinado pela Capcom, pela Nintendo ou pelos respectivos detentores de propriedade intelectual.

Nenhuma ROM original de jogo, firmware proprietário, ativo protegido por direitos autorais ou código recompilado proprietário não autorizado é distribuído aqui.

Os usuários devem fornecer seus próprios arquivos obtidos legalmente e gerar os artefatos necessários localmente.

Todas as marcas registradas e materiais protegidos por direitos autorais pertencem aos seus respectivos proprietários.
