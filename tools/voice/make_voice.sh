#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The Bootloader
# SPDX-License-Identifier: Apache-2.0
# Regenerates the spoken prompts. Only needed after changing PROMPTS in make_voice.py: the
# generated files are kept in src/. Needs apt-get download (Debian/Ubuntu) but no root.
# Previews of every prompt are written to toolchain/voice/wav. Safe to re-run.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
V="$ROOT/toolchain/voice"
LIB="$V/root/usr/lib/x86_64-linux-gnu"
mkdir -p "$V/deb" "$V/wav/male" "$V/wav/female"

if [ ! -x "$V/root/usr/bin/espeak-ng" ]; then
  (cd "$V/deb" && apt-get download espeak-ng espeak-ng-data libespeak-ng1 libsonic0 libpcaudio0)
  for d in "$V"/deb/*.deb; do dpkg -x "$d" "$V/root"; done
fi
if ! "$V/venv/bin/python" -c 'import numpy, scipy' 2>/dev/null; then
  python3 -m venv --clear "$V/venv"
  "$V/venv/bin/pip" install --quiet --disable-pip-version-check numpy scipy
fi
export LD_LIBRARY_PATH="$LIB" ESPEAK_DATA_PATH="$LIB/espeak-ng-data" ESPEAK="$V/root/usr/bin/espeak-ng"
"$V/venv/bin/python" "$ROOT/tools/voice/make_voice.py" "$ROOT/src" "$V/wav"
