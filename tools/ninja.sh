#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# Runs ninja in the engine's build directory, inside tools/vs.
source "$(dirname "$0")/env.sh"
export PYTHON_CPU_COUNT="${PYTHON_CPU_COUNT:-3}"
# Which functions run, in what order: the linker lays them together (tools/code-order.py).
ORDER="$VS_ROOT/tools/code-order.txt.xz"
[ "$VS_OUT/code-order.txt" -nt "$ORDER" ] || { xz -dc "$ORDER" > "$VS_OUT/code-order.txt"; rm -f "$VS_OUT/venetium_engine"; }
exec ninja -C "$VS_OUT" -j "$VS_JOBS" -d keeprsp "$@"
