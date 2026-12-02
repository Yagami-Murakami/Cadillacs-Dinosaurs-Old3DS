# User-Provided ROMs (`roms/`)

This directory is intentionally empty except for this README. **No original game ROMs, BIOS files, firmware (`dl-1425.bin`), or extracted assets are distributed in this repository.**

To build and run the project locally, place your own legally obtained copies of the following archives in `roms/`:

1. **`dino.zip`** — *Cadillacs and Dinosaurs (World 930201)* (`CPS-1.5` / QSound)
2. **`qsound.zip`** *(or `qsound_hle.zip`)* — containing QSound DSP16 firmware `dl-1425.bin`

Then verify checksums locally before building:

```bash
python3 tools/validate_roms.py roms
```

---

## Expected Chip Checksums

### `dino.zip` (16 required chips)

| File | Role | Size (bytes) | CRC32 | SHA-1 |
|---|---|---:|---|---|
| `cde_23a.8f` | 68000 program 0 | 524,288 | `8f4e585e` | `55ecba3652066cdafad140c4524b1fc81228e69b` |
| `cde_22a.7f` | 68000 program 1 | 524,288 | `9278aa12` | `58cbbd53a98abe640ccb233f8dbd8ca6d63475e7` |
| `cde_21a.6f` | 68000 program 2 | 524,288 | `66d23de2` | `19b8a365f630411d524d055459020f4c8cf930f1` |
| `cd-1m.3a` | GFX bank 0 lane 0 | 524,288 | `8da4f917` | `4f7b2304b7d9b545d6707d7ec921d3e28200699d` |
| `cd-2m.4a` | GFX bank 0 lane 1 | 524,288 | `09c8fc2d` | `d0c0a1258ec5dd484ab6ec1c5663425431f929ee` |
| `cd-3m.5a` | GFX bank 0 lane 2 | 524,288 | `6c40f603` | `cdbd11dfcec08e87355d7e21e9fd39f7eacab016` |
| `cd-4m.6a` | GFX bank 0 lane 3 | 524,288 | `637ff38f` | `859926b33b9955b3ed67471c61faa442d42b9696` |
| `cd-5m.7a` | GFX bank 1 lane 0 | 524,288 | `470befee` | `a42e38319e9b7424381352512f11bd8edf0bbb96` |
| `cd-6m.8a` | GFX bank 1 lane 1 | 524,288 | `e7599ac4` | `0e788a38547a8701115d01190ddeaca64388db4d` |
| `cd-7m.9a` | GFX bank 1 lane 2 | 524,288 | `22bfb7a3` | `c44959bd3d42b9fc8ecb482dfaf63fbd469d2c3e` |
| `cd-8m.10a` | GFX bank 1 lane 3 | 524,288 | `211b4b15` | `374f6b185faa0f14f5c45b9b1d60d0772d93fb17` |
| `cd_q.5k` | Z80 Kabuki sound program | 131,072 | `605fdb0b` | `9da90ddc6513aaaf2260f0c69719c6b0e585ba8c` |
| `cd-q1.1k` | QSound samples 0 | 524,288 | `60927775` | `f8599bc84c38573ebbe8685822c58b6a38b50462` |
| `cd-q2.2k` | QSound samples 1 | 524,288 | `770f4c47` | `fec8ef00a6669d4d5e37787ecc7b58ee46709326` |
| `cd-q3.3k` | QSound samples 2 | 524,288 | `2f273ffc` | `f0de462f6c4d251911258e0ebd886152c14d1586` |
| `cd-q4.4k` | QSound samples 3 | 524,288 | `2c67821d` | `6e2528d0b22508300a6a142a796dd3bf53a66946` |

### `qsound.zip` / `qsound_hle.zip` (1 required firmware file)

| File | Role | Size (bytes) | CRC32 | SHA-1 |
|---|---|---:|---|---|
| `dl-1425.bin` | QSound DSP16 HLE table/firmware | 24,576 | `d6cf5ef5` | `555f50fe5cdf127619da7d854c03f4a244a0c501` |

> **Note on PLDs:** Some arcade archives include 7 PLD files (`bprg1.11d`, `buf1`, `ioa1`, `iob1.12d`, `ioc1.ic1`, `prg2`, `rom1`). They are **not** read or required by the static recompiler; CPS-B-21 and graphics mapping rules are modeled directly in the machine/video runtime.
