#!/usr/bin/env bash
# Fetch the SA-MP 0.3.DL-R1 client data files for the Android port.
# Downloads the official NSIS installer from a mirror, checks its SHA-256 and size,
# then extracts it with 7z (the installer is never run) and copies the files the
# port needs into assets/samp/.
set -euo pipefail

EXPECTED_SHA256="fddbef743914d6a4a8d9b9895f219864bbb238a447bf36b8a8d652e303d78acb"
EXPECTED_SIZE=15656217
INSTALLER_NAME="sa-mp-0.3.DL-R1-install.exe"
MIRRORS=(
  "https://itsneufox.com/archive/SA-MP/0.3DL/sa-mp-0.3.DL-R1-install.exe"
  "https://pawnokit.dev/download/sa-mp-0.3.DL-R1-install.exe"
)

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(dirname "$SCRIPT_DIR")"
OUT_DIR="${OUT_DIR:-$REPO_ROOT/assets/samp}"

find_7z() {
  for tool in 7z 7zz 7za; do
    if command -v "$tool" >/dev/null 2>&1; then
      echo "$tool"
      return 0
    fi
  done
  echo "ERROR: 7z not found. Install p7zip-full (Debian/Ubuntu) or 7zip." >&2
  return 1
}

SEVENZ="$(find_7z)"

TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT
INSTALLER="$TMP_DIR/$INSTALLER_NAME"

echo "Downloading SA-MP 0.3.DL-R1 installer (expected $EXPECTED_SIZE bytes, SHA-256 $EXPECTED_SHA256)..."
VERIFIED=0
for url in "${MIRRORS[@]}"; do
  echo "Trying mirror: $url"
  rm -f "$INSTALLER"
  if ! curl -fSL --retry 3 --connect-timeout 30 --max-time 300 -o "$INSTALLER" "$url"; then
    echo "ERROR: download failed: $url. Trying next mirror." >&2
    continue
  fi

  actual_size="$(stat -c%s "$INSTALLER")"
  actual_hash="$(sha256sum "$INSTALLER" | awk '{print $1}')"
  echo "  size:   $actual_size"
  echo "  sha256: $actual_hash"

  if [ "$actual_size" -ne "$EXPECTED_SIZE" ]; then
    echo "ERROR: size mismatch from $url (got $actual_size, expected $EXPECTED_SIZE). Trying next mirror." >&2
    continue
  fi
  if [ "$actual_hash" != "$EXPECTED_SHA256" ]; then
    echo "ERROR: SHA-256 mismatch from $url (got $actual_hash, expected $EXPECTED_SHA256). Trying next mirror." >&2
    continue
  fi

  VERIFIED=1
  echo "Installer verified: size and SHA-256 match."
  break
done

if [ "$VERIFIED" -ne 1 ]; then
  echo "ERROR: no mirror returned the expected sa-mp-0.3.DL-R1-install.exe (size $EXPECTED_SIZE, SHA-256 $EXPECTED_SHA256)." >&2
  exit 1
fi

echo "Extracting installer with $SEVENZ (not executing it)..."
EXTRACT_DIR="$TMP_DIR/extract"
mkdir -p "$EXTRACT_DIR"
"$SEVENZ" x -y -o"$EXTRACT_DIR" "$INSTALLER" > /dev/null

mkdir -p "$OUT_DIR"
FOUND=()
MISSING=()

for name in gtaweap3.ttf sampaux3.ttf samp.saa sampgui.png mouse.png; do
  src="$(find "$EXTRACT_DIR" -type f -iname "$name" -print | sort | head -n 1 || true)"
  if [ -n "$src" ]; then
    cp "$src" "$OUT_DIR/$name"
    FOUND+=("$name")
  else
    MISSING+=("$name")
  fi
done

samp_src="$(find "$EXTRACT_DIR" -type d -iname "SAMP" -print | sort | head -n 1 || true)"
if [ -n "$samp_src" ] && [ -n "$(find "$samp_src" -type f -print -quit)" ]; then
  rm -rf "$OUT_DIR/SAMP"
  cp -a "$samp_src" "$OUT_DIR/SAMP"
  FOUND+=("SAMP/")
else
  MISSING+=("SAMP/")
fi

echo
echo "Found in assets/samp/:"
if [ "${#FOUND[@]}" -eq 0 ]; then
  echo "  (none)"
else
  for item in "${FOUND[@]}"; do
    if [ "$item" = "SAMP/" ]; then
      file_count="$(find "$OUT_DIR/SAMP" -type f | wc -l | tr -d ' ')"
      echo "  SAMP/ ($file_count files)"
      find "$OUT_DIR/SAMP" -type f -printf '    %P (%s bytes)\n' | sort
    else
      echo "  $item ($(stat -c%s "$OUT_DIR/$item") bytes)"
    fi
  done
fi

echo
echo "Missing from assets/samp/:"
if [ "${#MISSING[@]}" -eq 0 ]; then
  echo "  (none)"
else
  for item in "${MISSING[@]}"; do
    echo "  $item"
  done
  echo "ERROR: required SA-MP files are missing from the installer." >&2
  exit 1
fi

echo
echo "Done. Files are in $OUT_DIR"
