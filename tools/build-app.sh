#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# app/venetium for the phone -> ~/vs/host-build/venetium.exe and its resources
# in out/build. Run inside tools/vs.
set -e
source "$(dirname "$0")/env.sh"
T="$VS_ROOT/out/build"; mkdir -p "$T"
# (tools/build-sis.sh counts one up before it comes here.)
[ -s "$T/venetium_version.h" ] || { source "$VS_ROOT/tools/version.sh"; vs_version same; }
bash "$VS_ROOT/tools/rsc.sh" "$VS_ROOT/app/venetium/venetium.rss" "$T/venetium.rsc"
bash "$VS_ROOT/tools/rsc.sh" "$VS_ROOT/app/venetium/venetium_reg.rss" "$T/venetium_reg.rsc"
VS_INCLUDE="$T" bash "$VS_ROOT/tools/build-host.sh" kernel/kernel kernel/files kernel/memory symbian/port symbian/net symbian/engine ../app/venetium/venetium ../app/venetium/view ../app/venetium/bridge ../app/venetium/remote ../app/venetium/chip ../app/venetium/media
cd "$VS_WORK/host-build"
bash "$VS_ROOT/tools/link-exe.sh" venetium 0xE7A80020 "NetworkServices+LocalServices+ReadUserData+WriteUserData+Location+UserEnvironment" 0x14000 \
  "avkon eikcore eikcoctl eikdlg cone ws32 apparc apgrfx gdi bitgdi fbscli estor efsrv esock insock hal libegl libglesv2 random charconv extendedconnpref netmeta etext estor bafl aknlayout2 fepbase form mediaclientaudiostream devvideo remconcoreapi remconinterfacebase" \
  venetium.o view.o bridge.o remote.o chip.o media.o engine.o port.o net.o kernel.o files.o memory.o
cp venetium.exe "$T/"
