#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# A small program for tests alone: out/vsgl.sis, app/test/vsgl.cpp, what a phone's
# graphics chip can do; "keep": out/vskeep.sis, app/test/vskeep.cpp, keeps the
# phone awake; "ram": out/vsram.sis, app/test/vsram.cpp, how much memory a phone gives;
# "media": out/vsmedia.sis, app/test/vsmedia.cpp, its sound and its video decoders.
# Run inside tools/vs.
set -eo pipefail
source "$(dirname "$0")/env.sh"
N=vsgl U=E7A80026 L="efsrv ws32 gdi hal libegl libglesv2" D="graphics test" C="ReadUserData+WriteUserData"
[ "${1:-}" = keep ] && N=vskeep U=E7A80027 L="efsrv avkon ws32" D="keeps awake" C="$C+SwEvent"
[ "${1:-}" = media ] && N=vsmedia U=E7A80029 L="efsrv devvideo mediaclientaudiostream mmfdevsound mediaclientaudio bafl ws32 gdi libegl libglesv2" D="media test"
[ "${1:-}" = ram ] && N=vsram U=E7A80028 L="efsrv hal" D="memory test"
E="${VS_EPOC:-/mnt/c/Users/User/Documents/GitHub/browser-symbian/sdk/SDK/epoc32}"
bash "$VS_ROOT/tools/build-host.sh" ../app/test/$N
cd "$VS_WORK/host-build"
bash "$VS_ROOT/tools/link-exe.sh" $N 0x$U "$C" 0x10000 "$L" $N.o
T="$VS_ROOT/out/build"; mkdir -p "$T"; cp $N.exe "$T/"; cd "$T"; W="$(wslpath -w "$PWD")"
sed "s/E7A80022/$U/; s/\"vstest\"/\"$N\"/" "$VS_ROOT/app/test/vstest_reg.rss" > ${N}_reg.rss
bash "$VS_ROOT/tools/rsc.sh" "$T/${N}_reg.rss" "$T/${N}_reg.rsc"
{ printf '&EN\r\n#{"Venetium %s"},(0x%s),0,1,%d\r\n%%{"Computershik"}\r\n:"Computershik"\r\n[0x20022E6D], 0, 0, 0, {"S60ProductID"}\r\n' "$D" $U $(( ($(date +%s) - $(date -d 2026-01-01 +%s)) / 3600 ))
  printf '"%s\\%s.exe" - "c:\\sys\\bin\\%s.exe"\r\n' "$W" $N $N
  printf '"%s\\%s_reg.rsc" - "c:\\private\\10003a3f\\import\\apps\\%s_reg.rsc"\r\n' "$W" $N $N; } > $N.txt
{ printf '\xff\xfe'; iconv -f UTF-8 -t UTF-16LE $N.txt; } > $N.pkg
"$E/tools/makesis.exe" "$W\\$N.pkg" "$(wslpath -w "$VS_ROOT/out")\\$N.sis" | tr -d '\r\0'; echo
ls -la "$VS_ROOT/out/$N.sis"
