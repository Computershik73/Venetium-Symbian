#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# host/symbian with host/kernel, compiled for the phone: GCC 15.2 for
# arm-none-symbianelf and the Symbian^3 SDK of browser-symbian. Objects only;
# tools/build-app.sh links them.
set -e
source "$(dirname "$0")/env.sh"
export VS_GCCE="${VS_GCCE:-$HOME/symbian/gcce-15.2}"
export VS_EPOC="${VS_EPOC:-/mnt/c/Users/User/Documents/GitHub/browser-symbian/sdk/SDK/epoc32}"
B="$VS_WORK/host-build"; mkdir -p "$B"; cd "$B"
E="$VS_EPOC/include"
FLAGS="-march=armv6k+fp -mtune=arm1176jzf-s -mfpu=vfpv2 -mfloat-abi=softfp -marm -mthumb-interwork -fno-pic -O2 -fexceptions -fno-strict-aliasing -std=gnu++17 -fno-threadsafe-statics -fno-use-cxa-atexit -Wall -Wno-ctor-dtor-privacy -Wno-unknown-pragmas -Wno-class-memaccess -Wno-register -Wno-unused-variable -Wno-attributes
 -D__SYMBIAN32__ -D__EPOC32__ -D__MARM__ -D__EABI__ -D__MARM_ARMV5__ -D__ARMV6__ -D__MARM_INTERWORK__ -D__GCCE__ -D__GCCE_4__ -D__GCCE_4_4__ -D__GCCE_15__ -D_UNICODE -D__SUPPORT_CPP_EXCEPTIONS__ -DNDEBUG -D__EXE__
 -include $E/gcce/gcce.h -isystem $E/stdapis -isystem $E -isystem $E/variant -isystem $E/platform -isystem $E/mw -isystem $E/app -isystem $E/platform/mw -isystem $E/platform/app -I $VS_SYSROOT/include-host ${VS_INCLUDE:+-I $VS_INCLUDE} ${VS_TEST_FLAGS:-}"
c() { "$VS_GCCE/bin/arm-none-symbianelf-g++" $FLAGS "-D__PRODUCT_INCLUDE__=\"$E/variant/Symbian_OS.hrh\"" -c "$VS_ROOT/host/$1.cpp" -o "$(basename $1).o" || { rm -f "$(basename $1).o"; echo "FAILED $1" | tee -a failed; }; }
# (With the newest header the engine and the program share; and an object that did
# not compile is no old one that links.)
mkdir -p "$VS_SYSROOT/include-host"; cp -u "$VS_ROOT/libc/vs_host.h" "$VS_SYSROOT/include-host/"
rm -f failed
for f in ${@:-kernel/kernel kernel/files kernel/memory symbian/port symbian/net}; do c $f & done; wait
[ ! -e failed ] || exit 1
ls -la *.o
