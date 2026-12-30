#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# The engine's C library (musl 1.2.6 with patches/musl) and compiler-rt's
# builtins for an ARM1176, into ~/vs/sysroot. Run inside tools/vs.
set -e
source "$(dirname "$0")/env.sh"
B="$VS_WORK/musl"; M="$B/musl-1.2.6"; RT="${VS_COMPILER_RT:-$HOME/vi/compiler-rt}"
if [ ! -f "$M/.patched" ]; then
  rm -rf "$M"; mkdir -p "$B"
  tar xzf "$VS_WORK/dl/musl/musl-1.2.6.tar.gz" -C "$B"
  for p in "$VS_ROOT"/patches/musl/*.patch; do patch -d "$M" -p1 -s < "$p"; done
  touch "$M/.patched"
fi
cp "$VS_ROOT/libc/vs_host.h" "$M/src/internal/vs_host.h"
CFLAGS_="-Os -fno-pic -fno-pie -fno-unwind-tables -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections"
mkdir -p "$B/build"; cd "$B/build"
if [ ! -f config.mak ]; then
  CC="$VS_CLANG/clang $VS_ARCH_FLAGS" AR="$VS_CLANG/llvm-ar" RANLIB="$VS_CLANG/llvm-ar s" \
  CFLAGS="$CFLAGS_" LIBCC=" " "$M/configure" --target=arm-linux-musleabi --prefix="$VS_SYSROOT" \
    --disable-shared --disable-gcc-wrapper > configure.log 2>&1 || { tail -20 configure.log; exit 1; }
fi
make -j"$VS_JOBS" > make.log 2>&1 || { grep -m20 -E "error|Error" make.log; exit 1; }
# (Only what has changed is copied: every object of the engine depends on these
# headers, by their dates.)
rm -rf "$B/stage"; make install DESTDIR="$B/stage" > install.log 2>&1
S="$B/stage$VS_SYSROOT"
cp "$VS_ROOT/libc/vs_host.h" "$S/include/"
cp -r "$VS_ROOT/libc/include/." "$S/include/"
(cd "$S" && find . -type f) | while read -r f; do
  cmp -s "$S/$f" "$VS_SYSROOT/$f" || { mkdir -p "$(dirname "$VS_SYSROOT/$f")"; cp "$S/$f" "$VS_SYSROOT/$f"; echo "installed $f"; }
done
# (FFmpeg's build names zlib, of which it uses nothing.)
[ -f "$VS_SYSROOT/lib/libz.a" ] || "$VS_CLANG/llvm-ar" rcs "$VS_SYSROOT/lib/libz.a"
# The kernel's headers (Chromium includes linux/*.h here and there).
for d in linux asm asm-generic mtd rdma sound video misc scsi drm xen; do
  # (libc/include has a few of its own, which are there already.)
  [ -d /usr/arm-linux-gnueabi/include/$d ] && cp -rn /usr/arm-linux-gnueabi/include/$d "$VS_SYSROOT/include/" 2>/dev/null || true
done
# compiler-rt's builtins.
S="$(find "$RT" -type d -path '*lib/builtins' | head -1)"
mkdir -p "$B/rt"; cd "$B/rt"
cat > rt.mk <<MK
SRC:=$S
C:=$(cd "$S" && ls *.c | grep -vE '^(atomic|emutls|gcc_personality|enable_execute|clear_cache|os_version|eprintf|trampoline|cpu_model|.*xf[0-9]*\.c|.*xf.*|.*tf[0-9]*\.c|.*tf.*|.*bf.*|.*ti[0-9].*|.*ti\.c|apple|int_util_|divxc3|mulxc3|divtc3|multc3|divhc3|mulhc3|.*hf.*|crt)' | tr '\n' ' ') int_util.c
OBJ:=\$(addsuffix .o,\$(filter-out divsi3 udivsi3 modsi3 umodsi3 divmodsi4 udivmodsi4,\$(basename \$(C)))) aeabi.o unwind.o
all: libclang_rt.builtins.a
F:=$VS_CLANG/clang $VS_ARCH_FLAGS --sysroot=$VS_SYSROOT $CFLAGS_ -std=c11 -DCOMPILER_RT_ARMHF_TARGET=0 -fvisibility=hidden
%.o: \$(SRC)/%.c ; @\$(F) -c \$< -o \$@
aeabi.o: $VS_ROOT/libc/aeabi.S ; @\$(F) -c \$< -o \$@
unwind.o: $VS_ROOT/libc/unwind.c ; @\$(F) -w -c \$< -o \$@
libclang_rt.builtins.a: \$(OBJ) ; @rm -f \$@; $VS_CLANG/llvm-ar rcs \$@ \$^
MK
make -k -j"$VS_JOBS" -f rt.mk > rt.log 2>&1 || { grep -m15 error rt.log; exit 1; }
cmp -s libclang_rt.builtins.a "$VS_SYSROOT/lib/libclang_rt.builtins.a" || cp libclang_rt.builtins.a "$VS_SYSROOT/lib/"
ls -la "$VS_SYSROOT/lib/libc.a" "$VS_SYSROOT/lib/libclang_rt.builtins.a"
