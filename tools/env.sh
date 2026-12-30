# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# Paths of the build. Everything large lives on WSL's own disk, in ~/vs.
VS_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VS_WORK="${VS_WORK:-$HOME/vs}"
# The Chromium 150.0.7871.222 tree with Venetium-iOS' patches. It is only read:
# this port's changes go into an overlay on top of it (tools/vs).
VS_BASE_SRC="${VS_BASE_SRC:-$HOME/vi/src}"
VS_SRC="$VS_WORK/src"
VS_OUT="${VS_OUT:-$VS_SRC/out/symbian}"
VS_SYSROOT="$VS_WORK/sysroot"
VS_CLANG="$VS_SRC/third_party/llvm-build/Release+Asserts/bin"
VS_JOBS="${VS_JOBS:-10}"
# An ARM1176 (Nokia N8, E7, 603, 700, 701, 808): ARMv6K, VFPv2, no Thumb-2.
VS_ARCH_FLAGS="--target=arm-linux-musleabi -mcpu=arm1176jzf-s -mfpu=vfpv2 -mfloat-abi=softfp -marm"
export VS_ROOT VS_WORK VS_BASE_SRC VS_SRC VS_OUT VS_SYSROOT VS_CLANG VS_JOBS VS_ARCH_FLAGS
