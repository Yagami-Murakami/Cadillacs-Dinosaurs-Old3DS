#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail

BIN="${1:-dist/CadillacsDinosaurs-Old3DS.3dsx}"
FRAMES="${2:-480}"
TIMEOUT_S="${3:-120}"
PROF="${4:-work/azahar-test}"

RUNNER="${AZAHAR_RUNNER:-azahar}"
BASE_CFG="${AZAHAR_BASE_CFG:-}"

if ! command -v "$RUNNER" >/dev/null 2>&1 && [[ ! -x "$RUNNER" ]]; then
    echo "ERROR: Set AZAHAR_RUNNER to your local Azahar executable or ensure 'azahar' is in PATH." >&2
    exit 1
fi

PROF_ABS="$(mkdir -p "$PROF" && cd "$PROF" && pwd)"
SD="$PROF_ABS/data/azahar-emu/sdmc/3ds/CadillacsDinosaurs-Old3DS"

pkill -f "AppRun\.wrapped.*$PROF_ABS" 2>/dev/null || true
sleep 0.2

rm -rf "$PROF_ABS"
mkdir -p "$PROF_ABS/config/azahar-emu" "$PROF_ABS/cache" "$SD/roms"

if [[ -n "$BASE_CFG" ]] && [[ -f "$BASE_CFG" ]]; then
    cp "$BASE_CFG" "$PROF_ABS/config/azahar-emu/qt-config.ini"
    sed -i "s|^sdmc_directory=.*|sdmc_directory=$PROF_ABS/data/azahar-emu/sdmc/|g" "$PROF_ABS/config/azahar-emu/qt-config.ini"
    sed -i "s|^is_new_3ds=.*|is_new_3ds=false|g" "$PROF_ABS/config/azahar-emu/qt-config.ini"
    sed -i "s|^is_new_3ds\\\\default=.*|is_new_3ds\\\\default=false|g" "$PROF_ABS/config/azahar-emu/qt-config.ini"
else
    cat > "$PROF_ABS/config/azahar-emu/qt-config.ini" <<EOF
[System]
is_new_3ds=false
is_new_3ds\default=false
[Data%20Storage]
sdmc_directory=$PROF_ABS/data/azahar-emu/sdmc/
EOF
fi

ln -sf "$(pwd)/roms/dino.zip" "$SD/roms/dino.zip"
ln -sf "$(pwd)/roms/qsound.zip" "$SD/roms/qsound.zip"
if [[ "$FRAMES" -gt 0 ]]; then
    echo "$FRAMES" > "$SD/bench-frames.txt"
fi
if [[ -n "${DIAG_MODE:-}" ]]; then
    echo "$DIAG_MODE" > "$SD/diag-mode.txt"
fi
rm -f "$SD/port.log"

export AZAHAR_PROFILE="$PROF_ABS"
setsid "$RUNNER" "$BIN" </dev/null >"$PROF_ABS/azahar.log" 2>&1 &
PGID=$!

cleanup() {
    kill -TERM -- "-$PGID" 2>/dev/null || true
    pkill -TERM -f "AppRun\.wrapped.*$PROF_ABS" 2>/dev/null || true
    sleep 0.3
    kill -KILL -- "-$PGID" 2>/dev/null || true
    pkill -KILL -f "AppRun\.wrapped.*$PROF_ABS" 2>/dev/null || true
    wait "$PGID" 2>/dev/null || true
}
trap cleanup EXIT

START_TS=$(date +%s)
EXITED=0
while true; do
    if [[ -f "$SD/port.log" ]] && grep -q "Cadillacs Old 3DS exit:" "$SD/port.log"; then
        EXITED=1
        break
    fi
    if ! kill -0 "$PGID" 2>/dev/null; then
        break
    fi
    NOW=$(date +%s)
    if (( NOW - START_TS >= TIMEOUT_S )); then
        echo "TIMEOUT after ${TIMEOUT_S}s" >&2
        break
    fi
    sleep 0.25
done

echo "=== port.log ==="
if [[ -f "$SD/port.log" ]]; then
    cat "$SD/port.log"
else
    echo "(no port.log created)"
    tail -n 30 "$PROF_ABS/azahar.log" || true
fi

if [[ "$EXITED" -ne 1 ]]; then
    exit 1
fi
