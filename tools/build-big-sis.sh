#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# out/vsbig.sis: DLLs of 48 to 160 MB of code and app/test/vsbig.cpp, which loads
# them on a phone. Run inside tools/vs.
set -e
source "$(dirname "$0")/env.sh"
E="${VS_EPOC:-/mnt/c/Users/User/Documents/GitHub/browser-symbian/sdk/SDK/epoc32}"
T="$VS_ROOT/out/build"; mkdir -p "$T"
bash "$VS_ROOT/tools/build-host.sh" ../app/test/vsbig | grep -E "error|FAILED" || true
cd "$VS_WORK/host-build"
bash "$VS_ROOT/tools/link-exe.sh" vsbig 0xE7A80026 "ReadUserData+WriteUserData" 0x8000 "efsrv hal econs" vsbig.o
uid=0xE7A80030
make_one() {
  local mb=$1 u=$2 d; d="$(mktemp -d "$VS_WORK/big.XXXXXX")"
  cat > "$d/b.S" <<ASM
	.section .rodata,"a",%progbits
	.p2align 12
big:	.set i, 0
	.rept $((mb * 256))
	.set k, 0
	.rept 32
	.word big + ((i * 7 + k * 977) % $((mb * 256))) * 4096
	.set k, k + 1
	.endr
	.fill 992, 4, i
	.set i, i + 1
	.endr
	.text
	.global vs_entry
vs_entry: bx lr
	.data
	.word 1
ASM
  "$VS_CLANG/clang" $VS_ARCH_FLAGS -c "$d/b.S" -o "$d/b.o"
  "$VS_CLANG/ld.lld" -pie --no-dynamic-linker -z notext -z norelro -T "$VS_ROOT/libc/image.ld" "$d/b.o" -o "$d/b.img"; rm "$d/b.o" "$d/b.S"
  "$VS_WORK/e32" make "$d/b.img" "vsbig$mb.dll" $u; "$VS_WORK/e32" check "$d/b.img" "vsbig$mb.dll"; rm -rf "$d"
}
make_one 48 0xE7A80031 & make_one 96 0xE7A80032 & wait
make_one 128 0xE7A80033 & make_one 160 0xE7A80034 & wait
sed 's/E7A80022/E7A80026/; s/"vstest"/"vsbig"/' "$VS_ROOT/app/test/vstest_reg.rss" > "$T/vsbig_reg.rss"
bash "$VS_ROOT/tools/rsc.sh" "$T/vsbig_reg.rss" "$T/vsbig_reg.rsc"
mv vsbig.exe vsbig48.dll vsbig96.dll vsbig128.dll vsbig160.dll "$T/"; cd "$T"; W="$(wslpath -w "$PWD")"
{ printf '&EN\r\n#{"Venetium big DLLs"},(0xE7A80026),0,1,1\r\n%%{"Computershik"}\r\n:"Computershik"\r\n[0x20022E6D], 0, 0, 0, {"S60ProductID"}\r\n'
  for f in vsbig.exe vsbig48.dll vsbig96.dll vsbig128.dll vsbig160.dll; do printf '"%s\\%s" - "c:\\sys\\bin\\%s"\r\n' "$W" $f $f; done
  printf '"%s\\vsbig_reg.rsc" - "c:\\private\\10003a3f\\import\\apps\\vsbig_reg.rsc"\r\n' "$W"; } > vsbig.txt
{ printf '\xff\xfe'; iconv -f UTF-8 -t UTF-16LE vsbig.txt; } > vsbig.pkg
"$E/tools/makesis.exe" "$W\\vsbig.pkg" "$(wslpath -w "$VS_ROOT/out")\\vsbig.sis" | tr -d '\r\0'; echo
ls -la vsbig*.dll "$VS_ROOT/out/vsbig.sis"; rm -f vsbig*.dll
