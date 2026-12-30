#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# Compiles a Symbian resource file: rsc.sh IN.rss OUT.rsc [DEFINE...]. rcomp is a
# Windows program that starts another one (uidcrc), so it works on drive C:.
set -e
source "$(dirname "$0")/env.sh"
E="${VS_EPOC:-/mnt/c/Users/User/Documents/GitHub/browser-symbian/sdk/SDK/epoc32}"; G="${VS_GCCE:-$HOME/symbian/gcce-15.2}"
in="$(realpath "$1")" out="$(realpath -m "$2")"; shift 2
T="$VS_ROOT/out/build"; mkdir -p "$T"; cd "$T"; b="$(basename "$out" .rsc)"
D=(); for d in "$@"; do D+=("-D$d"); done
"$G/bin/arm-none-symbianelf-cpp" -undef -nostdinc -D_UNICODE -DLANGUAGE_SC "${D[@]}" -I "$(dirname "$in")" -I . -I "$E/include" -I "$E/include/mw" -I "$E/include/variant" "$in" | grep -v '^#pragma' > "$b.i"
printf '@set PATH=%s;%%PATH%%\r\n@rcomp.exe -u "-o%s.rsc" "-h%s.rsg" "-s%s.i"\r\n' "$(wslpath -w "$E/tools")" "$b" "$b" "$b" > "$b.bat"
/mnt/c/Windows/System32/cmd.exe /c ".\\$b.bat" 2>&1 | tr -d '\r\0' | grep -aviE "047|^\s*$" || true
[ -s "$b.rsc" ] || { echo "no $b.rsc"; exit 1; }
[ "$T/$b.rsc" = "$out" ] || cp "$b.rsc" "$out"
