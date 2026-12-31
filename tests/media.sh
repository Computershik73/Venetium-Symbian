#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# Films and sound under qemu-arm (engine/venetium_symbian/media): the sound goes to
# a file, whose tone is looked at; pictures come from FFmpeg (soft), or from a
# stand-in for a phone's decoder (phone), or by parts (parts). media.sh [CASE...], all
# side by side; pictures and logs in ~/vs/media/CASE. Run inside tools/vs.
source "$(dirname "$0")/../tools/env.sh"
P=18103; A=http://127.0.0.1:$P; O=~/vs/media; E="${ENGINE:-$VS_OUT/venetium_engine}"
mkdir -p "$O"; python3 "$VS_ROOT/tests/media-server.py" $P > "$O/web.log" 2>&1 & server=$!
trap 'kill $server 2>/dev/null' EXIT
OPEN="idle 1000
load $A/media.html
loaded 30000
idle 900"
script_soft() { echo "$OPEN
press play
wait 5000
shot 1-plays
press stop
wait 900
script v.currentTime=7
wait 1500
shot 2-sought
press play
wait 5000
press tell
shot 3-end"; }
script_phone() { script_soft; }
script_planes() { script_soft; }
# 720p, which the decoder makes smaller by itself: still all of it is seen.
script_large() { echo "$OPEN
script v.src='film-720.mp4'
wait 2500
press play
wait 4000
shot 1-plays
wait 4000
press tell"; }
script_parts() { echo "$OPEN
press parts
wait 7000
shot 1-plays
script m.currentTime=1.5
wait 2500
press tell
shot 2-sought"; }
script_sound() { echo "$OPEN
press a
wait 6000"; }
# A player that rests for 15 s gives its sound back; then it plays again, and the page is left while it does.
script_again() { echo "$OPEN
script v.currentTime=7
press play
wait 22000
press play
wait 3000
press tell
load $A/first.html
loaded 15000
script console.log('PAGE left for '+document.title)
wait 500"; }
look_soft() { has "v playing" && has "v seeked at 7" && has "v ended at 10" && tone 440 && python3 "$VS_ROOT/tests/media-colors.py" "$D/2-sought.ppm"; }
# (In the form for the graphics chip, and back to colors.)
look_planes() { look_soft; }
# (All pictures, in their order: the stand-in gives them as they were decoded, as a phone does.)
look_phone() { [ "$(grep -aoE "ended at 10.00" "$D/log" | wc -l)" -ge 1 ] && has "v playing" && has "v seeked at 7" && has "v ended at 10" && tone 440 && has "by the phone: 1"; }
look_parts() { has "m playing" && has "m seeked at 1.5" && has "by the phone: 1" && tone 440; }
look_large() { has "v playing" && has "v ended at 6" && has "by the phone: 1" && tone 440 && python3 "$VS_ROOT/tests/media-colors.py" "$D/1-plays.ppm" whole; }
look_sound() { tone 660; }
look_again() { [ $(grep -ac "v playing" "$D/log") -ge 2 ] && has "v at [1-4]\\." && has "PAGE left for" && ! has "PAGE left for Films"; }
has() { grep -aqE -- "$1" "$D/log"; }
# The tone that is most of the sound, by how often it goes through zero.
tone() { python3 - "$D/sound" "$D/log" $1 <<'P'
import array, re, sys
# (The loudest of the streams: a film that rests has one that is silent.)
found = []
for number, rate, channels in re.findall(r"sound (\d+): (\d+) Hz, (\d+)", open(sys.argv[2], errors="replace").read()):
    s = array.array("h", open(sys.argv[1] + number, "rb").read()); found.append((sum(map(abs, s[::97])), int(rate), int(channels), s))
_, rate, channels, s = max(found, key=lambda f: f[0])
s = s[::channels]; loud = [i for i, v in enumerate(s) if abs(v) > 800]
part = s[loud[0]:loud[-1]] if loud else []
heard = sum(max(map(abs, part[i:i + rate // 100])) > 800 for i in range(0, len(part), rate // 100)) / 100
up = sum(a < 0 <= b for a, b in zip(part, part[1:])); hz = up / heard if heard else 0
print("  %s: %.1f s of sound, %d Hz, loudest %d" % (sys.argv[1].split("/")[-2], heard, hz, max(map(abs, s), default=0)))
sys.exit(not (heard > 2 and abs(hz - int(sys.argv[3])) < 12))
P
}
one() {
  D="$O/$1"; rm -rf "$D"; mkdir -p "$D/home/profile"; echo "language=${VS_LANGUAGE:-ru}" > "$D/home/profile/settings"
  { script_$1; echo quit; } | sed -e "s|^shot \(.*\)|shot $D/\1.ppm|" -e "s|^press \(.*\)|script document.getElementById('\1').click()|" > "$D/script"
  films=1; more=; [ $1 = soft ] && films=; [ $1 = planes ] && films= more=--vs-film-planes
  env ${films:+VSRUN_FILMS=1} VSRUN_SOUND="$D/sound" VENETIUM_HOME="$D/home" VSRUN_KERNEL=own VSRUN_SCRIPT="$D/script" timeout 110 qemu-arm -cpu arm1176 "$VS_WORK/vsrun" "$E" \
    --autoplay-policy=no-user-gesture-required $more --vs-update-url=http://127.0.0.1:1/none > "$D/log" 2>&1
  echo $? > "$D/log.end"
  if look_$1 && ! grep -aqE "FAULT|FATAL|Check failed" "$D/log"; then echo "$1: right"; else echo "$1: WRONG (ended with $(cat "$D/log.end")), $D/log"; fi
  for p in "$D"/*.ppm; do [ -e "$p" ] && pnmtopng "$p" > "${p%.ppm}.png" 2>/dev/null && rm "$p"; done
}
sleep 0.5
for c in ${@:-soft planes phone large parts sound again}; do one $c & pids="$pids $!"; done
wait $pids
