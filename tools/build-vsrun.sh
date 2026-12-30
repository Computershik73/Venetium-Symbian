#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# host/qemu: ~/vs/vsrun, which loads the engine on Linux for ARM.
set -e
source "$(dirname "$0")/env.sh"
B="$VS_WORK/vsrun-build"; mkdir -p "$B"; cd "$B"
F="-I$VS_ROOT/libc -O2 -g -march=armv6k -mfpu=vfpv2 -mfloat-abi=softfp -marm -fno-stack-protector -Wall -Wno-strict-aliasing"
arm-linux-gnueabi-gcc-15 $F -c "$VS_ROOT/host/qemu/vsrun.c" -o vsrun.o &
for f in kernel/kernel kernel/files kernel/memory qemu/port qemu/app; do
  arm-linux-gnueabi-g++-15 $F -fno-exceptions -fno-rtti -c "$VS_ROOT/host/$f.cpp" -o "$(basename $f).o" &
done
wait
arm-linux-gnueabi-g++-15 -static -o "$VS_WORK/vsrun" vsrun.o kernel.o files.o memory.o port.o app.o
ls -la "$VS_WORK/vsrun"
