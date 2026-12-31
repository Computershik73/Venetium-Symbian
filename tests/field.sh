#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# The text that one types (engine/venetium_symbian/shell/vs_field.cc) under qemu-arm: its
# caret and what is chosen, by touches and by keys, its menu; the same in a page's field.
# Pictures and log in ~/vs/field. Run inside tools/vs.
source "$(dirname "$0")/../tools/env.sh"
P=18136; D=~/vs/field; rm -rf "$D"; mkdir -p "$D/home/profile"; echo language=ru > "$D/home/profile/settings"
(cd "$VS_ROOT/tests/pages"; exec python3 -m http.server $P --bind 127.0.0.1 > /dev/null 2>&1) & web=$!
trap 'kill $web 2>/dev/null' EXIT
cat > "$D/script" <<END
idle 1500
wait 1500
tap 150 26
idle 1000
type abcdefgh.example/page
wait 500
shot $D/01-typed.ppm
tap 70 26
wait 700
shot $D/02-caret.ppm
type XY
wait 300
edited
shot $D/02b-typed.ppm
erase
wait 300
edited
arrow -1
wait 400
type Z
wait 300
edited
hold 70 26
wait 700
shot $D/03-word.ppm
swipe 122 30 185 30 300
wait 700
shot $D/04-longer.ppm
tap 130 80
wait 500
shot $D/05-copied.ppm
tap 150 26
wait 600
tap 150 26
wait 600
shot $D/06-menu.ppm
tap 50 80
wait 500
edited
hold 150 26
wait 600
tap 50 80
wait 500
edited
shot $D/07-cut.ppm
clear
wait 300
type a-long-address.example/with/a/path/that/has/no/room/in/the/bar/at/all.html
wait 500
shot $D/08-long.ppm
swipe 215 26 120 26 300
wait 300
shot $D/09-dragged.ppm
keyboard 300
wait 500
load http://127.0.0.1:$P/select.html
loaded 40000
keyboard 0
idle 900
tap 100 316
wait 1500
type N8 or E7
wait 500
arrow -5
wait 300
type 08
wait 700
shot $D/10-page.ppm
erase
wait 700
script console.log('PAGE f is ' + document.getElementById('f').value)
wait 500
quit
END
VENETIUM_HOME="$D/home" VSRUN_KERNEL=own VSRUN_SCRIPT="$D/script" timeout 110 qemu-arm -cpu arm1176 "$VS_WORK/vsrun" "${ENGINE:-$VS_OUT/venetium_engine}" \
  --vs-update-url=http://127.0.0.1:1/none > "$D/log" 2>&1
for p in "$D"/*.ppm; do pnmtopng "$p" > "${p%.ppm}.png" 2>/dev/null && rm "$p"; done
got="$(grep -aoE '(edited: .*|copied: .*|PAGE f is [^"]*)' "$D/log" | sed 's/^edited: //; s/^copied: /copied /' | tr '\n' ';')"
want='"abcdeXYfgh.example/page" 7 7;"abcdeXfgh.example/page" 6 6;"abcdeZXfgh.example/page" 6 6;copied "abcdeZXfgh.examp";"abcdeZXfgh.exabcdeZXfgh.exampample/page" 29 29;copied "exampample";"abcdeZXfgh.exabcdeZXfgh./page" 24 24;PAGE f is N8 0or E7;'
if [ "$got" = "$want" ] && ! grep -aqE "FAULT|FATAL|Check failed" "$D/log"; then echo "field: right"; else echo "field: WRONG ($got), $D/log"; fi
