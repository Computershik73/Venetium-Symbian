#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# A page's lists (engine/venetium_symbian/shell/vs_select.cc) under qemu-arm: opened by a
# touch, chosen from, left as they were. Pictures and log in ~/vs/select. Run inside tools/vs.
source "$(dirname "$0")/../tools/env.sh"
P=18133; D=~/vs/select; rm -rf "$D"; mkdir -p "$D/home/profile"; echo language=ru > "$D/home/profile/settings"
(cd "$VS_ROOT/tests/pages"; exec python3 -m http.server $P --bind 127.0.0.1 > /dev/null 2>&1) & web=$!
trap 'kill $web 2>/dev/null' EXIT
# The second of a short list; one that cannot be chosen, and then none; one far down of a long
# list; the same again, which is no change.
cat > "$D/script" <<END
idle 1000
load http://127.0.0.1:$P/select.html
loaded 40000
idle 900
tap 80 83
wait 900
shot $D/1-short.ppm
tap 100 178
wait 900
tap 80 83
wait 900
tap 100 284
wait 500
shot $D/2-not-that.ppm
back
wait 700
tap 80 123
wait 900
shot $D/3-long.ppm
swipe 180 540 180 100 300
idle 1200
shot $D/4-scrolled.ppm
tap 100 320
wait 900
tap 80 123
wait 900
shot $D/5-chosen.ppm
tap 5 635
wait 700
shot $D/6-left.ppm
quit
END
VENETIUM_HOME="$D/home" VSRUN_KERNEL=own VSRUN_SCRIPT="$D/script" timeout 110 qemu-arm -cpu arm1176 "$VS_WORK/vsrun" "${ENGINE:-$VS_OUT/venetium_engine}" \
  --vs-update-url=http://127.0.0.1:1/none > "$D/log" 2>&1
for p in "$D"/*.ppm; do pnmtopng "$p" > "${p%.ppm}.png" 2>/dev/null && rm "$p"; done
got="$(grep -aoE 'PAGE [a-f] change [^"]*' "$D/log" | tr '\n' ';')"
if [[ "$got" =~ ^"PAGE a change By name;PAGE b change v"[0-9]+";"$ ]] && ! grep -aqE "FAULT|FATAL|Check failed" "$D/log"; then echo "select: right"; else echo "select: WRONG ($got), $D/log"; fi
