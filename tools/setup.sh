#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The Bootloader
# SPDX-License-Identifier: Apache-2.0
# Fetch everything needed to build and flash the CAI-201 firmware.
# No root needed: all of it lands in ./toolchain. Safe to re-run; each step is
# skipped when its result is already present and working.
# The reference PDFs are optional: a dead link there is only a warning.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TC="$ROOT/toolchain"
DL="$TC/downloads"
REF="$ROOT/docs/ref"

SDCC_VER=4.5.0
SDCC_TAR="sdcc-$SDCC_VER-amd64-unknown-linux2.5.tar.bz2"
SDCC_URL="https://downloads.sourceforge.net/project/sdcc/sdcc-linux-amd64/$SDCC_VER/$SDCC_TAR"
SDCC_SHA256=3395722e3f8a31ce6a14c75fc419f586a3573b939f85efee5c88cdd35820a240
STCGAL_VER=1.10

say()  { printf '==> %s\n' "$*"; }
skip() { printf '  - %s (already done)\n' "$*"; }
die()  { printf 'ERROR: %s\n' "$*" >&2; exit 1; }

sha_ok() { [ -f "$1" ] && echo "$2  $1" | sha256sum -c --status 2>/dev/null; }

# fetch URL FILE SHA256: downloads to a .part file, so an interrupted run never
# leaves a half file that looks complete.
fetch() {
  if sha_ok "$2" "$3"; then skip "$(basename "$2")"; return 0; fi
  say "Downloading $(basename "$2")"
  curl -fL --retry 3 --connect-timeout 20 -sS -o "$2.part" "$1" || return 1
  sha_ok "$2.part" "$3" || { echo "checksum mismatch: $1" >&2; rm -f "$2.part"; return 1; }
  mv "$2.part" "$2"
}

[ "$(uname -s)-$(uname -m)" = Linux-x86_64 ] || die "this script supports Linux x86_64 only"
for t in curl tar bzip2 sha256sum python3 make gcc; do
  command -v "$t" >/dev/null || die "missing '$t' (try: sudo apt install curl bzip2 python3 python3-venv make gcc)"
done
mkdir -p "$DL" "$REF"

# --- SDCC -------------------------------------------------------------------
sdcc_ok() { "$TC/sdcc/bin/sdcc" --version 2>/dev/null | grep -q "$SDCC_VER"; }
if sdcc_ok; then
  skip "SDCC $SDCC_VER"
else
  fetch "$SDCC_URL" "$DL/$SDCC_TAR" "$SDCC_SHA256" || die "could not download SDCC"
  say "Unpacking SDCC $SDCC_VER"
  rm -rf "$TC/sdcc" "$TC/sdcc.tmp"; mkdir "$TC/sdcc.tmp"
  tar -xjf "$DL/$SDCC_TAR" -C "$TC/sdcc.tmp" --strip-components=1
  mv "$TC/sdcc.tmp" "$TC/sdcc"
  sdcc_ok || die "SDCC was unpacked but does not run"
fi

# --- stcgal (flasher) -------------------------------------------------------
stcgal_ok() { "$TC/venv/bin/stcgal" -V 2>/dev/null | grep -q "$STCGAL_VER"; }
if stcgal_ok; then
  skip "stcgal $STCGAL_VER"
else
  say "Installing stcgal $STCGAL_VER"
  python3 -m venv --clear "$TC/venv" || die "venv failed (try: sudo apt install python3-venv)"
  "$TC/venv/bin/pip" install --quiet --disable-pip-version-check "stcgal==$STCGAL_VER"
  stcgal_ok || die "stcgal was installed but does not run"
fi

# --- Reference documents (optional) -----------------------------------------
ref() { fetch "$1" "$REF/$2" "$3" || echo "WARNING: could not get $2 (not needed to build)" >&2; }
ref "https://myosuploads3.banggood.com/products/20220107/20220107035612clock.pdf" \
  clock.pdf 50ab8d6e308c6e7565f96eb2b74d8bf3ec075e306ab7dcadd91b5ce697274f3e
ref "http://www.diyleyuan.com/jc/201C/Installation%20tutorial%20of%20seven%20color%20digital%20clock%20CAI-201.pdf" \
  CAI-201_diyleyuan_7color.pdf 947102c0c28448b5398be598cbb266b42f741c3e44ada6897b89d342c3b8d8f7
ref "https://atta.szlcsc.com/upload/public/pdf/source/20240428/DC39D07D8B1FF4F31CB6BA35AA568FFF.pdf" \
  SM5166P_datasheet.pdf 7db1109b09e0be666a20ccecd825c1964069f6e9b17dd90a7a7ca51e2085bfe2
ref "https://www.stcmicro.com/datasheet/STC8G-en.pdf" \
  STC8G-en.pdf ccd8738f4fc6c85feff95f6c36b5e86b46b873685a8c3d0114f2c6c73529ca1e
# icstation.com sends the wrong intermediate certificate, so curl cannot verify it.
# Supply the right one (Sectigo DV R36, itself checked against the system roots)
# rather than turning verification off.
cat /etc/ssl/certs/ca-certificates.crt "$ROOT/tools/icstation-intermediate.pem" > "$DL/ca-bundle.pem" 2>/dev/null || true
CURL_CA_BUNDLE="$DL/ca-bundle.pem" ref "https://www.icstation.com/product_document/Download/GY19490_User%20manual.pdf" \
  GY19490_manual.pdf 413317af1251722bb039d2468e4031c1eb5d76ab2bd57302a24c209c894333ba

# --- Serial port access -----------------------------------------------------
if ! id -nG | tr ' ' '\n' | grep -qx dialout; then
  echo "NOTE: you are not in the 'dialout' group; flashing needs: sudo usermod -aG dialout \$USER" >&2
fi

say "Ready: $("$TC/sdcc/bin/sdcc" --version | head -1 | grep -oE '[0-9]+\.[0-9]+\.[0-9]+ #[0-9]+'), $("$TC/venv/bin/stcgal" -V 2>&1 | head -1)"
