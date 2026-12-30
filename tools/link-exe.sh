#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# A program for the phone from objects: link-exe.sh NAME UID3 CAPS STACK "DSO..." OBJECT...
# (ld as sbs calls it, then the SDK's elf2e32 through WSL.)
set -e
source "$(dirname "$0")/env.sh"
VS_GCCE="${VS_GCCE:-$HOME/symbian/gcce-15.2}"
VS_EPOC="${VS_EPOC:-/mnt/c/Users/User/Documents/GitHub/browser-symbian/sdk/SDK/epoc32}"
name="$1" uid="$2" caps="$3" stack="$4" dsos="$5"; shift 5
L="$VS_EPOC/release/armv5/lib" U="$VS_EPOC/release/armv5/urel"
D=(); for d in $dsos euser; do D+=("$L/$d.dso"); done
u="${uid#0x}"; as="$name{000a0000}[${u,,}].exe"
"$VS_GCCE/bin/arm-none-symbianelf-g++" -march=armv6k+fp -mfpu=vfpv2 -mfloat-abi=softfp -nodefaultlibs --shared \
  -Wl,-Ttext,0x8000 -Wl,-Tdata,0x10000000 -Wl,--no-undefined -Wl,--no-undefined-version -Wl,--no-relax -Wl,--default-symver "-Wl,-soname=$as" \
  -Wl,--entry=_E32Startup "-Wl,-u,_E32Startup,$U/eexe.lib" -Wl,--no-enum-size-warning -Wl,-Map="$name.map" -o "$name.sym" "$@" \
  -Wl,--start-group "$U/usrt3_1.lib" -Wl,--end-group "${D[@]}" "$L/libc.dso" "$L/scppnwdl.dso" "$L/drtaeabi.dso" "$L/dfpaeabi.dso" -lsupc++ -lgcc
"$VS_EPOC/tools/elf2e32.exe" --sid=$uid --version=10.0 "--capability=$caps" "--linkas=$as" --fpu=vfpv2 --targettype=EXE \
  "--output=$(wslpath -w .)\\$name.exe" "--elfinput=$(wslpath -w "$name.sym")" --uid1=0x1000007a --uid2=0x100039ce --uid3=$uid --vid=0 \
  --stack=$stack --heap=0x100000,0x2000000 --codepaging=paged --datapaging=default --compressionmethod=bytepair "--libpath=$(wslpath -w "$L")" | tr -d '\r'
ls -la "$name.exe"
