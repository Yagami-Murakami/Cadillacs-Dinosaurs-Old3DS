#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Audit the public repository workspace for copyright, secrets, binary leaks, and license headers."""

from __future__ import annotations

import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

FORBIDDEN_EXTS = {
    ".zip", ".7z", ".bin", ".rom", ".key", ".eeprom", ".3dsx", ".cia", ".elf",
    ".bnr", ".smdh", ".shbin", ".map", ".o", ".a", ".tar", ".gz", ".env", ".pem",
}
FORBIDDEN_DIR_NAMES = {"work", "build", "dist", "assets", "__pycache__", ".cache"}
FORBIDDEN_PREFIXES = ("SD-PRONTO", "native_0", "native_1", "z80_0", "kabuki_")
ALLOWED_LOG_PATHS = {"benchmarks/port_v0.8_old3ds.log"}

TEXT_EXTS = {
    ".c", ".cc", ".cpp", ".cxx", ".h", ".hpp", ".ipp", ".py", ".sh", ".cmake",
    ".pica", ".rsf", ".cfg", ".md", ".txt", ".json", ".log",
}
HEADER_REQUIRED_EXTS = {".c", ".cpp", ".h", ".py", ".sh", ".cfg"}
HEADER_EXEMPT_PREFIXES = ("recomp-common/lzma/", "benchmarks/")
HEADER_KEYWORDS = ("SPDX", "Copyright", "license:", "copyright-holders", "BSD", "GPL")

SECRET_PATTERNS = [
    ("personal_home_path", re.compile(r"/home/[A-Za-z0-9_.-]+")),
    ("github_pat", re.compile(r"\b(ghp_[A-Za-z0-9]{20,}|github_pat_[A-Za-z0-9_]{20,}|gho_[A-Za-z0-9]{20,})")),
    ("aws_key", re.compile(r"\bAKIA[0-9A-Z]{16}\b")),
    ("private_key_block", re.compile(r"BEGIN (?:RSA|OPENSSH|EC|DSA) PRIVATE KEY")),
    ("cps2_sound_driver_bytes", re.compile(r"2\.01b /CPS2")),
    ("prohibited_rom_mirror", re.compile(r"(wowroms|coolrom|emuparadise|romspedia)", re.I)),
]
SELF_PATH = "scripts/audit_public_tree.py"


def iter_files() -> list[str]:
    git_dir = os.path.join(ROOT, ".git")
    if os.path.isdir(git_dir):
        out = subprocess.check_output(["git", "-C", ROOT, "ls-files"], text=True)
        return [line for line in out.splitlines() if line]
    found: list[str] = []
    for dirpath, dirnames, filenames in os.walk(ROOT):
        dirnames[:] = sorted(d for d in dirnames if d != ".git")
        for fn in sorted(filenames):
            rel = os.path.relpath(os.path.join(dirpath, fn), ROOT)
            found.append(rel)
    return found


def main() -> int:
    os.chdir(ROOT)
    files = iter_files()
    issues: list[str] = []
    missing_hdr: list[str] = []

    for rel in files:
        parts = rel.split(os.sep)
        base = parts[-1]
        ext = os.path.splitext(base)[1].lower()

        if any(p in FORBIDDEN_DIR_NAMES or p.startswith("SD-PRONTO") for p in parts[:-1]):
            issues.append(f"Forbidden build/artifact directory tracked: {rel}")
        if base.startswith(FORBIDDEN_PREFIXES):
            issues.append(f"Forbidden generated/ROM artifact name: {rel}")
        if ext in FORBIDDEN_EXTS:
            issues.append(f"Forbidden binary/archive/key extension: {rel}")
        if ext == ".log" and rel not in ALLOWED_LOG_PATHS:
            issues.append(f"Unexpected log file: {rel}")
        if parts[0] == "roms" and rel != "roms/README.md":
            issues.append(f"Prohibited file inside roms/: {rel}")
        if base == "AGENTS.md":
            issues.append(f"Private developer prompt file should not be published: {rel}")

        if ext in TEXT_EXTS or base in ("CMakeLists.txt", ".gitignore", "LICENSE"):
            content = open(rel, "r", encoding="utf-8", errors="replace").read()
            for pat_name, rx in SECRET_PATTERNS:
                if rel == SELF_PATH and pat_name in ("cps2_sound_driver_bytes", "prohibited_rom_mirror"):
                    continue
                if rx.search(content):
                    issues.append(f"Pattern '{pat_name}' matched in {rel}")

            if ext in HEADER_REQUIRED_EXTS and not rel.startswith(HEADER_EXEMPT_PREFIXES):
                head = "\n".join(content.splitlines()[:12])
                if not any(kw in head for kw in HEADER_KEYWORDS):
                    missing_hdr.append(rel)

    print(f"Audited files: {len(files)}")
    if missing_hdr:
        print(f"Scripts/tools missing explicit SPDX header ({len(missing_hdr)}): {', '.join(missing_hdr)}")
    if issues:
        for item in issues:
            print(f"ERROR: {item}", file=sys.stderr)
        return 1
    print("AUDIT PASSED: 0 copyright/ROM/secret/path/binary violations found.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
