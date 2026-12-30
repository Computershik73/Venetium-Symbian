#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# Links a program of the engine's build once more by hand, from the list of
# objects ninja left (NAME.rsp), beside a build that runs: relink.sh NAME OUT
# [SED-SCRIPT for the list]; more switches in VS_LINK_MORE. Run inside tools/vs.
set -e
source "$(dirname "$0")/env.sh"
cd "$VS_OUT"
sed -E "${3:-}" "$1.rsp" | tr ' ' '\n' | sed 's/^"\(.*\)"$/\1/' > "$VS_WORK/$1.relink.rsp"
# Rust's libraries are not in the list but in ninja's command.
RLIBS="$(ninja -t commands "$1" | tail -1 | tr ' ' '\n' | grep '\.rlib$' | sort -u | tr '\n' ' ')"
"$VS_CLANG/clang++" $VS_ARCH_FLAGS -nostdlib -fuse-ld=lld -Wl,-pie -Wl,--no-dynamic-linker -Wl,-z,notext -Wl,-z,norelro -Wl,--no-export-dynamic \
  -Wl,--icf=all -Wl,--gc-sections -Wl,-O2 -Wl,-z,noexecstack -Wl,-T,"$VS_ROOT/libc/image.ld" $VS_LINK_MORE \
  "@$VS_WORK/$1.relink.rsp" -Wl,--start-group $RLIBS -Wl,--end-group "$VS_SYSROOT/lib/libc.a" "$VS_SYSROOT/lib/libclang_rt.builtins.a" -o "$2"
ls -la "$2"
