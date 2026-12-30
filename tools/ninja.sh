#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# Runs ninja in the engine's build directory, inside tools/vs.
source "$(dirname "$0")/env.sh"
export PYTHON_CPU_COUNT="${PYTHON_CPU_COUNT:-3}"
exec ninja -C "$VS_OUT" -j "$VS_JOBS" -d keeprsp "$@"
