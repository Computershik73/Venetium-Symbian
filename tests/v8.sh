#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# V8 as a phone runs it, under qemu-arm on host/kernel, through the tests of
# Venetium-iOS (tools/v8-tests): every compiler and the collector under pressure.
#   tests/v8.sh [DIRECTORY with d8, icudtl.dat, snapshot_blob.bin]
# (Build d8 first, each time: its snapshot is renewed with the engine.)
source "$(dirname "$0")/../tools/env.sh"
T="${VS_V8_TESTS:-$VS_ROOT/../Venetium-iOS/tools/v8-tests}"; cd "${1:-$VS_OUT}"
L="$(mktemp -d)"; cp "$T"/*.js "$L/"
runs=(
  "features " "features --jitless" "features --always-sparkplug" "features --no-sparkplug --interrupt-budget=2000"
  "features --single-threaded" "features --flush-baseline-code --stress-flush-code --always-sparkplug --gc-interval=3000"
  "gc-graph " "gc-graph --single-threaded-gc --max-semi-space-size=1" "gc-graph --stress-compaction" "gc-graph --stress-incremental-marking" "gc-graph --jitless" "gc-graph --gc-interval=4000"
  "regexp-random " "regexp-random --regexp-interpret-all" "regexp-random --no-regexp-tier-up"
)
one() { local n=$1 t=${runs[$1]%% *} f=${runs[$1]#* } a="${ROUNDS:-1} $1"; [ $t = regexp-random ] && a="400 1"
  VSRUN_FREE_MB=200 VSRUN_KERNEL=own timeout ${T_:-100} qemu-arm -cpu arm1176 "$VS_WORK/vsrun" ./d8 --stack-size=400 $f "$L/$t.js" -- $a > "$L/$n" 2>&1; echo $? > "$L/$n.exit"; }
for i in "${!runs[@]}"; do one $i & [ $(( (i + 1) % 5 )) = 0 ] && wait; done; wait
for i in "${!runs[@]}"; do echo "$(cat "$L/$i.exit") | ${runs[$i]} | $(tail -1 "$L/$i" | cut -c1-120)"; done
bad=$(cat "$L"/*.exit | grep -vc "^0$"); echo "${#runs[@]} runs, $bad failed; logs: $L"; [ "$bad" = 0 ]
