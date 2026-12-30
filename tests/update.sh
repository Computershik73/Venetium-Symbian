#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# Updates under qemu-arm (engine/venetium_symbian/shell/vs_update.h), from a
# server of its own: update.sh [CASE...], all side by side, a minute. Pictures and
# logs in ~/vs/update/CASE. Run inside tools/vs, after the engine's build.
source "$(dirname "$0")/../tools/env.sh"
P=18107; A=http://127.0.0.1:$P; O=~/vs/update; E="${ENGINE:-$VS_OUT/venetium_engine}"
mkdir -p "$O"; [ -s "$O/package" ] || head -c 3500000 /dev/urandom > "$O/package"
python3 "$VS_ROOT/tests/update-server.py" $P "$O/package" > "$O/server.log" 2>&1 & server=$!
trap 'kill $server 2>/dev/null' EXIT

# release_CASE: what the server has; script_CASE: what is done; look_CASE: what is to
# be so afterwards. (The first look for updates is 10 s after the start.)
DISKS="drive C 144 \$D/c
drive E 11700 \$D/e"
OFFERED="idle 1000
wait 12000"

release_all=v150.7871.222.10-cut
script_all() { cat <<END
$DISKS
$OFFERED
shot 1-offered
ui answer:1
idle 800
shot 2-which-disk
ui answer:1
idle 500
ui menu
idle 700
shot 3-menu
back
wait 14000
idle 800
shot 4-ready
ui answer:1
wait 4000
END
}
look_all() { has "installer has .*/e/Venetium_150.7871.222.10.sis: 0" && has "the engine is done" && cmp "$D/e/Venetium_150.7871.222.10.sis" "$O/package" && [ "$(grep -c "bytes=.*GET /v150.7871.222.10-cut/Venetium_" "$O/server.log")" -ge 2 ]; }

# "Later", and the next start tells of it again, without looking.
release_again=v150.7871.222.10
script_again() { cat <<END
$DISKS
$OFFERED
ui answer:0
idle 800
shot 1-later
ui exit
wait 4000
END
}
then_again() { cat <<END
$DISKS
idle 1000
wait 5000
shot 2-next-start
wait 8000
END
}
look_again() { [ "$(grep -ac "update: offered, 150.7871.222.10" "$D/log")" = 1 ] && [ "$(grep -ac "update: offered, 150.7871.222.10" "$D/log2")" = 1 ] && ! grep -aq "the last one is" "$D/log2"; }

# No room on C: to install it, and none on the disk chosen.
release_room=v150.7871.222.10
script_room() { cat <<END
drive C 60 \$D/c
drive E 1 \$D/e
drive F 900 \$D/f
$OFFERED
ui answer:1
idle 700
shot 1-which-disk
ui answer:3
idle 1200
shot 2-no-room-on-the-disk
ui answer:1
idle 700
ui answer:1
idle 1200
shot 3-no-room-on-c
ui answer:1
wait 5000
idle 800
shot 4-ready-all-the-same
ui answer:1
idle 1000
shot 5-still-no-room
drive C 150 \$D/c
ui answer:2
wait 4000
END
}
look_room() { has "no room on E" && has "no room on C" && has "installer has .*/f/Venetium_150.7871.222.10.sis: 0" && [ ! -e "$D/e/Venetium_150.7871.222.10.part" ]; }

# C: chosen for the package: room for it and for what it installs.
release_c=v150.7871.222.10
script_c() { cat <<END
drive C 107 \$D/c
drive E 11700 \$D/e
$OFFERED
ui answer:1
idle 700
ui answer:2
idle 1200
shot 1-no-room-for-both
drive C 130 \$D/c
ui answer:3
wait 5000
idle 800
shot 2-ready
END
}
look_c() { has "no room on C" && cmp "$D/c/Venetium_150.7871.222.10.sis" "$O/package"; }

release_bad=v150.7871.222.10-bad
script_bad() { cat <<END
$DISKS
ui dark
$OFFERED
shot 0-dark
ui answer:1
idle 700
shot 0-dark-disk
ui answer:1
wait 5000
idle 800
shot 1-damaged
END
}
look_bad() { has "the package is wrong" && [ -z "$(ls "$D/e")" ] && ! has "installer has"; }

# A server without parts: from the beginning again. Then stopped by the user.
release_whole=v150.7871.222.10-whole-slow
script_whole() { cat <<END
$DISKS
$OFFERED
ui answer:1
idle 700
ui answer:1
wait 2500
ui update
idle 700
shot 1-stop
ui answer:1
idle 700
ui update
idle 700
shot 2-goes-on-or-elsewhere
ui answer:2
wait 10000
idle 800
shot 3-ready
noinstaller
ui answer:1
idle 1000
shot 4-no-installer
END
}
look_whole() { has "stopped, at" && has "from its beginning again" && cmp "$D/e/Venetium_150.7871.222.10.sis" "$O/package" && has "installer has .*: -2"; }

release_gone=v150.7871.222.10-gone
script_gone() { cat <<END
$DISKS
$OFFERED
ui answer:1
idle 700
ui answer:1
wait 2500
idle 800
shot 1-could-not
END
}
look_gone() { has "404" && ! has "the package is"; }

# None, asked for from "About Venetium"; and what an update left is cleared away.
release_none=v150.7871.221.500
script_none() { cat <<END
$DISKS
idle 1000
wait 3000
ui about
idle 800
shot 1-about
ui update
wait 1500
shot 2-newest
END
}
look_none() { has "the last one is 150.7871.221.500" && ! has "offered" && has "not needed any more" && [ ! -e "$D/e/Venetium_150.7871.221.99.sis" ]; }

has() { grep -aqE -- "$1" "$D/log"; }
run() {  # CASE SCRIPT-FUNCTION LOG
  local release=release_$1
  "$2" | sed -e "s|\$D|$D|g" -e "s|^shot \(.*\)|shot $D/\1.ppm|" > "$D/script"; echo quit >> "$D/script"
  VENETIUM_HOME="$D/home" VSRUN_KERNEL=own VSRUN_SCRIPT="$D/script" timeout 100 qemu-arm -cpu arm1176 "$VS_WORK/vsrun" "$E" --vs-version=150.7871.222.9 --vs-update-url=$A/${!release}/latest > "$D/$3" 2>&1
  echo $? > "$D/$3.end"
}
one() {
  D="$O/$1"; rm -rf "$D"; mkdir -p "$D/home/profile" "$D/c" "$D/e" "$D/f"
  echo "language=${VS_LANGUAGE:-ru}" > "$D/home/profile/settings"
  if [ $1 = none ]; then  # as after an update that was installed
    printf 'update-version=150.7871.221.99\nupdate-url=http://127.0.0.1/x\nupdate-sha256=0\nupdate-size=5\nupdate-installed=9\nupdate-disk=E\n' >> "$D/home/profile/settings"; echo hello > "$D/e/Venetium_150.7871.221.99.sis"
  fi
  run $1 script_$1 log
  declare -F then_$1 > /dev/null && run $1 then_$1 log2
  if look_$1 && ! grep -aqE "FAULT|FATAL|Check failed" "$D"/log*; then echo "$1: right"; else echo "$1: WRONG (ended with $(cat "$D/log.end")), $D/log"; fi
  for p in "$D"/*.ppm; do [ -e "$p" ] && pnmtopng "$p" > "${p%.ppm}.png" 2>/dev/null && rm "$p"; done
}
sleep 0.5
for c in ${@:-all again room c bad whole gone none}; do one $c & pids="$pids $!"; done
wait $pids
