#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# out/vstest.sis: tests/libc-test.c as an engine image, and a program that runs
# it through host/symbian. Run inside tools/vs.
set -e
source "$(dirname "$0")/env.sh"
E="${VS_EPOC:-/mnt/c/Users/User/Documents/GitHub/browser-symbian/sdk/SDK/epoc32}"; G="${VS_GCCE:-$HOME/symbian/gcce-15.2}"
bash "$VS_ROOT/tools/build-host.sh" kernel/kernel kernel/files kernel/memory symbian/port symbian/net symbian/engine ../app/test/vstest > /dev/null
cd "$VS_WORK/host-build"
bash "$VS_ROOT/tools/link-exe.sh" vstest 0xE7A80022 "NetworkServices+ReadUserData+WriteUserData" 0x8000 "efsrv esock insock hal random charconv extendedconnpref netmeta econs" vstest.o engine.o port.o net.o kernel.o files.o memory.o
"$VS_CLANG/clang" $VS_ARCH_FLAGS --sysroot="$VS_SYSROOT" -fno-pic -fno-pie -O2 -w -Dmain=libc_test -c "$VS_ROOT/tests/libc-test.c" -o libc-test.o
"$VS_CLANG/clang" $VS_ARCH_FLAGS --sysroot="$VS_SYSROOT" -fno-pic -fno-pie -O2 -w -Dmain=kernel_test -c "$VS_ROOT/tests/kernel-test.c" -o kernel-test.o
"$VS_CLANG/clang" $VS_ARCH_FLAGS --sysroot="$VS_SYSROOT" -fno-pic -fno-pie -O2 -w -c "$VS_ROOT/tests/phone-test.c" -o phone-test.o
"$VS_CLANG/ld.lld" -pie --no-dynamic-linker -z notext -z norelro -T "$VS_ROOT/libc/image.ld" phone-test.o libc-test.o kernel-test.o "$VS_SYSROOT/lib/libc.a" "$VS_SYSROOT/lib/libclang_rt.builtins.a" -o vs_test.img
[ "$VS_WORK/e32" -nt "$VS_ROOT/tools/image/e32.cpp" ] || g++ -O2 -std=c++17 -pthread -o "$VS_WORK/e32" "$VS_ROOT/tools/image/e32.cpp"
"$VS_WORK/e32" make vs_test.img vs_test.dll 0xE7A80021; "$VS_WORK/e32" check vs_test.img vs_test.dll
T="$VS_ROOT/out/build"; mkdir -p "$T"
bash "$VS_ROOT/tools/rsc.sh" "$VS_ROOT/app/test/vstest_reg.rss" "$T/vstest_reg.rsc"
if [ "${1:-}" = js ]; then
  # out/vsjs.sis: V8's shell (a directory with d8, icudtl.dat and snapshot_blob.bin is $2).
  D="${2:-$VS_OUT}"
  VS_TEST_FLAGS=-DVS_TEST_JS bash "$VS_ROOT/tools/build-host.sh" ../app/test/vstest > /dev/null; mv vstest.o vsjs.o
  bash "$VS_ROOT/tools/link-exe.sh" vsjs 0xE7A80025 "NetworkServices+ReadUserData+WriteUserData" 0x8000 "efsrv esock insock hal random charconv extendedconnpref netmeta econs" vsjs.o engine.o port.o net.o kernel.o files.o memory.o
  "$VS_WORK/e32" make "$D/d8" vs_js.dll 0xE7A80024; "$VS_WORK/e32" check "$D/d8" vs_js.dll
  sed 's/E7A80022/E7A80025/; s/"vstest"/"vsjs"/' "$VS_ROOT/app/test/vstest_reg.rss" > "$T/vsjs_reg.rss"
  bash "$VS_ROOT/tools/rsc.sh" "$T/vsjs_reg.rss" "$T/vsjs_reg.rsc"
  cp vsjs.exe vs_js.dll "$D/icudtl.dat" "$D/snapshot_blob.bin" "$VS_ROOT/tests/phone.js" "$T/"; cd "$T"; O="$VS_ROOT/out"; W="$(wslpath -w "$PWD")"
  { printf '&EN\r\n#{"Venetium V8 test"},(0xE7A80025),0,1,%d\r\n%%{"Computershik"}\r\n:"Computershik"\r\n[0x20022E6D], 0, 0, 0, {"S60ProductID"}\r\n' $(( ($(date +%s) - $(date -d 2026-01-01 +%s)) / 3600 ))
    for f in vsjs.exe vs_js.dll; do printf '"%s\\%s" - "c:\\sys\\bin\\%s"\r\n' "$W" $f $f; done
    for f in icudtl.dat snapshot_blob.bin phone.js; do printf '"%s\\%s" - "c:\\Data\\VenetiumTest\\%s"\r\n' "$W" $f $f; done
    printf '"%s\\vsjs_reg.rsc" - "c:\\private\\10003a3f\\import\\apps\\vsjs_reg.rsc"\r\n' "$W"; } > vsjs.txt
  { printf '\xff\xfe'; iconv -f UTF-8 -t UTF-16LE vsjs.txt; } > vsjs.pkg
  "$E/tools/makesis.exe" "$W\\vsjs.pkg" "$(wslpath -w "$O")\\vsjs.sis" | tr -d '\r\0'; echo; ls -la "$O/vsjs.sis"; exit 0
fi
cp vstest.exe vs_test.dll "$T/"; cd "$T"; O="$VS_ROOT/out"; W="$(wslpath -w "$PWD")"
build=$(( ($(date +%s) - $(date -d 2026-01-01 +%s)) / 3600 ))
{ printf '&EN\r\n#{"Venetium test"},(0xE7A80022),0,1,%d\r\n%%{"Computershik"}\r\n:"Computershik"\r\n[0x20022E6D], 0, 0, 0, {"S60ProductID"}\r\n' $build
  for f in vstest.exe vs_test.dll; do printf '"%s\\%s" - "c:\\sys\\bin\\%s"\r\n' "$W" $f $f; done
  printf '"%s\\vstest_reg.rsc" - "c:\\private\\10003a3f\\import\\apps\\vstest_reg.rsc"\r\n' "$W"; } > vstest.txt
{ printf '\xff\xfe'; iconv -f UTF-8 -t UTF-16LE vstest.txt; } > vstest.pkg
"$E/tools/makesis.exe" "$W\\vstest.pkg" "$(wslpath -w "$O")\\vstest.sis" | tr -d '\r\0'
ls -la "$O/vstest.sis"
