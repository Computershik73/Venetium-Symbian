#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# The engine with tests/pages under qemu-arm, as an ARM11 with an E7's memory:
# pages.sh [KERNEL: own|linux, default own] [SCRIPT, default the one below].
# Pictures and the log: ~/vs/pages/KERNEL (or VS_NAME, for several at once; each needs its VS_PORT). Run inside tools/vs, after the engine's build.
source "$(dirname "$0")/../tools/env.sh"
K="${1:-own}"; D="$VS_WORK/pages/${VS_NAME:-$K}"; PORT="${VS_PORT:-18098}"
rm -rf "$D"; mkdir -p "$D/home"   # (this test's own folder)
(cd "$VS_ROOT/tests/pages"; exec python3 -m http.server $PORT --bind 127.0.0.1 > "$D/web.log" 2>&1) & W=$!
trap 'kill $W' EXIT
A="http://127.0.0.1:$PORT"
if [ -n "${2:-}" ]; then cp "$2" "$D/script"; else cat > "$D/script" <<END
loaded 90000
load $A/first.html
loaded 90000
idle 1500
shot $D/1-first.ppm
script document.getElementById('name').focus()
wait 500
text Мир
wait 500
script document.getElementById('go').click()
idle 1500
shot $D/2-typed.ppm
load $A/second.html
loaded 60000
idle 1000
swipe 180 500 180 100 400
idle 1500
shot $D/3-scrolled.ppm
go -1
loaded 60000
idle 1000
wait 3000
shot $D/4-back.ppm
quit
END
fi
VENETIUM_HOME="$D/home" VSRUN_KERNEL="$K" VSRUN_SCRIPT="$D/script" timeout "${VS_TIME:-280}" \
  qemu-arm -cpu arm1176 "$VS_WORK/vsrun" "${VS_ENGINE:-$VS_OUT/venetium_engine}" --vs-update-url=http://127.0.0.1:1/none ${VS_FLAGS:-} > "$D/log" 2>&1
echo "$K: ended with $?"
for f in "$D"/*.ppm; do [ -e "$f" ] && pnmtopng "$f" > "${f%.ppm}.png" 2>/dev/null && rm "$f"; done
grep -aE "PAGE |^\[ *[0-9]+\]|FATAL|Check failed|FAULT|vsrun:" "$D/log" | cut -c1-200 | tail -${LINES_:-60}
