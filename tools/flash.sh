#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The Bootloader
# SPDX-License-Identifier: Apache-2.0
# Usage: tools/flash.sh <stc8g|stc15w> <port> <hex>
# Flashing erases the stock firmware for good. Wiring: docs/HARDWARE.md
set -euo pipefail
[ $# -eq 3 ] || { sed -n '2,3s/^# //p' "$0"; exit 2; }
MCU=$1 PORT=$2 HEX=$3
STCGAL="$(dirname "${BASH_SOURCE[0]}")/../toolchain/venv/bin/stcgal"

case "$MCU" in
  stc8g)  PROTO=stc8g ;;
  stc15w) PROTO=stc15 ;;
  *) echo "unknown MCU: $MCU" >&2; exit 2 ;;
esac
[ -x "$STCGAL" ] || { echo "stcgal missing: run tools/setup.sh" >&2; exit 1; }
[ -e "$PORT" ] || { echo "$PORT not found. Is the USB-serial adapter plugged in?" >&2; exit 1; }

# -t must match FOSC in src/board.h. P5.4 (RST) drives the display, so it must be a GPIO.
exec "$STCGAL" -P "$PROTO" -p "$PORT" -t 22118.4 -o reset_pin_enabled=false "$HEX"
