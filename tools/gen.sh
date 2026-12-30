#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# Writes out/symbian/args.gn from args/symbian.gn and runs gn gen. Run inside
# tools/vs. VS_ARGS adds arguments, VS_OUT names another directory.
set -e
source "$(dirname "$0")/env.sh"
mkdir -p "$VS_OUT"
# (Another path or another profile there means that everything is built anew.)
pgo="${VS_PGO:-$(cd "$VS_BASE_SRC/.." && pwd)/pgo/ios-armv7.profdata}"
[ -s "$pgo" ] || { echo "no profile: $pgo (VS_PGO=FILE; or chrome_pgo_phase = 0 in VS_ARGS)"; exit 1; }
sed -e "s|@VS_SYSROOT@|$VS_SYSROOT|g" -e "s|@VS_ROOT@|$VS_ROOT|g" -e "s|@VS_PGO@|$pgo|g" "$VS_ROOT/args/symbian.gn" > "$VS_OUT/args.gn.new"
printf '%b\n' "${VS_ARGS:-}" >> "$VS_OUT/args.gn.new"
cmp -s "$VS_OUT/args.gn.new" "$VS_OUT/args.gn" && rm "$VS_OUT/args.gn.new" || mv "$VS_OUT/args.gn.new" "$VS_OUT/args.gn"
# The ad blocker's lists, from the iOS port's build (none: nothing is blocked).
filters="${VS_FILTERS:-$(ls "$VS_BASE_SRC"/out/*/venetium_filters/filters.indexed 2>/dev/null | head -1)}"
[ -n "$filters" ] || { filters=/dev/null; echo "no lists for the ad blocker"; }
mkdir -p "$VS_ROOT/engine/venetium_symbian/filters"
mine="$VS_ROOT/engine/venetium_symbian/filters/filters.indexed"
cmp -s "$filters" "$mine" || cat "$filters" > "$mine"
cd "$VS_SRC"
[ -e venetium_symbian ] || ln -s "$VS_ROOT/engine/venetium_symbian" venetium_symbian
buildtools/linux64/gn gen "$VS_OUT" --root-target=//venetium_symbian "--root-pattern=//venetium_symbian:*" "$@"
