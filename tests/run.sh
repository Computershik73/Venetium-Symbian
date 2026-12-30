#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# tests/*.c under qemu-arm, on Linux' kernel and on host/kernel. Inside tools/vs.
source "$(dirname "$0")/../tools/env.sh"
B="$VS_WORK/tests-build"; mkdir -p "$B/web"; cd "$B"
[ -s web/big ] || head -c 3000000 /dev/zero > web/big
(cd web; exec python3 -m http.server 18099 --bind 127.0.0.1 > /dev/null 2>&1) & W=$!
trap 'kill $W' EXIT
sleep 0.5
for t in "${@:-libc-test kernel-test}"; do for n in $t; do
  "$VS_CLANG/clang" $VS_ARCH_FLAGS --sysroot="$VS_SYSROOT" -fno-pic -fno-pie -O2 -w -c "$VS_ROOT/tests/$n.c" -o $n.o &&
  "$VS_CLANG/ld.lld" -pie --no-dynamic-linker -z notext -z norelro -T "$VS_ROOT/libc/image.ld" $n.o "$VS_SYSROOT/lib/libc.a" "$VS_SYSROOT/lib/libclang_rt.builtins.a" -o $n.img || exit 1
  for k in linux own; do echo "== $n on $k: $(VSRUN_KERNEL=$k timeout 30 qemu-arm -cpu arm1176 "$VS_WORK/vsrun" $n.img 18099 2>&1 | tail -${LINES_:-6})"; done
done; done
bash "$VS_ROOT/tests/grow.sh"
