#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# out/release/: the package of out/ and the text of its release on GitHub, as the
# browsers out there look for it (engine/venetium_symbian/shell/vs_update.cc): the
# tag is the version, the package's name Venetium_VERSION.sis, and the text says how much
# it takes on disk C:. make-release.sh NOTES.md, inside tools/vs, after
# tools/build-sis.sh. It publishes nothing: it tells the command that does.
set -eo pipefail
source "$(dirname "$0")/env.sh"
[ -s "$1" ] || { echo "make-release.sh NOTES.md"; exit 1; }
source "$VS_ROOT/tools/version.sh"; vs_version same
S="$VS_ROOT/out/Venetium.sis" T="$VS_ROOT/out/build" O="$VS_ROOT/out/release"
# (The package is of this version, and not older than what it is made of.)
grep -q "(0xE7A80020),$PACKAGE" "$T/venetium.txt" || { echo "out/Venetium.sis is of another version than $VERSION: build it again"; exit 1; }
[ "$S" -nt "$VS_OUT/venetium_engine" ] || { echo "out/Venetium.sis is older than the engine"; exit 1; }
installed=0
for f in venetium.exe venetium_engine.dll venetium.rsc venetium.mif venetium_reg.rsc; do installed=$((installed + $(stat -c %s "$T/$f"))); done
rm -rf "$O"; mkdir -p "$O"; cp "$S" "$O/Venetium_$VERSION.sis"
{ cat "$1"; printf '\n<!-- installed-bytes: %s -->\n' "$installed"; } > "$O/notes.md"
echo "$VERSION: $(stat -c %s "$S") bytes, $installed on the phone, SHA-256 $(sha256sum "$S" | cut -d' ' -f1)"
echo "gh release create v$VERSION out/release/Venetium_$VERSION.sis --repo Computershik73/Venetium-Symbian --title \"Venetium $VERSION for Symbian\" --notes-file out/release/notes.md"
