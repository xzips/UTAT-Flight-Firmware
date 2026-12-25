#!/usr/bin/env bash
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
BOARD="$(dirname "$HERE")"
ELF="${BOARD}/build/firmware.elf"
CFG="${BOARD}/openocd/rab.cfg"
[ -f "$ELF" ] || { echo "Run scripts/build.sh first ($ELF missing)" >&2; exit 1; }
command -v openocd >/dev/null || { echo "openocd not in PATH" >&2; exit 1; }
cd "$BOARD"
openocd -f "$CFG" -c "program \"$ELF\" verify reset exit"
