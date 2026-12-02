#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Validate local Cadillacs and Dinosaurs (dino) and QSound HLE ROM archives."""

from __future__ import annotations

import argparse
import hashlib
import pathlib
import sys
import zipfile
import zlib

# Expected 16 program, graphics, sound CPU, and sample chips for dino (World 930201)
# matching MAME 0.289 and cps2recomp/games/dino/game.cfg.
DINO_CHIPS = {
    "cde_23a.8f": (524288, 0x8F4E585E, "55ecba3652066cdafad140c4524b1fc81228e69b", "68000 program 0"),
    "cde_22a.7f": (524288, 0x9278AA12, "58cbbd53a98abe640ccb233f8dbd8ca6d63475e7", "68000 program 1"),
    "cde_21a.6f": (524288, 0x66D23DE2, "19b8a365f630411d524d055459020f4c8cf930f1", "68000 program 2"),
    "cd-1m.3a":   (524288, 0x8DA4F917, "4f7b2304b7d9b545d6707d7ec921d3e28200699d", "gfx bank 0 lane 0"),
    "cd-2m.4a":   (524288, 0x09C8FC2D, "d0c0a1258ec5dd484ab6ec1c5663425431f929ee", "gfx bank 0 lane 1"),
    "cd-3m.5a":   (524288, 0x6C40F603, "cdbd11dfcec08e87355d7e21e9fd39f7eacab016", "gfx bank 0 lane 2"),
    "cd-4m.6a":   (524288, 0x637FF38F, "859926b33b9955b3ed67471c61faa442d42b9696", "gfx bank 0 lane 3"),
    "cd-5m.7a":   (524288, 0x470BEFEE, "a42e38319e9b7424381352512f11bd8edf0bbb96", "gfx bank 1 lane 0"),
    "cd-6m.8a":   (524288, 0xE7599AC4, "0e788a38547a8701115d01190ddeaca64388db4d", "gfx bank 1 lane 1"),
    "cd-7m.9a":   (524288, 0x22BFB7A3, "c44959bd3d42b9fc8ecb482dfaf63fbd469d2c3e", "gfx bank 1 lane 2"),
    "cd-8m.10a":  (524288, 0x211B4B15, "374f6b185faa0f14f5c45b9b1d60d0772d93fb17", "gfx bank 1 lane 3"),
    "cd_q.5k":    (131072, 0x605FDB0B, "9da90ddc6513aaaf2260f0c69719c6b0e585ba8c", "Z80 Kabuki sound program"),
    "cd-q1.1k":   (524288, 0x60927775, "f8599bc84c38573ebbe8685822c58b6a38b50462", "QSound samples 0"),
    "cd-q2.2k":   (524288, 0x770F4C47, "fec8ef00a6669d4d5e37787ecc7b58ee46709326", "QSound samples 1"),
    "cd-q3.3k":   (524288, 0x2F273FFC, "f0de462f6c4d251911258e0ebd886152c14d1586", "QSound samples 2"),
    "cd-q4.4k":   (524288, 0x2C67821D, "6e2528d0b22508300a6a142a796dd3bf53a66946", "QSound samples 3"),
}

QSOUND_FIRMWARE = (
    "dl-1425.bin",
    24576,
    0xD6CF5EF5,
    "555f50fe5cdf127619da7d854c03f4a244a0c501",
)

KNOWN_UNUSED_PLDS = {"bprg1.11d", "buf1", "ioa1", "iob1.12d", "ioc1.ic1", "prg2", "rom1"}


def inspect_zip(path: pathlib.Path) -> dict[str, tuple[int, int, str]]:
    out: dict[str, tuple[int, int, str]] = {}
    with zipfile.ZipFile(path, "r") as zf:
        for info in zf.infolist():
            if info.is_dir():
                continue
            name = pathlib.PurePosixPath(info.filename).name
            data = zf.read(info.filename)
            crc = zlib.crc32(data) & 0xFFFFFFFF
            sha1 = hashlib.sha1(data).hexdigest()
            out[name] = (len(data), crc, sha1)
    return out


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("roms_dir", type=pathlib.Path, help="Directory containing dino.zip and qsound.zip")
    args = parser.parse_args()

    roms_dir: pathlib.Path = args.roms_dir
    dino_zip = roms_dir / "dino.zip"
    if not dino_zip.is_file():
        print(f"ERROR: missing {dino_zip}", file=sys.stderr)
        return 1

    qsound_zips = [p for p in (roms_dir / "qsound.zip", roms_dir / "qsound_hle.zip") if p.is_file()]
    if not qsound_zips:
        print(f"ERROR: missing qsound.zip or qsound_hle.zip in {roms_dir}", file=sys.stderr)
        return 1

    dino_entries = inspect_zip(dino_zip)
    errors = 0
    print(f"Validating {dino_zip} ({len(dino_entries)} files):")
    for name, (exp_size, exp_crc, exp_sha1, role) in DINO_CHIPS.items():
        actual = dino_entries.get(name)
        if actual is None:
            print(f"  [FAIL] {name:14s} MISSING ({role})")
            errors += 1
            continue
        size, crc, sha1 = actual
        if (size, crc, sha1) != (exp_size, exp_crc, exp_sha1):
            print(
                f"  [FAIL] {name:14s} MISMATCH got size={size} crc={crc:08x} sha1={sha1} "
                f"expected size={exp_size} crc={exp_crc:08x} sha1={exp_sha1}"
            )
            errors += 1
        else:
            print(f"  [ OK ] {name:14s} {size:7d} B  crc={crc:08x}  ({role})")

    plds = sorted(name for name in dino_entries if name not in DINO_CHIPS)
    if plds:
        print(f"  [INFO] Non-ROM/PLD entries in dino.zip ({len(plds)} files, unused by recompiler): {', '.join(plds)}")
        unknown = [p for p in plds if p not in KNOWN_UNUSED_PLDS]
        if unknown:
            print(f"  [WARN] Unexpected extra files in dino.zip: {', '.join(unknown)}")

    q_hashes: list[tuple[pathlib.Path, tuple[int, int, str]]] = []
    for qz in qsound_zips:
        entries = inspect_zip(qz)
        fw_name, exp_size, exp_crc, exp_sha1 = QSOUND_FIRMWARE
        actual = entries.get(fw_name)
        if actual is None:
            print(f"ERROR: {qz} does not contain {fw_name}", file=sys.stderr)
            errors += 1
            continue
        size, crc, sha1 = actual
        if (size, crc, sha1) != (exp_size, exp_crc, exp_sha1):
            print(
                f"  [FAIL] {qz}:{fw_name} MISMATCH got size={size} crc={crc:08x} sha1={sha1}",
                file=sys.stderr,
            )
            errors += 1
        else:
            print(f"  [ OK ] {qz.name}:{fw_name} {size:7d} B  crc={crc:08x}  (QSound DSP16 HLE firmware)")
            q_hashes.append((qz, actual))

    if len(q_hashes) > 1 and len({h for _, h in q_hashes}) == 1:
        print("  [ OK ] qsound.zip and qsound_hle.zip contain byte-identical dl-1425.bin")

    if errors:
        print(f"\nValidation FAILED with {errors} error(s).", file=sys.stderr)
        return 1

    print("\nValidation PASSED: all 16 dino chips + QSound dl-1425.bin verified (note: does not certify a full MAME PLD set).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
