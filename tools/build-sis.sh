#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# out/Venetium.sis: the program, the engine as a DLL, resources and icon.
# All on C:: a phone reads code page by page from its own memory only, and to an
# E7 its 16 GB (E:) are a card.
# Unsigned, as browser-symbian's packages: for a phone that installs such, or to
# be signed with one's own certificate. Run inside tools/vs, after
# tools/ninja.sh venetium_engine.
set -eo pipefail
source "$(dirname "$0")/env.sh"
E="${VS_EPOC:-/mnt/c/Users/User/Documents/GitHub/browser-symbian/sdk/SDK/epoc32}"
T="$VS_ROOT/out/build"; mkdir -p "$T"
source "$VS_ROOT/tools/version.sh"; vs_version next; version="$PACKAGE"
echo "=== Venetium $VERSION (for Symbian $PACKAGE) ==="
bash "$VS_ROOT/tools/build-app.sh" | tail -1
if [ "$1" = app ]; then
  # Only the program, for a phone that has all of it already: 60 KB, not 80 MB.
  cd "$T"; W="$(wslpath -w "$PWD")"
  { printf '&EN\r\n#{"Venetium"},(0xE7A80020),%s,TYPE=PU\r\n%%{"Computershik"}\r\n:"Computershik"\r\n[0x20022E6D], 0, 0, 0, {"S60ProductID"}\r\n' "$version"
    printf '"%s\\venetium.exe" - "c:\\sys\\bin\\venetium.exe"\r\n' "$W"
    printf '"%s\\venetium.rsc" - "c:\\resource\\apps\\venetium.rsc"\r\n' "$W"; } > update.txt
  { printf '\xff\xfe'; iconv -f UTF-8 -t UTF-16LE update.txt; } > update.pkg
  "$E/tools/makesis.exe" "$W\\update.pkg" "$(wslpath -w "$VS_ROOT/out")\\VenetiumUpdate.sis" | tr -d '\r\0'; echo
  ls -la "$VS_ROOT/out/VenetiumUpdate.sis"
  exit
fi
[ "$VS_WORK/e32" -nt "$VS_ROOT/tools/image/e32.cpp" ] || g++ -O2 -std=c++17 -pthread -o "$VS_WORK/e32" "$VS_ROOT/tools/image/e32.cpp"
engine="${1:-$VS_OUT/venetium_engine}"
"$VS_WORK/e32" make "$engine" "$VS_WORK/host-build/venetium_engine.dll" 0xE7A80023
"$VS_WORK/e32" check "$engine" "$VS_WORK/host-build/venetium_engine.dll"
cp "$VS_WORK/host-build/venetium_engine.dll" "$T/"
cp "$VS_ROOT/app/venetium/venetium.svg" "$T/"; cd "$T"
W="$(wslpath -w "$PWD")"; TOOLS="$(wslpath -w "$E/tools")"
printf '@set PATH=%s;%%PATH%%\r\n@mifconv.exe venetium.mif /V3 "/S%s" /T. /c32 venetium.svg\r\n' "$TOOLS" "$TOOLS" > mif.bat
/mnt/c/Windows/System32/cmd.exe /c '.\mif.bat' 2>&1 | tr -d '\r\0' | grep -aiE "error|loaded|writing" || true
[ -s venetium.mif ] || { echo "no icon"; exit 1; }
{ printf '&EN\r\n#{"Venetium"},(0xE7A80020),%s\r\n%%{"Computershik"}\r\n:"Computershik"\r\n; Symbian^3, Anna, Belle\r\n[0x20022E6D], 0, 0, 0, {"S60ProductID"}\r\n' "$version"
  for f in venetium.exe venetium_engine.dll; do printf '"%s\\%s" - "c:\\sys\\bin\\%s"\r\n' "$W" $f $f; done
  for f in venetium.rsc venetium.mif; do printf '"%s\\%s" - "c:\\resource\\apps\\%s"\r\n' "$W" $f $f; done
  printf '"%s\\venetium_reg.rsc" - "c:\\private\\10003a3f\\import\\apps\\venetium_reg.rsc"\r\n' "$W"; } > venetium.txt
{ printf '\xff\xfe'; iconv -f UTF-8 -t UTF-16LE venetium.txt; } > venetium.pkg
"$E/tools/makesis.exe" "$W\\venetium.pkg" "$(wslpath -w "$VS_ROOT/out")\\Venetium.sis" | tr -d '\r\0'; echo
ls -la "$VS_ROOT/out/Venetium.sis"
